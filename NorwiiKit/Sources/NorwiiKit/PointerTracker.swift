import Foundation

public enum PointerEffect: Sendable {
  case laser, magnifier
}

public enum PointerUpdate: Equatable, Sendable {
  case begin(PointerEffect)
  case move(dx: Int, dy: Int)
  case end
}

/// Classifies the clicker's motion streams (see docs/PROTOCOL.md):
/// a stream right after ⌘L is a hold (laser), a stream without it is the
/// double-tap toggle (magnifier).
public struct PointerTracker {
  /// A stream ends when no report arrives for this long (reports come every 8 ms).
  public var streamTimeout: TimeInterval = 0.12
  /// Maximum delay between ⌘L and the first report of a hold.
  public var laserHintWindow: TimeInterval = 0.3
  /// Reports right after the release ⌘A are leftovers of the hold.
  public var releaseBlipWindow: TimeInterval = 0.2
  /// Reports needed before an unannounced stream counts as the toggle.
  public var magnifierConfirmReports = 4

  public private(set) var active: PointerEffect?

  private var laserHint = -TimeInterval.infinity
  private var releaseHint = -TimeInterval.infinity
  private var lastReport = -TimeInterval.infinity
  private var pending: (count: Int, dx: Int, dy: Int)?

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
      guard active == .laser else { return [] }
      active = nil
      return [.end]
    }
  }

  public mutating func mouse(_ report: MouseReport, at time: TimeInterval) -> [PointerUpdate] {
    defer { lastReport = time }
    let move: [PointerUpdate] =
      report.dx != 0 || report.dy != 0 ? [.move(dx: report.dx, dy: report.dy)] : []

    if active != nil { return move }

    if time - laserHint <= laserHintWindow {
      laserHint = -.infinity
      pending = nil
      active = .laser
      return [.begin(.laser)] + move
    }
    if time - releaseBlipWindow <= releaseHint { return [] }

    let fresh = (count: 0, dx: 0, dy: 0)
    var candidate = time - lastReport > streamTimeout ? fresh : pending ?? fresh
    candidate.count += 1
    candidate.dx += report.dx
    candidate.dy += report.dy
    guard candidate.count >= magnifierConfirmReports else {
      pending = candidate
      return []
    }
    pending = nil
    active = .magnifier
    let accumulated: [PointerUpdate] =
      candidate.dx != 0 || candidate.dy != 0 ? [.move(dx: candidate.dx, dy: candidate.dy)] : []
    return [.begin(.magnifier)] + accumulated
  }

  /// Call periodically (every few tens of ms) to detect the end of a stream.
  public mutating func tick(at time: TimeInterval) -> [PointerUpdate] {
    guard time - lastReport > streamTimeout else { return [] }
    pending = nil
    return reset()
  }

  public mutating func reset() -> [PointerUpdate] {
    guard active != nil else { return [] }
    active = nil
    return [.end]
  }
}
