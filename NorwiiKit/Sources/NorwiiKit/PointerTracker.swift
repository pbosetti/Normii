import Foundation

public enum PointerEffect: Sendable {
  case laser, magnifier
}

public enum PointerUpdate: Equatable, Sendable {
  /// A double-tap switched the clicker's mode.
  case mode(PointerEffect)
  /// The pointer button went down: show the effect of the current mode.
  case press
  case move(dx: Int, dy: Int)
  /// The pointer button went up: hide the effect.
  case release
  /// Nesso only: scale the magnifier's zoom by this factor until the release.
  case zoom(Double)
}

/// Turns the clicker's motion streams into press/move/release and mode changes
/// (see docs/PROTOCOL.md).
///
/// The firmware has two states, toggled by a double-tap:
/// - normal (laser mode): a hold sends ⌘L, then streams motion while held;
/// - continuous (magnifier mode): motion streams all the time, and a hold shows
///   up as the left mouse button held.
public struct PointerTracker {
  /// A stream ends when no report arrives for this long (reports come every 8 ms).
  public var streamTimeout: TimeInterval = 0.12
  /// Maximum delay between ⌘L and the first report of a hold.
  public var laserHintWindow: TimeInterval = 0.3
  /// Reports right after the release ⌘A are leftovers of the hold.
  public var releaseBlipWindow: TimeInterval = 0.2
  /// Reports needed before an unannounced stream counts as the double-tap toggle.
  public var toggleConfirmReports = 4
  /// In continuous mode a tap sends a ~40 ms button pulse; only longer presses count.
  public var holdDelay: TimeInterval = 0.08

  public private(set) var mode = PointerEffect.laser
  public private(set) var isPressed = false

  private enum Stream {
    case none, held, continuous
  }

  private var stream = Stream.none
  private var laserHint = -TimeInterval.infinity
  private var releaseHint = -TimeInterval.infinity
  private var lastReport = -TimeInterval.infinity
  private var pendingReports = 0
  private var buttonDownSince: TimeInterval?

  public init() {}

  public mutating func shortcut(_ shortcut: PointerShortcut, at time: TimeInterval)
    -> [PointerUpdate]
  {
    switch shortcut {
    case .laser:
      laserHint = time
      return []
    case .release:
      releaseHint = time
      guard stream == .held else { return [] }
      stream = .none
      return endPress()
    }
  }

  public mutating func mouse(_ report: MouseReport, at time: TimeInterval) -> [PointerUpdate] {
    defer { lastReport = time }
    let move: [PointerUpdate] =
      report.dx != 0 || report.dy != 0 ? [.move(dx: report.dx, dy: report.dy)] : []

    switch stream {
    case .held:
      return isPressed ? move : []

    case .continuous:
      guard report.buttons & 0x01 != 0 else {
        buttonDownSince = nil
        return endPress()
      }
      let since = buttonDownSince ?? time
      buttonDownSince = since
      if !isPressed, time - since >= holdDelay {
        isPressed = true
        return [.press] + move
      }
      return isPressed ? move : []

    case .none:
      if time - laserHint <= laserHintWindow {
        laserHint = -.infinity
        pendingReports = 0
        stream = .held
        isPressed = true
        return [.press] + move
      }
      if time - releaseBlipWindow <= releaseHint { return [] }
      pendingReports = time - lastReport > streamTimeout ? 1 : pendingReports + 1
      guard pendingReports >= toggleConfirmReports else { return [] }
      pendingReports = 0
      stream = .continuous
      mode = .magnifier
      return [.mode(.magnifier)]
    }
  }

  /// Call periodically (every few tens of ms) to detect the end of a stream.
  public mutating func tick(at time: TimeInterval) -> [PointerUpdate] {
    guard time - lastReport > streamTimeout else { return [] }
    pendingReports = 0
    return reset()
  }

  /// Ends any stream, e.g. when the clicker goes off; the clicker restarts in normal mode.
  public mutating func reset() -> [PointerUpdate] {
    var updates = endPress()
    if stream == .continuous {
      mode = .laser
      updates.append(.mode(.laser))
    }
    stream = .none
    buttonDownSince = nil
    return updates
  }

  private mutating func endPress() -> [PointerUpdate] {
    guard isPressed else { return [] }
    isPressed = false
    return [.release]
  }
}
