import AppKit
import NorwiiKit
import Observation
import ServiceManagement

/// Wires the dongle, the overlay and the screen capture together.
@MainActor
@Observable
final class AppModel {
  let device = DeviceMonitor()
  let settings = Settings()
  let permissions = Permissions()
  private(set) var originalAppRunning = false
  private(set) var launchAtLogin = SMAppService.mainApp.status == .enabled

  /// Current pointer mode (double-tap the pointer button to switch).
  var pointerMode: PointerEffect { device.pointerMode }

  @ObservationIgnored private var overlay: OverlayController!
  @ObservationIgnored private let capture = ScreenCapture()
  @ObservationIgnored private let shortcutFilter = ShortcutFilter()
  @ObservationIgnored private var shownEffect: PointerEffect?
  @ObservationIgnored private var position = CGPoint.zero
  @ObservationIgnored private var timer: Timer?

  var menuBarImage: NSImage {
    MenuBarIcon.image(
      donglePresent: device.donglePresent, clicker: device.clicker, battery: device.battery,
      showPercent: settings.showBatteryPercent)
  }

  init() {
    overlay = OverlayController(settings: settings)
    device.onShortcut = { [unowned self] in shortcutFilter.clickerSent($0) }
    device.onConsumerKey = { KeyInjector.post($0, isDown: $1) }
    device.onPointer = { [unowned self] in handle($0) }
    capture.onFrame = { [unowned self] in overlay.setLensContents($0, displayID: $1) }

    permissions.refresh()
    if !permissions.inputMonitoring { permissions.requestInputMonitoring() }
    if !permissions.accessibility { permissions.requestAccessibility() }
    device.start()

    let timer = Timer(timeInterval: 2, repeats: true) { [unowned self] _ in
      MainActor.assumeIsolated { poll() }
    }
    RunLoop.main.add(timer, forMode: .common)
    self.timer = timer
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

  /// Shows an effect at the cursor for a few seconds, to try settings without the clicker.
  func preview(_ effect: PointerEffect) {
    show(effect)
    DispatchQueue.main.asyncAfter(deadline: .now() + 3) { [weak self] in
      self?.hide()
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
      show(device.pointerMode)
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
    }
  }

  private func show(_ requested: PointerEffect) {
    var effect = requested
    if effect == .magnifier, !permissions.screenRecording {
      permissions.requestScreenRecordingOnce()
      effect = .laser
    }
    shownEffect = effect
    position = NSEvent.mouseLocation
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
    let frames = NSScreen.screens.map(\.frame)
    if frames.contains(where: { $0.contains(point) }) { return point }
    func clamp(_ p: CGPoint, _ r: CGRect) -> CGPoint {
      CGPoint(x: min(max(p.x, r.minX), r.maxX - 1), y: min(max(p.y, r.minY), r.maxY - 1))
    }
    return frames.map { clamp(point, $0) }
      .min { hypot($0.x - point.x, $0.y - point.y) < hypot($1.x - point.x, $1.y - point.y) }
      ?? point
  }
}
