import AppKit
import NorwiiKit
import Observation
import ServiceManagement

/// Wires the dongle, the overlay and the screen capture together.
@MainActor
@Observable
final class AppModel {
  let device = DeviceMonitor()
  let nesso = NessoMonitor()
  let settings = Settings()
  let permissions = Permissions()
  let firmware = FirmwareInstaller()
  private(set) var originalAppRunning = false
  private(set) var launchAtLogin = SMAppService.mainApp.status == .enabled

  /// Current pointer mode (double-tap the pointer button to switch).
  var pointerMode: PointerEffect { usesNesso ? nesso.pointerMode : device.pointerMode }
  var usesNesso: Bool { settings.controller == .nesso }
  /// Where the laser or magnifier is, or was last, in AppKit screen coordinates.
  private(set) var position = CGPoint.zero

  /// Progress of recording a new button mapping.
  enum Learning: Equatable {
    case idle
    case button
    case shortcut(ClickerButton)
  }
  private(set) var learning = Learning.idle

  @ObservationIgnored private var overlay: OverlayController!
  @ObservationIgnored private let capture = ScreenCapture()
  @ObservationIgnored private let shortcutFilter = ShortcutFilter()
  @ObservationIgnored private var shownEffect: PointerEffect?
  @ObservationIgnored private var timer: Timer?
  /// Remapped buttons currently held, with the shortcut that was pressed for them.
  @ObservationIgnored private var heldShortcuts: [ClickerButton: KeyCombo] = [:]
  @ObservationIgnored private var keyMonitor: Any?

  var menuBarImage: NSImage {
    usesNesso
      ? MenuBarIcon.image(
        donglePresent: true, clicker: nesso.connected ? .connected : .disconnected,
        battery: nesso.battery, showPercent: settings.showBatteryPercent)
      : MenuBarIcon.image(
        donglePresent: device.donglePresent, clicker: device.clicker, battery: device.battery,
        showPercent: settings.showBatteryPercent)
  }

  init() {
    overlay = OverlayController(settings: settings)
    device.onShortcut = { [unowned self] in
      KeyStroke.pointer($0).forEach(shortcutFilter.clickerSent)
    }
    // Both controllers keep running; only the chosen one drives the app.
    device.onButton = { [unowned self] in if !usesNesso { handle($0, isDown: $1) } }
    device.onPointer = { [unowned self] in if !usesNesso { handle($0) } }
    nesso.onButton = { [unowned self] in if usesNesso { handle($0, isDown: $1) } }
    nesso.onPointer = { [unowned self] in if usesNesso { handle($0) } }
    nesso.selectedID = settings.nessoID
    nesso.standbyMinutes = settings.nessoStandby
    nesso.flipScreen = settings.nessoFlip
    capture.onFrame = { [unowned self] in overlay.setLensContents($0, displayID: $1) }

    permissions.refresh()
    if !permissions.inputMonitoring { permissions.requestInputMonitoring() }
    if !permissions.accessibility { permissions.requestAccessibility() }
    device.start()
    nesso.start()

    let timer = Timer(timeInterval: 2, repeats: true) { [unowned self] _ in
      MainActor.assumeIsolated { poll() }
    }
    RunLoop.main.add(timer, forMode: .common)
    self.timer = timer
    syncRemappedKeys()
    poll()
  }

  func setLaunchAtLogin(_ enabled: Bool) {
    do {
      if enabled {
        try SMAppService.mainApp.register()
      } else {
        try SMAppService.mainApp.unregister()
      }
    } catch {
      NSLog("Normii: launch at login: \(error)")
    }
    launchAtLogin = SMAppService.mainApp.status == .enabled
  }

  func selectNesso(_ id: String) {
    settings.nessoID = id
    nesso.selectedID = id
  }

  func setNessoStandby(_ minutes: Int) {
    settings.nessoStandby = minutes
    nesso.standbyMinutes = minutes
  }

  func setNessoFlip(_ flip: Bool) {
    settings.nessoFlip = flip
    nesso.flipScreen = flip
  }

  /// Shows an effect at the cursor for a few seconds, to try settings without the clicker.
  func preview(_ effect: PointerEffect) {
    show(effect)
    DispatchQueue.main.asyncAfter(deadline: .now() + 3) { [weak self] in
      self?.hide()
    }
  }

  // MARK: - Button mappings

  /// Waits for a clicker button, then for the shortcut to type in its place.
  func startLearning() {
    cancelLearning()
    learning = .button
  }

  func cancelLearning() {
    if let keyMonitor { NSEvent.removeMonitor(keyMonitor) }
    keyMonitor = nil
    learning = .idle
  }

  func removeMapping(_ mapping: ButtonMapping) {
    settings.buttonMappings.removeAll { $0.id == mapping.id }
    syncRemappedKeys()
  }

  private func learned(_ button: ClickerButton) {
    learning = .shortcut(button)
    let learnedAt = ProcessInfo.processInfo.systemUptime
    keyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [unowned self] event in
      guard let combo = KeyCombo(event: event) else { return event }
      // The clicker's own keystroke, if the filter let it through, is not the answer.
      if combo.stroke == KeyStroke(button), ProcessInfo.processInfo.systemUptime - learnedAt < 0.5 {
        return nil
      }
      settings.buttonMappings.removeAll { $0.button == button }
      settings.buttonMappings.append(ButtonMapping(button: button, shortcut: combo))
      syncRemappedKeys()
      cancelLearning()
      return nil
    }
  }

  private func syncRemappedKeys() {
    shortcutFilter.remapped = Set(settings.buttonMappings.compactMap { KeyStroke($0.button) })
  }

  private func handle(_ button: ClickerButton, isDown: Bool) {
    let mapping = settings.buttonMappings.first { $0.button == button }
    // Keep the clicker's own keystroke from reaching apps.
    if isDown, mapping != nil || learning == .button, let stroke = KeyStroke(button) {
      shortcutFilter.clickerSent(stroke)
    }
    if learning != .idle {
      if learning == .button, isDown { learned(button) }
      return
    }
    if isDown, let mapping {
      heldShortcuts[button] = mapping.shortcut
      mapping.shortcut.post(isDown: true)
    } else if !isDown, let shortcut = heldShortcuts.removeValue(forKey: button) {
      shortcut.post(isDown: false)
    } else if mapping == nil, device.mouseMode == .seized, case .consumer(let usage) = button,
      let key = ConsumerKey(usage: usage)
    {
      // Media keys arrive on the mouse interface, which Normii seizes: pass them on.
      KeyInjector.post(key, isDown: isDown)
    }
  }

  private func poll() {
    permissions.refresh()
    shortcutFilter.clickerServiceIDs = device.keyboardServiceIDs
    if permissions.accessibility, !shortcutFilter.isRunning { shortcutFilter.start() }
    let running = !NSRunningApplication.runningApplications(
      withBundleIdentifier: "com.norwii.presenter"
    ).isEmpty
    if running != originalAppRunning { originalAppRunning = running }
  }

  // MARK: - Pointer

  private func handle(_ update: PointerUpdate) {
    switch update {
    case .mode:
      break
    case .press:
      show(pointerMode)
    case .move(let dx, let dy):
      guard shownEffect != nil else { return }
      // Mild acceleration: slow motions stay precise, quick swings cross the screen.
      let speed = hypot(Double(dx), Double(dy))
      let gain = settings.sensitivity * (1 + speed / 12)
      position.x += Double(dx) * gain
      position.y -= Double(dy) * gain
      position = clampToScreens(position)
      overlay.move(to: position)
      if shownEffect == .magnifier { startCapture() }
    case .release:
      hide()
    case .zoom(let scale):
      guard shownEffect == .magnifier else { return }
      overlay.zoomScale = scale
      overlay.move(to: position)
    }
  }

  private func show(_ requested: PointerEffect) {
    var effect = requested
    if effect == .magnifier, !permissions.screenRecording {
      permissions.requestScreenRecordingOnce()
      effect = .laser
    }
    shownEffect = effect
    position = clampToScreens(NSEvent.mouseLocation)
    overlay.show(effect, at: position)
    if effect == .magnifier { startCapture() }
  }

  private func hide() {
    guard shownEffect != nil else { return }
    shownEffect = nil
    overlay.hide()
    capture.stop()
    // Leave the cursor where the pointer was, so the next press continues from there.
    if let primary = NSScreen.screens.first {
      CGWarpMouseCursorPosition(CGPoint(x: position.x, y: primary.frame.maxY - position.y))
    }
  }

  private func startCapture() {
    if let displayID = overlay.displayID(at: position) { capture.start(displayID: displayID) }
  }

  private func clampToScreens(_ point: CGPoint) -> CGPoint {
    let chosen = NSScreen.screens.filter { Int($0.displayID) == settings.pointerScreen }
    // A chosen screen that is unplugged falls back to all screens.
    let frames = (chosen.isEmpty ? NSScreen.screens : chosen).map(\.frame)
    if frames.contains(where: { $0.contains(point) }) { return point }
    func clamp(_ p: CGPoint, _ r: CGRect) -> CGPoint {
      CGPoint(x: min(max(p.x, r.minX), r.maxX - 1), y: min(max(p.y, r.minY), r.maxY - 1))
    }
    return frames.map { clamp(point, $0) }
      .min { hypot($0.x - point.x, $0.y - point.y) < hypot($1.x - point.x, $1.y - point.y) }
      ?? point
  }
}
