import CoreGraphics
import Foundation
import NorwiiKit
import os

/// Drops the ⌘A / ⌘L keystrokes the clicker's firmware sends when the pointer
/// button is held. macOS does not let a regular app seize a keyboard, so this
/// filters them with an event tap (needs the Accessibility permission).
///
/// A keystroke is attributed to the clicker when its sender is one of the
/// clicker's HID services, or when the clicker's keyboard interface reported the
/// same shortcut a moment earlier. Your own ⌘A / ⌘L are left alone.
@MainActor
final class ShortcutFilter {
  /// Registry IDs of the clicker's keyboard services.
  var clickerServiceIDs: Set<UInt64> = []

  private(set) var isRunning = false

  private let log = Logger(subsystem: "it.bosetti.Normii", category: "shortcuts")
  private var tap: CFMachPort?
  /// When the clicker's keyboard interface last reported each shortcut key.
  private var seen: [CGKeyCode: TimeInterval] = [:]
  /// Key codes whose key-down was dropped, so the matching key-up is dropped too.
  private var dropped: Set<CGKeyCode> = []

  private static let keyA: CGKeyCode = 0
  private static let keyL: CGKeyCode = 37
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

  /// Called when the clicker's keyboard interface reports a pointer shortcut.
  func clickerSent(_ shortcut: PointerShortcut) {
    let key = shortcut == .laser ? Self.keyL : Self.keyA
    seen[key] = ProcessInfo.processInfo.systemUptime
  }

  private func shouldPass(_ type: CGEventType, _ event: CGEvent) -> Bool {
    if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
      if let tap { CGEvent.tapEnable(tap: tap, enable: true) }
      return true
    }
    let key = CGKeyCode(event.getIntegerValueField(.keyboardEventKeycode))
    guard key == Self.keyA || key == Self.keyL else { return true }

    if type == .keyUp {
      return dropped.remove(key) == nil
    }
    let modifiers = event.flags.intersection([
      .maskCommand, .maskShift, .maskAlternate, .maskControl,
    ])
    guard modifiers == .maskCommand else { return true }

    let sender = UInt64(bitPattern: event.getIntegerValueField(Self.senderIDField))
    let fromClickerService = clickerServiceIDs.contains(sender)
    let recentlySeen = seen[key].map {
      ProcessInfo.processInfo.systemUptime - $0 < Self.correlationWindow
    } ?? false
    log.debug(
      "⌘\(key == Self.keyA ? "A" : "L") sender=0x\(String(sender, radix: 16)) service=\(fromClickerService) seen=\(recentlySeen)"
    )
    guard fromClickerService || recentlySeen else { return true }
    seen[key] = nil
    dropped.insert(key)
    return false
  }
}
