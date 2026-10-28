import AppKit
import NorwiiKit

/// Re-posts the clicker's consumer keys (volume, media) to macOS: they arrive on the
/// mouse interface, which Normii seizes.
@MainActor
enum KeyInjector {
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
}
