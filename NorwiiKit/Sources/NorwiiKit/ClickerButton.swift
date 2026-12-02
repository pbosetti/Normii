/// A clicker button, identified by what the dongle sends when it is pressed.
/// Normii learns these rather than hard-coding them, so any button can be remapped.
public enum ClickerButton: Hashable, Codable, Sendable {
  /// A key on the keyboard interface: HID usage (page 0x07) and modifier bitmap.
  case key(usage: UInt8, modifiers: UInt8)
  /// A consumer-control usage (page 0x0C) on the mouse interface.
  case consumer(usage: UInt16)
  /// An extra mouse button (2…5); button 1 belongs to the pointer.
  case mouse(button: Int)
  /// A wheel notch: +1 up, -1 down.
  case wheel(direction: Int)
  /// An unrecognised frame on the vendor interface.
  case vendor(bytes: [UInt8])
  /// A Nesso N1 touch swipe: +1 up, -1 down.
  case swipe(direction: Int)

  public var displayName: String {
    switch self {
    case .key(let usage, let modifiers):
      Self.modifierSymbols(modifiers) + (Self.keyNames[usage] ?? String(format: "Key 0x%02X", usage))
    case .consumer(let usage):
      Self.consumerNames[usage] ?? String(format: "Media 0x%03X", usage)
    case .mouse(let button):
      "Mouse button \(button)"
    case .wheel(let direction):
      direction > 0 ? "Wheel up" : "Wheel down"
    case .vendor(let bytes):
      "Vendor " + bytes.hexString
    case .swipe(let direction):
      direction > 0 ? "Swipe up" : "Swipe down"
    }
  }

  static func modifierSymbols(_ modifiers: UInt8) -> String {
    // HID bits: 0 LCtrl, 1 LShift, 2 LAlt, 3 LGUI, 4…7 the right-hand ones.
    let m = modifiers | modifiers >> 4
    return (m & 0x01 != 0 ? "⌃" : "") + (m & 0x04 != 0 ? "⌥" : "")
      + (m & 0x02 != 0 ? "⇧" : "") + (m & 0x08 != 0 ? "⌘" : "")
  }

  static let keyNames: [UInt8: String] = {
    var names: [UInt8: String] = [:]
    for (i, c) in "ABCDEFGHIJKLMNOPQRSTUVWXYZ".enumerated() { names[0x04 + UInt8(i)] = String(c) }
    for (i, c) in "1234567890".enumerated() { names[0x1E + UInt8(i)] = String(c) }
    for i in 0..<12 { names[0x3A + UInt8(i)] = "F\(i + 1)" }
    for i in 0..<12 { names[0x68 + UInt8(i)] = "F\(i + 13)" }
    names.merge(
      [
        0x28: "Return", 0x29: "Esc", 0x2A: "Delete", 0x2B: "Tab", 0x2C: "Space", 0x2D: "-",
        0x2E: "=", 0x2F: "[", 0x30: "]", 0x31: "\\", 0x33: ";", 0x34: "'", 0x35: "`",
        0x36: ",", 0x37: ".", 0x38: "/", 0x46: "Print Screen", 0x48: "Pause",
        0x49: "Insert", 0x4A: "Home", 0x4B: "Page Up", 0x4C: "Forward Delete", 0x4D: "End",
        0x4E: "Page Down", 0x4F: "→", 0x50: "←", 0x51: "↓", 0x52: "↑",
      ], uniquingKeysWith: { $1 })
    return names
  }()

  static let consumerNames: [UInt16: String] = [
    0xB0: "Play", 0xB1: "Pause", 0xB2: "Record", 0xB3: "Fast Forward", 0xB4: "Rewind",
    0xB5: "Next Track", 0xB6: "Previous Track", 0xB7: "Stop", 0xCD: "Play/Pause",
    0xE2: "Mute", 0xE9: "Volume Up", 0xEA: "Volume Down", 0x45: "Menu Right",
    0x9C: "Channel Up", 0x9D: "Channel Down", 0x8D: "Guide", 0x192: "Calculator",
    0x194: "File Browser", 0x209: "Properties", 0x224: "Back", 0x225: "Forward",
    0x227: "Refresh", 0x22A: "Bookmarks",
  ]
}

/// Turns the dongle's reports into button presses and releases.
public struct ButtonTracker {
  private var keys: [UInt8: ClickerButton] = [:]
  private var consumer: Set<UInt16> = []
  private var mouseButtons: UInt8 = 0

  public init() {}

  /// Keyboard transitions, as left over by `KeyboardFilter`. A release reports the
  /// same button as its press, even if the modifiers were let go first.
  public mutating func keys(_ events: [KeyEvent]) -> [(ClickerButton, Bool)] {
    events.compactMap { event in
      if event.isDown {
        let button = ClickerButton.key(usage: event.usage, modifiers: event.modifiers)
        keys[event.usage] = button
        return (button, true)
      }
      return keys.removeValue(forKey: event.usage).map { ($0, false) }
    }
  }

  public mutating func consumer(_ report: ConsumerReport) -> [(ClickerButton, Bool)] {
    let released = consumer.subtracting(report.usages).sorted().map {
      (ClickerButton.consumer(usage: $0), false)
    }
    let pressed = report.usages.subtracting(consumer).sorted().map {
      (ClickerButton.consumer(usage: $0), true)
    }
    consumer = report.usages
    return released + pressed
  }

  public mutating func mouse(_ report: MouseReport) -> [(ClickerButton, Bool)] {
    let buttons = report.buttons & ~0x01
    let changed = buttons ^ mouseButtons
    mouseButtons = buttons
    var result = (1..<5).filter { changed & (1 << $0) != 0 }.map {
      (ClickerButton.mouse(button: $0 + 1), buttons & (1 << $0) != 0)
    }
    if report.wheel != 0 {
      let wheel = ClickerButton.wheel(direction: report.wheel > 0 ? 1 : -1)
      result += [(wheel, true), (wheel, false)]
    }
    return result
  }

  public func vendor(_ bytes: [UInt8]) -> [(ClickerButton, Bool)] {
    let button = ClickerButton.vendor(bytes: bytes)
    return [(button, true), (button, false)]
  }

  /// Releases everything still held, e.g. when the clicker goes away.
  public mutating func reset() -> [(ClickerButton, Bool)] {
    let held =
      keys.values.map { ($0, false) } + consumer.map { (ClickerButton.consumer(usage: $0), false) }
      + (1..<5).filter { mouseButtons & (1 << $0) != 0 }.map {
        (ClickerButton.mouse(button: $0 + 1), false)
      }
    self = ButtonTracker()
    return held
  }
}
