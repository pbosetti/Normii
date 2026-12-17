import Foundation
import IOKit.hid
import Observation

public enum NessoMode: UInt8, Sendable {
  case laser = 0, lens = 1, mouse = 2
}

/// The Nesso N1 state report: vendor input report 3 on usage page 0xFF4E
/// (layout fixed by NessoFirmware/hid.cpp).
public struct NessoReport: Equatable, Sendable {
  public static let reportID: UInt8 = 0x03
  public static let usagePage = 0xFF4E

  public var mode: NessoMode
  public var pressed: Bool
  /// Lens zoom step from the Nesso's roll, -63…63: the zoom is scaled by 2^(zoom/63).
  public var zoom: Int
  public var dx: Int
  public var dy: Int
  public var battery: Int?
  /// +1 swipe up, -1 swipe down, 0 none.
  public var swipe: Int

  /// The settings output report (same ID):
  /// `[03, standby minutes (0 never), flags (bit 0: flip screen), 0, 0]`.
  public static func settings(standbyMinutes: Int, flipScreen: Bool = false) -> [UInt8] {
    [reportID, UInt8(clamping: standbyMinutes), flipScreen ? 1 : 0, 0, 0]
  }

  /// The firmware version, from the feature report (same ID): `[03, major, minor, patch]`.
  public static func version(_ bytes: [UInt8]?) -> [Int]? {
    guard let bytes, bytes.count == 4, bytes[0] == reportID else { return nil }
    return bytes.dropFirst().map(Int.init)
  }

  /// Whether a firmware suits an app of version `app` ("X.Y.Z"): same major and minor.
  /// A patch difference is fine.
  public static func isCompatible(firmware: [Int], app: String) -> Bool {
    Array(firmware.prefix(2)) == app.split(separator: ".").prefix(2).map { Int($0) ?? -1 }
  }

  public init(
    mode: NessoMode, pressed: Bool, zoom: Int = 0, dx: Int = 0, dy: Int = 0, battery: Int? = nil,
    swipe: Int = 0
  ) {
    self.mode = mode
    self.pressed = pressed
    self.zoom = zoom
    self.dx = dx
    self.dy = dy
    self.battery = battery
    self.swipe = swipe
  }

  /// Parses `[03, mode, flags, dx i16 LE, dy i16 LE, battery, event]`; flags bit 0 is
  /// "pressed", bits 1-7 the signed zoom step.
  public init?(_ bytes: [UInt8]) {
    guard bytes.count >= 9, bytes[0] == Self.reportID, let mode = NessoMode(rawValue: bytes[1])
    else { return nil }
    self.mode = mode
    pressed = bytes[2] & 0x01 != 0
    zoom = Int(Int8(bitPattern: bytes[2]) >> 1)
    dx = Int(Int16(bitPattern: UInt16(bytes[3]) | UInt16(bytes[4]) << 8))
    dy = Int(Int16(bitPattern: UInt16(bytes[5]) | UInt16(bytes[6]) << 8))
    battery = bytes[7] <= 100 ? Int(bytes[7]) : nil
    swipe = bytes[8] == 1 ? 1 : bytes[8] == 2 ? -1 : 0
  }
}

/// Turns Nesso state reports into the same pointer updates and button events
/// as the Norwii, so AppModel handles both alike.
public struct NessoTracker {
  public private(set) var mode = NessoMode.laser
  public private(set) var isPressed = false
  private var zoom = 0

  public init() {}

  public mutating func report(_ report: NessoReport)
    -> (pointer: [PointerUpdate], buttons: [(ClickerButton, Bool)])
  {
    var pointer: [PointerUpdate] = []
    if report.mode != mode {
      pointer += endPress()
      mode = report.mode
      if mode != .mouse { pointer.append(.mode(effect)) }
    }
    // Mouse mode drives the real cursor through the HID mouse report instead.
    let pressed = report.pressed && mode != .mouse
    if pressed, !isPressed {
      isPressed = true
      pointer.append(.press)
    }
    if isPressed, mode == .lens, report.zoom != zoom {
      zoom = report.zoom
      pointer.append(.zoom(pow(2, Double(zoom) / 63)))
    }
    if isPressed, report.dx != 0 || report.dy != 0 {
      pointer.append(.move(dx: report.dx, dy: report.dy))
    }
    if !pressed { pointer += endPress() }
    let swipe = ClickerButton.swipe(direction: report.swipe)
    return (pointer, report.swipe == 0 ? [] : [(swipe, true), (swipe, false)])
  }

  /// Ends a press, e.g. when the Nesso disconnects.
  public mutating func reset() -> [PointerUpdate] {
    endPress()
  }

  public var effect: PointerEffect { mode == .lens ? .magnifier : .laser }

  private mutating func endPress() -> [PointerUpdate] {
    guard isPressed else { return [] }
    isPressed = false
    zoom = 0
    return [.release]
  }
}

/// Watches paired Nesso N1 boards (BLE HID) and reports the selected one.
@MainActor
@Observable
public final class NessoMonitor {
  public struct Device: Hashable, Identifiable, Sendable {
    public let id: String
    public let name: String
  }

  /// Nessos currently connected to the Mac.
  public private(set) var devices: [Device] = []
  /// ID of the Nesso to listen to; empty means the first one found.
  public var selectedID = "" { didSet { activate() } }
  /// Deep-sleep timeout the Nesso uses while connected; 0 means never. Sent on every
  /// connection, since the Nesso may have been set by another Mac.
  public var standbyMinutes = 5 { didSet { sendSettings() } }
  /// Screen turned 180 degrees on the Nesso, which then points with its other end.
  public var flipScreen = false { didSet { sendSettings() } }
  public private(set) var connected = false
  public private(set) var battery: Int?
  /// The connected Nesso's firmware version [major, minor, patch]; nil while unknown, and for
  /// firmware older than the version report.
  public private(set) var firmwareVersion: [Int]?
  public private(set) var mode = NessoMode.laser
  public var pointerMode: PointerEffect { tracker.effect }

  @ObservationIgnored public var onPointer: ((PointerUpdate) -> Void)?
  @ObservationIgnored public var onButton: ((ClickerButton, Bool) -> Void)?

  @ObservationIgnored private let link = HIDLink(matching: [
    kIOHIDDeviceUsagePageKey: NessoReport.usagePage
  ])
  @ObservationIgnored private var tracker = NessoTracker()
  @ObservationIgnored private var active: HIDInterface?
  @ObservationIgnored private var versionTries = 0

  public init() {}

  public func start() {
    link.onAttach = { [unowned self] in
      // Shared open: macOS keeps the keyboard and mouse reports.
      $0.open()
      refresh()
    }
    link.onDetach = { [unowned self] _ in refresh() }
    link.onReport = { [unowned self] iface, bytes in
      guard iface === active, let report = NessoReport(bytes) else { return }
      if firmwareVersion == nil && versionTries < 2 { readVersion() }  // the link is up now
      let (pointer, buttons) = tracker.report(report)
      if let level = report.battery, level != battery { battery = level }
      if tracker.mode != mode { mode = tracker.mode }
      pointer.forEach { onPointer?($0) }
      buttons.forEach { onButton?($0, $1) }
    }
    link.start()
  }

  private func refresh() {
    devices = link.interfaces.map { Device(id: Self.id(of: $0), name: $0.product) }
    activate()
  }

  private func activate() {
    let ifaces = link.interfaces
    let chosen =
      ifaces.first { Self.id(of: $0) == selectedID } ?? (selectedID.isEmpty ? ifaces.first : nil)
    guard chosen !== active else { return }
    tracker.reset().forEach { onPointer?($0) }
    active = chosen
    connected = active != nil
    battery = nil
    firmwareVersion = nil
    versionTries = 0
    readVersion()
    sendSettings()
  }

  private func readVersion() {
    guard let active else { return }
    versionTries += 1
    firmwareVersion = NessoReport.version(active.getReport(NessoReport.reportID, size: 3))
  }

  private func sendSettings() {
    guard let active else { return }
    let result = active.setReport(
      NessoReport.settings(standbyMinutes: standbyMinutes, flipScreen: flipScreen))
    if result != kIOReturnSuccess {
      NSLog("Normii: Nesso settings not sent: \(String(format: "0x%08X", result))")
    }
  }

  /// The serial number (the Bluetooth address for BLE devices), else the location ID.
  private static func id(of iface: HIDInterface) -> String {
    if let serial = IOHIDDeviceGetProperty(iface.device, kIOHIDSerialNumberKey as CFString)
      as? String, !serial.isEmpty
    {
      return serial
    }
    return String(iface.locationID)
  }
}
