import Testing

@testable import NorwiiKit

@Suite struct ProtocolTests {
  @Test func mouseReportDecodesSigned12BitDeltas() {
    let report = MouseReport([0x01, 0x00, 0xD5, 0x6F, 0x00, 0x00, 0x00])
    #expect(report == MouseReport(buttons: 0, dx: -43, dy: 6))
    let down = MouseReport([0x01, 0x01, 0xFD, 0xDF, 0xFF, 0x00, 0x00])
    #expect(down == MouseReport(buttons: 1, dx: -3, dy: -3))
  }

  @Test func vendorEvents() {
    #expect(VendorEvent([0x03, 0x41, 0x00, 0x02, 0, 0, 0, 0]) == .link(LinkCode.offline))
    #expect(VendorEvent([0x03, 0x21, 0x06, 0x28, 0, 0, 0, 0]) == .battery(40))
    #expect(VendorEvent([0x01, 0x00, 0x00, 0x00]) == nil)
  }

  @Test func keyboardReportWithoutReservedByte() {
    let report = KeyboardReport([0x08, 0x0F, 0, 0, 0, 0, 0])
    #expect(report == KeyboardReport(modifiers: 0x08, keys: [0x0F]))
  }

  @Test func consumerReportBits() {
    // Bit 5 is volume up (0xE9).
    let report = ConsumerReport([0x02, 0x20, 0x00, 0x00])
    #expect(report?.usages == [0xE9])
    #expect(ConsumerKey(usage: 0xE9) == .volumeUp)
  }
}

@Suite struct KeyboardFilterTests {
  @Test func swallowsPointerShortcutsAndForwardsOtherKeys() {
    var filter = KeyboardFilter()
    var result = filter.process(KeyboardReport(modifiers: 0x08, keys: [0x04]))
    #expect(result.events.isEmpty)
    #expect(result.shortcuts == [.release])
    result = filter.process(KeyboardReport(modifiers: 0, keys: []))
    #expect(result.events.isEmpty)

    result = filter.process(KeyboardReport(modifiers: 0x08, keys: [0x0F]))
    #expect(result.shortcuts == [.laser])
    _ = filter.process(KeyboardReport(modifiers: 0, keys: []))

    // Page Down passes through as down + up.
    result = filter.process(KeyboardReport(modifiers: 0, keys: [0x4E]))
    #expect(result.events == [KeyEvent(usage: 0x4E, isDown: true, modifiers: 0)])
    result = filter.process(KeyboardReport(modifiers: 0, keys: []))
    #expect(result.events == [KeyEvent(usage: 0x4E, isDown: false, modifiers: 0)])
  }

  @Test func swallowsWindowsModeControlShortcuts() {
    var filter = KeyboardFilter()
    var result = filter.process(KeyboardReport(modifiers: 0x01, keys: [0x04]))
    #expect(result.events.isEmpty)
    #expect(result.shortcuts == [.release])
    _ = filter.process(KeyboardReport(modifiers: 0, keys: []))
    result = filter.process(KeyboardReport(modifiers: 0x01, keys: [0x0F]))
    #expect(result.events.isEmpty)
    #expect(result.shortcuts == [.laser])
  }

  @Test func plainLAndShiftedShortcutsPassThrough() {
    var filter = KeyboardFilter()
    #expect(filter.process(KeyboardReport(modifiers: 0, keys: [0x0F])).events.count == 1)
    _ = filter.process(KeyboardReport(modifiers: 0, keys: []))
    #expect(filter.process(KeyboardReport(modifiers: 0x0A, keys: [0x04])).events.count == 1)
  }
}

@Suite struct PointerTrackerTests {
  let still = MouseReport(buttons: 0, dx: 0, dy: 0)
  let moving = MouseReport(buttons: 0, dx: 2, dy: -1)
  let pressedMoving = MouseReport(buttons: 1, dx: 2, dy: -1)

  @Test func holdInNormalModePressesUntilRelease() {
    var tracker = PointerTracker()
    var updates = tracker.shortcut(.release, at: 13.607)
    updates += tracker.shortcut(.laser, at: 13.631)
    updates += tracker.mouse(still, at: 13.638)
    updates += tracker.mouse(moving, at: 13.646)
    #expect(updates == [.press, .move(dx: 2, dy: -1)])

    // Release: ⌘A ends the press, a stray report is ignored.
    #expect(tracker.shortcut(.release, at: 16.790) == [.release])
    #expect(tracker.mouse(still, at: 16.809) == [])
    #expect(tracker.tick(at: 17.0) == [])
    #expect(tracker.mode == .laser)
  }

  @Test func holdEndsOnTimeoutWithoutReleaseShortcut() {
    var tracker = PointerTracker()
    _ = tracker.shortcut(.laser, at: 1.0)
    #expect(tracker.mouse(still, at: 1.01) == [.press])
    #expect(tracker.tick(at: 1.05) == [])
    #expect(tracker.tick(at: 1.2) == [.release])
  }

  @Test func doubleTapSwitchesToMagnifierAndHoldUsesButton() {
    var tracker = PointerTracker()
    var t = 20.568
    var updates: [PointerUpdate] = []
    for _ in 0..<4 {
      updates += tracker.mouse(moving, at: t)
      t += 0.008
    }
    #expect(updates == [.mode(.magnifier)])
    #expect(tracker.mode == .magnifier)

    // Free motion while not pressed is not reported.
    #expect(tracker.mouse(moving, at: t) == [])
    t += 0.008

    // A 40 ms tap pulse is ignored.
    updates = []
    for _ in 0..<5 {
      updates += tracker.mouse(pressedMoving, at: t)
      t += 0.008
    }
    updates += tracker.mouse(moving, at: t)
    t += 0.008
    #expect(updates.isEmpty)

    // A real hold: press after the hold delay, moves, release.
    updates = []
    for _ in 0..<15 {
      updates += tracker.mouse(pressedMoving, at: t)
      t += 0.008
    }
    #expect(updates.first == .press)
    #expect(updates.dropFirst().allSatisfy { $0 == .move(dx: 2, dy: -1) })
    #expect(tracker.mouse(moving, at: t) == [.release])

    // Second double-tap: the stream stops, back to laser.
    #expect(tracker.tick(at: t + 0.2) == [.mode(.laser)])
    #expect(tracker.mode == .laser)
  }

  @Test func shortBlipIsNotAToggle() {
    var tracker = PointerTracker()
    _ = tracker.mouse(still, at: 5.0)
    _ = tracker.mouse(still, at: 5.008)
    #expect(tracker.tick(at: 5.2) == [])
    // A later stream must be counted from scratch.
    _ = tracker.mouse(still, at: 6.0)
    _ = tracker.mouse(still, at: 6.008)
    #expect(tracker.mode == .laser)
  }

  @Test func resetWhileHeldInMagnifierModeReleasesAndReturnsToLaser() {
    var tracker = PointerTracker()
    var t = 1.0
    for _ in 0..<4 {
      _ = tracker.mouse(still, at: t)
      t += 0.008
    }
    for _ in 0..<12 {
      _ = tracker.mouse(pressedMoving, at: t)
      t += 0.008
    }
    #expect(tracker.isPressed)
    #expect(tracker.reset() == [.release, .mode(.laser)])
  }
}

@Suite struct ButtonTrackerTests {
  @Test func keyReleaseMatchesPressEvenWithoutModifiers() {
    var tracker = ButtonTracker()
    let down = tracker.keys([KeyEvent(usage: 0x3E, isDown: true, modifiers: 0x02)])
    #expect(down.map(\.0) == [.key(usage: 0x3E, modifiers: 0x02)])
    #expect(down.map(\.1) == [true])
    let up = tracker.keys([KeyEvent(usage: 0x3E, isDown: false, modifiers: 0)])
    #expect(up.map(\.0) == [.key(usage: 0x3E, modifiers: 0x02)])
    #expect(up.map(\.1) == [false])
  }

  @Test func consumerTransitions() {
    var tracker = ButtonTracker()
    let down = tracker.consumer(ConsumerReport([0x02, 0x20, 0x00, 0x00])!)
    #expect(down.map(\.0) == [.consumer(usage: 0xE9)])
    #expect(down.map(\.1) == [true])
    let up = tracker.consumer(ConsumerReport([0x02, 0x00, 0x00, 0x00])!)
    #expect(up.map(\.1) == [false])
  }

  @Test func extraMouseButtonsIgnorePointerButton() {
    var tracker = ButtonTracker()
    #expect(tracker.mouse(MouseReport(buttons: 0x01, dx: 0, dy: 0)).isEmpty)
    let down = tracker.mouse(MouseReport(buttons: 0x09, dx: 0, dy: 0))
    #expect(down.map(\.0) == [.mouse(button: 4)])
    #expect(tracker.reset().map(\.0) == [.mouse(button: 4)])
  }

  @Test func displayNames() {
    #expect(ClickerButton.key(usage: 0x3E, modifiers: 0x02).displayName == "⇧F5")
    #expect(ClickerButton.consumer(usage: 0xEA).displayName == "Volume Down")
  }
}

@Suite struct NessoTests {
  @Test func reportDecodesSignedDeltasBatteryAndSwipe() {
    let report = NessoReport([0x03, 0x01, 0x01, 0xFE, 0xFF, 0x05, 0x00, 0x2A, 0x02])
    #expect(
      report == NessoReport(mode: .lens, pressed: true, dx: -2, dy: 5, battery: 42, swipe: -1))
    #expect(NessoReport([0x03, 0x00, 0x00, 0, 0, 0, 0, 0xFF, 0])?.battery == nil)
    #expect(NessoReport([0x03, 0x07, 0x00, 0, 0, 0, 0, 0, 0]) == nil)
    #expect(NessoReport([0x02, 0x00, 0x00, 0, 0, 0, 0, 0, 0]) == nil)
    #expect(NessoReport.settings(standbyMinutes: 300) == [0x03, 255, 0, 0, 0])
    #expect(NessoReport.settings(standbyMinutes: 10, flipScreen: true) == [0x03, 10, 1, 0, 0])
    #expect(NessoReport.version([0x03, 0, 6, 1]) == [0, 6, 1])
    #expect(NessoReport.version([0x03, 0, 6]) == nil && NessoReport.version(nil) == nil)
    #expect(NessoReport.isCompatible(firmware: [0, 6, 9], app: "0.6.1"))
    #expect(!NessoReport.isCompatible(firmware: [0, 5, 1], app: "0.6.1"))
    #expect(!NessoReport.isCompatible(firmware: [1, 6, 1], app: "0.6.1"))
    #expect(!NessoReport.isCompatible(firmware: [0, 6, 1], app: "garbage"))
  }

  @Test func holdPressesMovesAndReleases() {
    var tracker = NessoTracker()
    #expect(tracker.report(NessoReport(mode: .laser, pressed: true, dx: 3)).pointer
      == [.press, .move(dx: 3, dy: 0)])
    #expect(tracker.report(NessoReport(mode: .laser, pressed: true)).pointer == [])
    #expect(
      tracker.report(NessoReport(mode: .laser, pressed: false, dy: 1)).pointer
        == [.move(dx: 0, dy: 1), .release])
    #expect(tracker.report(NessoReport(mode: .laser, pressed: false, dx: 9)).pointer == [])
  }

  @Test func modeChangesEndThePressAndMouseModeNeverPresses() {
    var tracker = NessoTracker()
    _ = tracker.report(NessoReport(mode: .laser, pressed: true))
    #expect(tracker.report(NessoReport(mode: .lens, pressed: false)).pointer
      == [.release, .mode(.magnifier)])
    #expect(tracker.effect == .magnifier)
    #expect(tracker.report(NessoReport(mode: .mouse, pressed: true, dx: 4)).pointer == [])
    #expect(tracker.report(NessoReport(mode: .laser, pressed: false)).pointer == [.mode(.laser)])
  }

  @Test func swipeIsAPressAndReleaseOfOneButton() {
    var tracker = NessoTracker()
    let buttons = tracker.report(NessoReport(mode: .laser, pressed: false, swipe: 1)).buttons
    #expect(buttons.map(\.0) == [.swipe(direction: 1), .swipe(direction: 1)])
    #expect(buttons.map(\.1) == [true, false])
  }

  @Test func flagsCarryASignedZoomStep() {
    // flags 0x83: pressed, zoom -63 (bits 1-7 = 0x41, two's complement over 7 bits).
    #expect(NessoReport([0x03, 0x01, 0x83, 0, 0, 0, 0, 0x64, 0])?.zoom == -63)
    #expect(NessoReport([0x03, 0x01, 0x7F, 0, 0, 0, 0, 0x64, 0])?.zoom == 63)
    #expect(NessoReport([0x03, 0x01, 0x01, 0, 0, 0, 0, 0x64, 0])?.zoom == 0)
  }

  @Test func zoomOnlyWhileHeldInLensModeAndResetByRelease() {
    var tracker = NessoTracker()
    // Laser mode ignores zoom.
    #expect(tracker.report(NessoReport(mode: .laser, pressed: true, zoom: 63)).pointer == [.press])
    _ = tracker.report(NessoReport(mode: .lens, pressed: false))
    #expect(
      tracker.report(NessoReport(mode: .lens, pressed: true, zoom: 63)).pointer
        == [.press, .zoom(2)])
    #expect(tracker.report(NessoReport(mode: .lens, pressed: true, zoom: 63)).pointer == [])
    #expect(
      tracker.report(NessoReport(mode: .lens, pressed: true, zoom: -63)).pointer == [.zoom(0.5)])
    _ = tracker.report(NessoReport(mode: .lens, pressed: false))
    // The next hold starts again from the setting: the same step is announced anew.
    #expect(
      tracker.report(NessoReport(mode: .lens, pressed: true, zoom: -63)).pointer
        == [.press, .zoom(0.5)])
  }

  @Test func resetReleasesOnlyWhilePressed() {
    var tracker = NessoTracker()
    #expect(tracker.reset() == [])
    _ = tracker.report(NessoReport(mode: .lens, pressed: true))
    #expect(tracker.reset() == [.release])
  }
}
