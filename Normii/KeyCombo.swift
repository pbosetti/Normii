import AppKit
import NorwiiKit

/// A key with modifiers, as the event tap sees it. Only ⌃⌥⇧⌘ are compared.
struct KeyStroke: Hashable {
  static let modifierMask: CGEventFlags = [.maskControl, .maskAlternate, .maskShift, .maskCommand]

  var keyCode: CGKeyCode
  var flags: UInt64

  init(keyCode: CGKeyCode, flags: CGEventFlags) {
    self.keyCode = keyCode
    self.flags = flags.intersection(Self.modifierMask).rawValue
  }

  /// The macOS keystroke a clicker key turns into (ANSI layout).
  init?(_ button: ClickerButton) {
    guard case .key(let usage, let modifiers) = button,
      let keyCode = Self.keyCodes[usage]
    else { return nil }
    let m = modifiers | modifiers >> 4
    var flags: CGEventFlags = []
    if m & 0x01 != 0 { flags.insert(.maskControl) }
    if m & 0x02 != 0 { flags.insert(.maskShift) }
    if m & 0x04 != 0 { flags.insert(.maskAlternate) }
    if m & 0x08 != 0 { flags.insert(.maskCommand) }
    self.init(keyCode: keyCode, flags: flags)
  }

  /// The firmware's pointer shortcuts, as ⌘ (Mac mode) and ⌃ (Windows mode).
  static func pointer(_ shortcut: PointerShortcut) -> [KeyStroke] {
    let key: CGKeyCode = shortcut == .laser ? 37 : 0
    return [KeyStroke(keyCode: key, flags: .maskCommand), KeyStroke(keyCode: key, flags: .maskControl)]
  }
  static let pointerShortcuts = Set(pointer(.laser) + pointer(.release))

  /// HID keyboard usage → macOS virtual key code.
  private static let keyCodes: [UInt8: CGKeyCode] = {
    var codes: [UInt8: CGKeyCode] = [:]
    let letters: [CGKeyCode] = [
      0, 11, 8, 2, 14, 3, 5, 4, 34, 38, 40, 37, 46, 45, 31, 35, 12, 15, 1, 17, 32, 9, 13, 7, 16, 6,
    ]
    for (i, code) in letters.enumerated() { codes[0x04 + UInt8(i)] = code }
    let digits: [CGKeyCode] = [18, 19, 20, 21, 23, 22, 26, 28, 25, 29]
    for (i, code) in digits.enumerated() { codes[0x1E + UInt8(i)] = code }
    let fKeys: [CGKeyCode] = [122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111]
    for (i, code) in fKeys.enumerated() { codes[0x3A + UInt8(i)] = code }
    let fKeysHigh: [CGKeyCode] = [105, 107, 113, 106, 64, 79, 80, 90]
    for (i, code) in fKeysHigh.enumerated() { codes[0x68 + UInt8(i)] = code }
    codes.merge(
      [
        0x28: 36, 0x29: 53, 0x2A: 51, 0x2B: 48, 0x2C: 49, 0x2D: 27, 0x2E: 24, 0x2F: 33,
        0x30: 30, 0x31: 42, 0x33: 41, 0x34: 39, 0x35: 50, 0x36: 43, 0x37: 47, 0x38: 44,
        0x49: 114, 0x4A: 115, 0x4B: 116, 0x4C: 117, 0x4D: 119, 0x4E: 121,
        0x4F: 124, 0x50: 123, 0x51: 125, 0x52: 126,
      ], uniquingKeysWith: { $1 })
    return codes
  }()
}

/// A shortcut Normii types on behalf of a clicker button.
struct KeyCombo: Hashable, Codable {
  /// Tags the events Normii posts, so its own event tap leaves them alone.
  static let eventMarker: Int64 = 0x4E6F_726D

  var keyCode: CGKeyCode
  var flags: UInt64
  /// Label of the key without modifiers, e.g. "F5" or "B".
  var key: String

  var stroke: KeyStroke { KeyStroke(keyCode: keyCode, flags: CGEventFlags(rawValue: flags)) }

  var displayName: String {
    let f = CGEventFlags(rawValue: flags)
    return (f.contains(.maskControl) ? "⌃" : "") + (f.contains(.maskAlternate) ? "⌥" : "")
      + (f.contains(.maskShift) ? "⇧" : "") + (f.contains(.maskCommand) ? "⌘" : "") + key
  }

  init?(event: NSEvent) {
    guard event.type == .keyDown, let cgEvent = event.cgEvent else { return nil }
    keyCode = CGKeyCode(event.keyCode)
    flags = cgEvent.flags.intersection(KeyStroke.modifierMask).rawValue
    key =
      Self.specialKeys[keyCode]
      ?? event.charactersIgnoringModifiers?.uppercased().trimmingCharacters(in: .controlCharacters)
      ?? ""
    if key.isEmpty { key = "Key \(keyCode)" }
  }

  func post(isDown: Bool) {
    let source = CGEventSource(stateID: .privateState)
    guard let event = CGEvent(keyboardEventSource: source, virtualKey: keyCode, keyDown: isDown)
    else { return }
    event.flags = CGEventFlags(rawValue: flags)
    event.setIntegerValueField(.eventSourceUserData, value: Self.eventMarker)
    event.post(tap: .cghidEventTap)
  }

  private static let specialKeys: [CGKeyCode: String] = [
    36: "Return", 48: "Tab", 49: "Space", 51: "Delete", 53: "Esc", 76: "Enter", 117: "Fwd Delete",
    114: "Help", 115: "Home", 119: "End", 116: "Page Up", 121: "Page Down",
    123: "←", 124: "→", 125: "↓", 126: "↑",
    122: "F1", 120: "F2", 99: "F3", 118: "F4", 96: "F5", 97: "F6", 98: "F7", 100: "F8",
    101: "F9", 109: "F10", 103: "F11", 111: "F12", 105: "F13", 107: "F14", 113: "F15",
    106: "F16", 64: "F17", 79: "F18", 80: "F19", 90: "F20",
  ]
}

/// A clicker button and the shortcut it types instead of its own keystroke.
struct ButtonMapping: Codable, Hashable, Identifiable {
  var id = UUID()
  var button: ClickerButton
  var shortcut: KeyCombo
}
