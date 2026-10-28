import Foundation

/// USB identifiers of the Norwii 2.4 GHz dongle.
public enum NorwiiDongle {
  public static let vendorID = 0x3243
  public static let knownProductIDs: Set<Int> = [0x0122]
}

/// Commands sent on the vendor interface (usage page 0xFF00) as output report 0x81.
///
/// Frames are `81 4B <op> <sub> …` (8 bytes including the report ID), where
/// op 0x51 ('Q') is a query and op 0x52 ('R') a setting.
public enum NorwiiCommand {
  public static let reportID: UInt8 = 0x81
  public static let frameLength = 8

  public static func query(_ sub: UInt8) -> [UInt8] {
    [reportID, 0x4B, 0x51, sub, 0, 0, 0, 0]
  }

  public static let queryBattery = query(0x02)
  public static let queryTXStatus = query(0x04)

  /// Tells the dongle that a companion app renders the pointer effect.
  /// `mode` is 0x01, 0x03, 0x05 or 0x11 depending on the effect; 0 disables it.
  public static func appMouseEffect(_ mode: UInt8) -> [UInt8] {
    [reportID, 0x4B, 0x52, 0x03, mode, 0x02, 0, 0]
  }

  public static let closeAppMouseEffect = appMouseEffect(0)
}

/// Mouse interface report 1: 5 buttons, 12-bit relative X/Y, wheel, AC pan.
public struct MouseReport: Equatable, Sendable {
  public static let reportID: UInt8 = 0x01

  public var buttons: UInt8
  public var dx: Int
  public var dy: Int
  public var wheel: Int
  public var pan: Int

  public init(buttons: UInt8, dx: Int, dy: Int, wheel: Int = 0, pan: Int = 0) {
    self.buttons = buttons
    self.dx = dx
    self.dy = dy
    self.wheel = wheel
    self.pan = pan
  }

  /// Parses a report including its leading report ID byte.
  public init?(_ bytes: [UInt8]) {
    guard bytes.count >= 5, bytes[0] == Self.reportID else { return nil }
    buttons = bytes[1] & 0x1F
    dx = Self.signExtend12(Int(bytes[2]) | Int(bytes[3] & 0x0F) << 8)
    dy = Self.signExtend12(Int(bytes[3]) >> 4 | Int(bytes[4]) << 4)
    wheel = bytes.count > 5 ? Int(Int8(bitPattern: bytes[5])) : 0
    pan = bytes.count > 6 ? Int(Int8(bitPattern: bytes[6])) : 0
  }

  private static func signExtend12(_ v: Int) -> Int {
    v & 0x800 != 0 ? v - 0x1000 : v
  }
}

/// Mouse interface report 2: consumer-control bitmap (24 usages).
public struct ConsumerReport: Equatable, Sendable {
  public static let reportID: UInt8 = 0x02

  /// Usage for each bit, in report descriptor order.
  static let bitUsages: [UInt16] = [
    0xB5, 0xB6, 0x45, 0xCD, 0xE2, 0xE9, 0xEA, 0xB2, 0x9C, 0x9D, 0x224, 0x225,
    0xB7, 0x227, 0x22A, 0x192, 0x194, 0x209, 0xB4, 0xB3, 0x209, 0x8D, 0xB0, 0xB1,
  ]

  public var usages: Set<UInt16>

  public init?(_ bytes: [UInt8]) {
    guard bytes.count >= 4, bytes[0] == Self.reportID else { return nil }
    let bits = Int(bytes[1]) | Int(bytes[2]) << 8 | Int(bytes[3]) << 16
    usages = Set(Self.bitUsages.indices.filter { bits & (1 << $0) != 0 }.map { Self.bitUsages[$0] })
  }
}

/// Consumer keys Normii forwards to macOS when it owns the mouse interface.
public enum ConsumerKey: Hashable, Sendable {
  case volumeUp, volumeDown, mute, playPause, nextTrack, previousTrack

  public init?(usage: UInt16) {
    switch usage {
    case 0xE9: self = .volumeUp
    case 0xEA: self = .volumeDown
    case 0xE2: self = .mute
    case 0xCD: self = .playPause
    case 0xB5: self = .nextTrack
    case 0xB6: self = .previousTrack
    default: return nil
    }
  }
}

/// Keyboard interface report: `[modifiers, k1…k6]` (the Norwii descriptor has no reserved byte).
public struct KeyboardReport: Equatable, Sendable {
  public var modifiers: UInt8
  public var keys: [UInt8]

  public init(modifiers: UInt8, keys: [UInt8]) {
    self.modifiers = modifiers
    self.keys = keys
  }

  public init?(_ bytes: [UInt8]) {
    guard bytes.count >= 2 else { return nil }
    modifiers = bytes[0]
    // A standard 8-byte boot report carries a reserved byte after the modifiers.
    let keyBytes = bytes.count >= 8 ? bytes[2...] : bytes[1...]
    // 0x01…0x03 are rollover/error codes, not keys.
    keys = keyBytes.filter { $0 > 0x03 }
  }
}

/// Input report 0x03 on the vendor interface.
public enum VendorEvent: Equatable, Sendable {
  /// Link status of the clicker, see `LinkCode`.
  case link(UInt8)
  /// Battery level in percent.
  case battery(Int)
  case other([UInt8])

  public init?(_ bytes: [UInt8]) {
    guard bytes.count >= 4, bytes[0] == 0x03 else { return nil }
    switch (bytes[1], bytes[2]) {
    case (0x41, 0x00): self = .link(bytes[3])
    case (0x21, 0x06): self = .battery(Int(bytes[3]))
    default: self = .other(bytes)
    }
  }
}

public enum LinkCode {
  public static let online: UInt8 = 0x01
  public static let offline: UInt8 = 0x02
  public static let idle: UInt8 = 0x04
  public static let wake: UInt8 = 0x08
}

extension Array where Element == UInt8 {
  public var hexString: String {
    map { String(format: "%02X", $0) }.joined(separator: " ")
  }
}
