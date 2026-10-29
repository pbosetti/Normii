import CoreGraphics
import Foundation
import os

/// Drops keystrokes from the clicker that macOS should not see: the ⌘A / ⌘L the
/// firmware sends when the pointer button is held, and keys that are remapped to
/// another shortcut. macOS does not let a regular app seize a keyboard, so this
/// filters them with an event tap (needs the Accessibility permission).
///
/// A keystroke is attributed to the clicker when its sender is one of the
/// clicker's HID services, or when the clicker's keyboard interface reported the
/// same keystroke a moment earlier. Your own keystrokes are left alone.
@MainActor
final class ShortcutFilter {
  /// Registry IDs of the clicker's keyboard services.
  var clickerServiceIDs: Set<UInt64> = []
  /// Clicker keystrokes to drop besides ⌘A / ⌘L.
  var remapped: Set<KeyStroke> = []

  private(set) var isRunning = false

  private let log = Logger(subsystem: "it.bosetti.Normii", category: "shortcuts")
  private var tap: CFMachPort?
  /// When the clicker's keyboard interface last reported each keystroke.
  private var seen: [KeyStroke: TimeInterval] = [:]
  /// Key codes whose key-down was dropped, so their repeats and key-up are dropped too.
  private var dropped: Set<CGKeyCode> = []

  /// Undocumented CGEvent field holding the registry ID of the originating HID service.
  private static let senderIDField = CGEventField(rawValue: 87)!
  private static let correlationWindow: TimeInterval = 0.25

  /// Starts the tap; fails until Accessibility is granted.
  @discardableResult
  func start() -> Bool {
    guard tap == nil else { return true }
    let mask =
      CGEventMask(1 << CGEventType.keyDown.rawValue) | CGEventMask(1 << CGEventType.keyUp.rawValue)
    guard
      let tap = CGEvent.tapCreate(
        tap: .cghidEventTap, place: .headInsertEventTap, options: .defaultTap,
        eventsOfInterest: mask,
        callback: { _, type, event, context in
          guard let context else { return Unmanaged.passUnretained(event) }
          let filter = Unmanaged<ShortcutFilter>.fromOpaque(context).takeUnretainedValue()
          let keep = MainActor.assumeIsolated { filter.shouldPass(type, event) }
          return keep ? Unmanaged.passUnretained(event) : nil
        }, userInfo: Unmanaged.passUnretained(self).toOpaque())
    else { return false }
    let source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap, 0)
    CFRunLoopAddSource(CFRunLoopGetMain(), source, .commonModes)
    CGEvent.tapEnable(tap: tap, enable: true)
    self.tap = tap
    isRunning = true
    return true
  }

  /// Called when the clicker's keyboard interface reports a keystroke to drop.
  func clickerSent(_ stroke: KeyStroke) {
    seen[stroke] = ProcessInfo.processInfo.systemUptime
  }

  private func shouldPass(_ type: CGEventType, _ event: CGEvent) -> Bool {
    if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
      if let tap { CGEvent.tapEnable(tap: tap, enable: true) }
      return true
    }
    if event.getIntegerValueField(.eventSourceUserData) == KeyCombo.eventMarker { return true }
    let key = CGKeyCode(event.getIntegerValueField(.keyboardEventKeycode))

    if type == .keyUp {
      return dropped.remove(key) == nil
    }
    if event.getIntegerValueField(.keyboardEventAutorepeat) != 0, dropped.contains(key) {
      return false
    }
    let stroke = KeyStroke(keyCode: key, flags: event.flags)
    let candidate = KeyStroke.pointerShortcuts.contains(stroke) || remapped.contains(stroke)
    let recentlySeen =
      seen[stroke].map {
        ProcessInfo.processInfo.systemUptime - $0 < Self.correlationWindow
      } ?? false
    guard candidate || recentlySeen else { return true }

    let sender = UInt64(bitPattern: event.getIntegerValueField(Self.senderIDField))
    let fromClickerService = candidate && clickerServiceIDs.contains(sender)
    log.debug(
      "key \(key) flags=0x\(String(stroke.flags, radix: 16)) sender=0x\(String(sender, radix: 16)) service=\(fromClickerService) seen=\(recentlySeen)"
    )
    guard fromClickerService || recentlySeen else { return true }
    seen[stroke] = nil
    dropped.insert(key)
    return false
  }
}
