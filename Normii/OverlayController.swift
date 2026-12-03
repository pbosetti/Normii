import AppKit
import NorwiiKit
import QuartzCore

/// Click-through, always-on-top panels (one per screen) that draw the laser dot
/// and the magnifier lens.
@MainActor
final class OverlayController {
  private let settings: Settings
  private var panels: [OverlayPanel] = []
  private var current: OverlayPanel?
  private(set) var effect: PointerEffect?
  /// Transient factor on the magnifier zoom (the Nesso's roll); reset by show().
  var zoomScale = 1.0

  init(settings: Settings) {
    self.settings = settings
    rebuildPanels()
    NotificationCenter.default.addObserver(
      forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main
    ) { [weak self] _ in
      MainActor.assumeIsolated { self?.rebuildPanels() }
    }
  }

  func show(_ effect: PointerEffect, at point: CGPoint) {
    self.effect = effect
    zoomScale = 1
    current?.clear()
    move(to: point)
  }

  func move(to point: CGPoint) {
    guard let effect, let panel = panels.first(where: { $0.frame.contains(point) }) ?? current
    else { return }
    if panel !== current {
      current?.clear()
      current?.orderOut(nil)
      current = panel
      panel.orderFrontRegardless()
    }
    panel.draw(effect, at: point, settings: settings, zoom: settings.magnifierZoom * zoomScale)
  }

  /// A new screen frame for the lens; ignored if it belongs to another display.
  func setLensContents(_ surface: IOSurfaceRef, displayID: CGDirectDisplayID) {
    guard effect == .magnifier, let current, current.displayID == displayID else { return }
    current.setLensContents(surface)
  }

  func hide() {
    effect = nil
    current?.clear()
    current?.orderOut(nil)
    current = nil
  }

  /// The display under a point, used to pick what ScreenCaptureKit records.
  func displayID(at point: CGPoint) -> CGDirectDisplayID? {
    panels.first { $0.frame.contains(point) }?.displayID
  }

  private func rebuildPanels() {
    let wasShowing = effect
    hide()
    panels.forEach { $0.close() }
    panels = NSScreen.screens.map(OverlayPanel.init)
    effect = wasShowing
  }
}

private final class OverlayPanel: NSPanel {
  let displayID: CGDirectDisplayID
  private let laser = CAGradientLayer()
  private let lens = CALayer()
  private let lensContent = CALayer()

  init(screen: NSScreen) {
    displayID = screen.displayID
    super.init(
      contentRect: screen.frame, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered,
      defer: false)
    isOpaque = false
    backgroundColor = .clear
    hasShadow = false
    ignoresMouseEvents = true
    isReleasedWhenClosed = false
    hidesOnDeactivate = false
    level = .screenSaver
    collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
    setFrame(screen.frame, display: false)

    let view = NSView(frame: NSRect(origin: .zero, size: screen.frame.size))
    view.wantsLayer = true
    contentView = view

    laser.type = .radial
    laser.startPoint = CGPoint(x: 0.5, y: 0.5)
    laser.endPoint = CGPoint(x: 1, y: 1)
    laser.isHidden = true

    lens.shadowColor = NSColor.black.cgColor
    lens.shadowOpacity = 0.45
    lens.shadowRadius = 12
    lens.shadowOffset = CGSize(width: 0, height: -4)
    lens.isHidden = true
    lensContent.masksToBounds = true
    lensContent.borderWidth = 3
    lensContent.borderColor = NSColor(white: 1, alpha: 0.9).cgColor
    lensContent.backgroundColor = NSColor(white: 0.1, alpha: 1).cgColor
    lensContent.contentsGravity = .resize
    lens.addSublayer(lensContent)

    view.layer?.addSublayer(lens)
    view.layer?.addSublayer(laser)
  }

  func draw(_ effect: PointerEffect, at point: CGPoint, settings: Settings, zoom: Double) {
    let local = CGPoint(x: point.x - frame.minX, y: point.y - frame.minY)
    CATransaction.begin()
    CATransaction.setDisableActions(true)
    switch effect {
    case .laser:
      lens.isHidden = true
      let color = settings.laserColor.nsColor
      // The core takes ~40% of the layer; the rest is glow.
      let size = settings.laserSize * 2.5
      laser.colors = [
        NSColor.white.cgColor, color.cgColor, color.withAlphaComponent(0.45).cgColor,
        color.withAlphaComponent(0).cgColor,
      ]
      laser.locations = [0, 0.22, 0.42, 1]
      laser.frame = CGRect(x: local.x - size / 2, y: local.y - size / 2, width: size, height: size)
      laser.isHidden = false
    case .magnifier:
      laser.isHidden = true
      let diameter = settings.magnifierDiameter
      lens.frame = CGRect(
        x: local.x - diameter / 2, y: local.y - diameter / 2, width: diameter, height: diameter)
      lensContent.frame = lens.bounds
      lensContent.cornerRadius = diameter / 2
      lens.shadowPath = CGPath(ellipseIn: lens.bounds, transform: nil)
      // Region of the captured screen (unit coordinates, origin bottom-left) shown in the lens.
      let side = diameter / zoom
      let width = side / frame.width
      let height = side / frame.height
      lensContent.contentsRect = CGRect(
        x: local.x / frame.width - width / 2, y: local.y / frame.height - height / 2,
        width: width, height: height)
      lens.isHidden = false
    }
    CATransaction.commit()
  }

  func setLensContents(_ surface: IOSurfaceRef) {
    CATransaction.begin()
    CATransaction.setDisableActions(true)
    lensContent.contents = surface
    CATransaction.commit()
  }

  func clear() {
    CATransaction.begin()
    CATransaction.setDisableActions(true)
    laser.isHidden = true
    lens.isHidden = true
    lensContent.contents = nil
    CATransaction.commit()
  }
}

extension NSScreen {
  var displayID: CGDirectDisplayID {
    deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? CGDirectDisplayID ?? 0
  }
}
