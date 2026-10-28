import AppKit
import NorwiiKit

/// Draws the status item: a link glyph, then the battery glyph and percentage.
enum MenuBarIcon {
  static func image(
    donglePresent: Bool, clicker: DeviceMonitor.ClickerState, battery: Int?, showPercent: Bool
  ) -> NSImage {
    let config = NSImage.SymbolConfiguration(pointSize: 13, weight: .regular)
    var parts: [(image: NSImage, alpha: CGFloat)] = []

    let connected = donglePresent && clicker == .connected
    let linkName =
      donglePresent ? "antenna.radiowaves.left.and.right" : "antenna.radiowaves.left.and.right.slash"
    if let link = symbol(linkName, config) {
      parts.append((link, connected || !donglePresent ? 1.0 : 0.4))
    }

    var text: NSAttributedString?
    if connected, let battery {
      if let glyph = symbol(batterySymbol(battery), config) { parts.append((glyph, 1.0)) }
      if showPercent {
        text = NSAttributedString(
          string: "\(battery)%",
          attributes: [
            .font: NSFont.monospacedDigitSystemFont(ofSize: 12, weight: .regular),
            .foregroundColor: NSColor.black,
          ])
      }
    }

    let height: CGFloat = 18
    let spacing: CGFloat = 3
    var width = parts.reduce(0) { $0 + $1.image.size.width } + spacing * CGFloat(max(parts.count - 1, 0))
    if let text { width += spacing + ceil(text.size().width) }

    let image = NSImage(size: NSSize(width: max(width, 1), height: height), flipped: false) { _ in
      var x: CGFloat = 0
      for part in parts {
        let size = part.image.size
        part.image.draw(
          in: NSRect(x: x, y: (height - size.height) / 2, width: size.width, height: size.height),
          from: .zero, operation: .sourceOver, fraction: part.alpha)
        x += size.width + spacing
      }
      if let text {
        let size = text.size()
        text.draw(at: NSPoint(x: x, y: (height - size.height) / 2))
      }
      return true
    }
    image.isTemplate = true
    return image
  }

  private static func batterySymbol(_ level: Int) -> String {
    switch level {
    case ..<13: "battery.0percent"
    case ..<38: "battery.25percent"
    case ..<63: "battery.50percent"
    case ..<88: "battery.75percent"
    default: "battery.100percent"
    }
  }

  private static func symbol(_ name: String, _ config: NSImage.SymbolConfiguration) -> NSImage? {
    NSImage(systemSymbolName: name, accessibilityDescription: nil)?.withSymbolConfiguration(config)
  }
}
