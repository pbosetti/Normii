import AppKit
import CoreGraphics
import NorwiiKit
import os

/// Re-posts the clicker's keys to macOS after Normii has seized its interfaces.
@MainActor
enum KeyInjector {
  private static let log = Logger(subsystem: "it.bosetti.Normii", category: "keys")
  private static let source = CGEventSource(stateID: .hidSystemState)

  static func post(_ event: KeyEvent) {
    guard let keyCode = keyCodes[event.usage] else {
      log.warning("no key code for HID usage 0x\(String(event.usage, radix: 16))")
      return
    }
    guard let cgEvent = CGEvent(keyboardEventSource: source, virtualKey: keyCode, keyDown: event.isDown)
    else { return }
    cgEvent.flags = flags(event.modifiers)
    cgEvent.post(tap: .cghidEventTap)
  }

  static func post(_ key: ConsumerKey, isDown: Bool) {
    // NX_KEYTYPE_* values from IOKit/hidsystem/ev_keymap.h
    let keyType: Int
    switch key {
    case .volumeUp: keyType = 0
    case .volumeDown: keyType = 1
    case .mute: keyType = 7
    case .playPause: keyType = 16
    case .nextTrack: keyType = 17
    case .previousTrack: keyType = 18
    }
    let state = isDown ? 0xA : 0xB
    let event = NSEvent.otherEvent(
      with: .systemDefined, location: .zero,
      modifierFlags: NSEvent.ModifierFlags(rawValue: UInt(state << 8)),
      timestamp: 0, windowNumber: 0, context: nil, subtype: 8,
      data1: keyType << 16 | state << 8, data2: -1)
    event?.cgEvent?.post(tap: .cghidEventTap)
  }

  private static func flags(_ modifiers: UInt8) -> CGEventFlags {
    var flags: CGEventFlags = []
    if modifiers & 0x11 != 0 { flags.insert(.maskControl) }
    if modifiers & 0x22 != 0 { flags.insert(.maskShift) }
    if modifiers & 0x44 != 0 { flags.insert(.maskAlternate) }
    if modifiers & 0x88 != 0 { flags.insert(.maskCommand) }
    return flags
  }

  /// HID keyboard usage (page 0x07) → macOS virtual key code (ANSI layout).
  private static let keyCodes: [UInt8: CGKeyCode] = {
    var map: [UInt8: CGKeyCode] = [:]
    let letters: [CGKeyCode] = [
      0, 11, 8, 2, 14, 3, 5, 4, 34, 38, 40, 37, 46, 45, 31, 35, 12, 15, 1, 17, 32, 9, 13, 7,
      16, 6,
    ]
    for (i, code) in letters.enumerated() { map[0x04 + UInt8(i)] = code }
    let digits: [CGKeyCode] = [18, 19, 20, 21, 23, 22, 26, 28, 25, 29]
    for (i, code) in digits.enumerated() { map[0x1E + UInt8(i)] = code }
    let functionKeys: [CGKeyCode] = [122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111]
    for (i, code) in functionKeys.enumerated() { map[0x3A + UInt8(i)] = code }
    let others: [UInt8: CGKeyCode] = [
      0x28: 36,  // Return
      0x29: 53,  // Escape
      0x2A: 51,  // Delete (backspace)
      0x2B: 48,  // Tab
      0x2C: 49,  // Space
      0x2D: 27,  // -
      0x2E: 24,  // =
      0x2F: 33,  // [
      0x30: 30,  // ]
      0x31: 42,  // \
      0x33: 41,  // ;
      0x34: 39,  // '
      0x35: 50,  // `
      0x36: 43,  // ,
      0x37: 47,  // .
      0x38: 44,  // /
      0x4A: 115,  // Home
      0x4B: 116,  // Page Up
      0x4C: 117,  // Forward Delete
      0x4D: 119,  // End
      0x4E: 121,  // Page Down
      0x4F: 124,  // Right
      0x50: 123,  // Left
      0x51: 125,  // Down
      0x52: 126,  // Up
      0x58: 76,  // Keypad Enter
    ]
    map.merge(others) { $1 }
    return map
  }()
}
