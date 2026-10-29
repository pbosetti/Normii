/// A key transition to forward to macOS.
public struct KeyEvent: Equatable, Sendable {
  /// HID keyboard usage (page 0x07).
  public var usage: UInt8
  public var isDown: Bool
  /// HID modifier bitmap (bit 0 = left control … bit 7 = right GUI).
  public var modifiers: UInt8

  public init(usage: UInt8, isDown: Bool, modifiers: UInt8) {
    self.usage = usage
    self.isDown = isDown
    self.modifiers = modifiers
  }
}

/// Keystrokes the firmware sends around a pointer-button hold (⌃ instead of ⌘
/// when the clicker is in Windows mode).
public enum PointerShortcut: Sendable {
  /// ⌘L, sent right before the motion stream of a hold.
  case laser
  /// ⌘A, sent before ⌘L and again on release.
  case release
}

/// Turns keyboard reports into key transitions, swallowing the firmware's
/// ⌘A / ⌘L (or ⌃A / ⌃L) pointer shortcuts.
public struct KeyboardFilter {
  static let leftControl: UInt8 = 0x01
  static let leftGUI: UInt8 = 0x08
  static let usageA: UInt8 = 0x04
  static let usageL: UInt8 = 0x0F

  private var pressed: Set<UInt8> = []
  private var suppressed: Set<UInt8> = []

  public init() {}

  public mutating func process(_ report: KeyboardReport)
    -> (events: [KeyEvent], shortcuts: [PointerShortcut])
  {
    var events: [KeyEvent] = []
    var shortcuts: [PointerShortcut] = []
    let current = Set(report.keys)

    for usage in pressed.subtracting(current).sorted() where suppressed.remove(usage) == nil {
      events.append(KeyEvent(usage: usage, isDown: false, modifiers: report.modifiers))
    }
    for usage in report.keys where !pressed.contains(usage) {
      if report.modifiers == Self.leftGUI || report.modifiers == Self.leftControl,
        usage == Self.usageA || usage == Self.usageL
      {
        suppressed.insert(usage)
        shortcuts.append(usage == Self.usageL ? .laser : .release)
      } else {
        events.append(KeyEvent(usage: usage, isDown: true, modifiers: report.modifiers))
      }
    }
    pressed = current
    return (events, shortcuts)
  }
}
