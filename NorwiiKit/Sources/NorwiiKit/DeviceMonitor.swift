import Foundation
import IOKit.hid
import Observation

/// Owns the dongle's HID interfaces and turns their reports into state and events.
@MainActor
@Observable
public final class DeviceMonitor {
  public enum ClickerState: Sendable {
    case unknown, connected, disconnected
  }

  public enum InterfaceMode: Sendable {
    /// Not present.
    case closed
    /// Opened alongside macOS, which still receives its events.
    case shared
    /// Opened exclusively.
    case seized
    /// Present but could not be opened (usually missing Input Monitoring permission).
    case denied
  }

  public private(set) var donglePresent = false
  public private(set) var clicker: ClickerState = .unknown
  public private(set) var battery: Int?
  public private(set) var keyboardMode: InterfaceMode = .closed
  public private(set) var mouseMode: InterfaceMode = .closed
  /// Current pointer mode, switched by double-tapping the pointer button.
  public private(set) var pointerMode = PointerEffect.laser
  /// Registry IDs of the clicker's keyboard services, to recognise its key events.
  public private(set) var keyboardServiceIDs: Set<UInt64> = []

  /// The firmware's ⌘A/⌘L pointer shortcuts, as they arrive on the keyboard
  /// interface (which macOS does not let us seize).
  @ObservationIgnored public var onShortcut: ((PointerShortcut) -> Void)?
  /// Consumer keys to post to macOS (only while the mouse is seized).
  @ObservationIgnored public var onConsumerKey: ((ConsumerKey, Bool) -> Void)?
  @ObservationIgnored public var onPointer: ((PointerUpdate) -> Void)?

  @ObservationIgnored public var inactivityTimeout: TimeInterval = 10
  @ObservationIgnored public var batteryQueryInterval: TimeInterval = 60

  @ObservationIgnored private let link = HIDLink()
  @ObservationIgnored private var keyboardFilter = KeyboardFilter()
  @ObservationIgnored private var tracker = PointerTracker()
  @ObservationIgnored private var consumerPressed: Set<ConsumerKey> = []
  @ObservationIgnored private var lastActivity = -TimeInterval.infinity
  @ObservationIgnored private var lastBatteryQuery = -TimeInterval.infinity
  @ObservationIgnored private var timer: Timer?

  public init() {}

  public func start() {
    link.onAttach = { [unowned self] in attach($0) }
    link.onDetach = { [unowned self] in detach($0) }
    link.onReport = { [unowned self] in report(from: $0, $1) }
    link.start()
    let timer = Timer(timeInterval: 0.04, repeats: true) { [unowned self] _ in
      MainActor.assumeIsolated { tick() }
    }
    RunLoop.main.add(timer, forMode: .common)
    self.timer = timer
  }

  public func stop() {
    timer?.invalidate()
    timer = nil
    link.stop()
  }

  private static var now: TimeInterval { ProcessInfo.processInfo.systemUptime }

  // MARK: - Interfaces

  private func attach(_ iface: HIDInterface) {
    switch iface.kind {
    case .vendor:
      iface.open()
      donglePresent = true
      lastActivity = Self.now
      queryBattery()
    case .mouse:
      mouseMode = open(iface, seize: true)
    case .keyboard:
      keyboardFilter = KeyboardFilter()
      keyboardMode = open(iface, seize: false)
      keyboardServiceIDs = iface.serviceRegistryIDs
    case .other:
      break
    }
  }

  private func detach(_ iface: HIDInterface) {
    switch iface.kind {
    case .mouse: mouseMode = .closed
    case .keyboard:
      keyboardMode = .closed
      keyboardServiceIDs = []
    default: break
    }
    if link.interfaces.isEmpty {
      donglePresent = false
      clicker = .unknown
      emit(tracker.reset())
    }
  }

  private func open(_ iface: HIDInterface, seize: Bool) -> InterfaceMode {
    if seize, iface.open(seize: true) == kIOReturnSuccess { return .seized }
    return iface.open(seize: false) == kIOReturnSuccess ? .shared : .denied
  }

  private func queryBattery() {
    lastBatteryQuery = Self.now
    link.interface(.vendor)?.setReport(NorwiiCommand.queryBattery)
  }

  // MARK: - Reports

  private func report(from iface: HIDInterface, _ bytes: [UInt8]) {
    let now = Self.now
    switch iface.kind {
    case .vendor:
      switch VendorEvent(bytes) {
      case .link(LinkCode.offline):
        clicker = .disconnected
        lastActivity = -.infinity
        emit(tracker.reset())
      case .link:
        markActive(now)
      case .battery(let level):
        battery = min(max(level, 0), 100)
        markActive(now)
      case .other, nil:
        break
      }
    case .mouse:
      markActive(now)
      if let mouse = MouseReport(bytes) {
        emit(tracker.mouse(mouse, at: now))
      } else if let consumer = ConsumerReport(bytes), mouseMode == .seized {
        forward(consumer)
      }
    case .keyboard:
      markActive(now)
      guard let keyboard = KeyboardReport(bytes) else { return }
      for shortcut in keyboardFilter.process(keyboard).shortcuts {
        onShortcut?(shortcut)
        emit(tracker.shortcut(shortcut, at: now))
      }
    case .other:
      break
    }
  }

  private func forward(_ report: ConsumerReport) {
    let current = Set(report.usages.compactMap(ConsumerKey.init(usage:)))
    for key in consumerPressed.subtracting(current) { onConsumerKey?(key, false) }
    for key in current.subtracting(consumerPressed) { onConsumerKey?(key, true) }
    consumerPressed = current
  }

  private func markActive(_ now: TimeInterval) {
    lastActivity = now
    if clicker != .connected {
      clicker = .connected
      queryBattery()
    }
  }

  private func tick() {
    let now = Self.now
    emit(tracker.tick(at: now))
    guard donglePresent else { return }
    if clicker != .disconnected, now - lastActivity > inactivityTimeout {
      clicker = .disconnected
    }
    if now - lastBatteryQuery > batteryQueryInterval { queryBattery() }
  }

  private func emit(_ updates: [PointerUpdate]) {
    if tracker.mode != pointerMode { pointerMode = tracker.mode }
    updates.forEach { onPointer?($0) }
  }
}
