import Foundation
import IOKit.hid

public enum HIDInterfaceKind: String, Sendable {
  case keyboard, mouse, vendor, other
}

/// One HID interface of the dongle (the dongle exposes keyboard, mouse and vendor).
@MainActor
public final class HIDInterface {
  public let device: IOHIDDevice
  public let kind: HIDInterfaceKind
  public let usagePage: Int
  public let usage: Int
  public let productID: Int
  public let locationID: Int
  public let product: String
  public private(set) var isOpen = false
  public private(set) var isSeized = false

  fileprivate weak var link: HIDLink?
  private let buffer: ReportBuffer

  init(device: IOHIDDevice, link: HIDLink) {
    self.device = device
    self.link = link
    usagePage = Self.intProperty(device, kIOHIDPrimaryUsagePageKey)
    usage = Self.intProperty(device, kIOHIDPrimaryUsageKey)
    productID = Self.intProperty(device, kIOHIDProductIDKey)
    locationID = Self.intProperty(device, kIOHIDLocationIDKey)
    product =
      IOHIDDeviceGetProperty(device, kIOHIDProductKey as CFString) as? String ?? "?"
    switch (usagePage, usage) {
    case (0x01, 0x06): kind = .keyboard
    case (0x01, 0x02): kind = .mouse
    case (0xFF00, _): kind = .vendor
    default: kind = .other
    }
    let size = max(Self.intProperty(device, kIOHIDMaxInputReportSizeKey), 8)
    buffer = ReportBuffer(size: size)
  }

  /// Registry IDs of this interface's service and everything below it (e.g. the
  /// HID event service whose ID macOS stamps on the events it generates).
  public var serviceRegistryIDs: Set<UInt64> {
    var ids: Set<UInt64> = []
    let service = IOHIDDeviceGetService(device)
    var id: UInt64 = 0
    if IORegistryEntryGetRegistryEntryID(service, &id) == KERN_SUCCESS { ids.insert(id) }
    var iterator: io_iterator_t = 0
    guard
      IORegistryEntryCreateIterator(
        service, kIOServicePlane, IOOptionBits(kIORegistryIterateRecursively), &iterator)
        == KERN_SUCCESS
    else { return ids }
    defer { IOObjectRelease(iterator) }
    while case let child = IOIteratorNext(iterator), child != 0 {
      if IORegistryEntryGetRegistryEntryID(child, &id) == KERN_SUCCESS { ids.insert(id) }
      IOObjectRelease(child)
    }
    return ids
  }

  /// Opens the interface; `seize` grabs it exclusively so macOS stops seeing its events.
  @discardableResult
  public func open(seize: Bool = false) -> IOReturn {
    if isOpen {
      if isSeized == seize { return kIOReturnSuccess }
      close()
    }
    let options = seize ? kIOHIDOptionsTypeSeizeDevice : kIOHIDOptionsTypeNone
    let result = IOHIDDeviceOpen(device, IOOptionBits(options))
    if result == kIOReturnSuccess {
      isOpen = true
      isSeized = seize
    }
    return result
  }

  public func close() {
    guard isOpen else { return }
    IOHIDDeviceClose(device, IOOptionBits(kIOHIDOptionsTypeNone))
    isOpen = false
    isSeized = false
  }

  /// Reads a report of `size` bytes after the ID; the result starts with the report ID,
  /// whether or not the stack returns it. nil on failure.
  public func getReport(_ reportID: UInt8, size: Int, type: IOHIDReportType = kIOHIDReportTypeFeature)
    -> [UInt8]?
  {
    var buffer = [UInt8](repeating: 0, count: size + 1)
    var length = CFIndex(buffer.count)
    guard IOHIDDeviceGetReport(device, type, CFIndex(reportID), &buffer, &length) == kIOReturnSuccess
    else { return nil }
    let bytes = Array(buffer.prefix(length))
    return bytes.count == size ? [reportID] + bytes : bytes
  }

  /// Sends a report whose first byte is the report ID.
  @discardableResult
  public func setReport(_ bytes: [UInt8], type: IOHIDReportType = kIOHIDReportTypeOutput)
    -> IOReturn
  {
    guard let reportID = bytes.first else { return kIOReturnBadArgument }
    return bytes.withUnsafeBufferPointer {
      IOHIDDeviceSetReport(device, type, CFIndex(reportID), $0.baseAddress!, $0.count)
    }
  }

  fileprivate func registerInputCallback() {
    let context = Unmanaged.passUnretained(self).toOpaque()
    IOHIDDeviceRegisterInputReportCallback(
      device, buffer.pointer, buffer.size,
      { context, _, _, _, reportID, report, length in
        guard let context else { return }
        let iface = Unmanaged<HIDInterface>.fromOpaque(context).takeUnretainedValue()
        var bytes = Array(UnsafeBufferPointer(start: report, count: length))
        // Some stacks strip the report ID from the buffer; normalise to "ID first".
        if reportID != 0, bytes.first != UInt8(truncatingIfNeeded: reportID) {
          bytes.insert(UInt8(truncatingIfNeeded: reportID), at: 0)
        }
        MainActor.assumeIsolated {
          iface.link?.onReport?(iface, bytes)
        }
      }, context)
  }

  fileprivate func unregisterInputCallback() {
    IOHIDDeviceRegisterInputReportCallback(device, buffer.pointer, buffer.size, nil, nil)
  }

  private static func intProperty(_ device: IOHIDDevice, _ key: String) -> Int {
    (IOHIDDeviceGetProperty(device, key as CFString) as? NSNumber)?.intValue ?? 0
  }
}

/// Input report storage that must outlive the IOKit callback registration.
private final class ReportBuffer {
  let size: Int
  let pointer: UnsafeMutablePointer<UInt8>

  init(size: Int) {
    self.size = size
    pointer = .allocate(capacity: size)
    pointer.initialize(repeating: 0, count: size)
  }

  deinit { pointer.deallocate() }
}

/// Watches for matching HID devices (Norwii dongles by default) and delivers their
/// input reports on the main run loop.
@MainActor
public final class HIDLink {
  public var onAttach: ((HIDInterface) -> Void)?
  public var onDetach: ((HIDInterface) -> Void)?
  /// Input report, report ID first.
  public var onReport: ((HIDInterface, [UInt8]) -> Void)?

  public private(set) var interfaces: [HIDInterface] = []

  private let manager: IOHIDManager
  private var started = false

  public init(matching: [String: Any] = [kIOHIDVendorIDKey: NorwiiDongle.vendorID]) {
    manager = IOHIDManagerCreate(kCFAllocatorDefault, IOOptionBits(kIOHIDOptionsTypeNone))
    IOHIDManagerSetDeviceMatching(manager, matching as CFDictionary)
  }

  public func start() {
    guard !started else { return }
    started = true
    let context = Unmanaged.passUnretained(self).toOpaque()
    IOHIDManagerRegisterDeviceMatchingCallback(
      manager,
      { context, _, _, device in
        guard let context else { return }
        let link = Unmanaged<HIDLink>.fromOpaque(context).takeUnretainedValue()
        MainActor.assumeIsolated { link.attach(device) }
      }, context)
    IOHIDManagerRegisterDeviceRemovalCallback(
      manager,
      { context, _, _, device in
        guard let context else { return }
        let link = Unmanaged<HIDLink>.fromOpaque(context).takeUnretainedValue()
        MainActor.assumeIsolated { link.detach(device) }
      }, context)
    IOHIDManagerScheduleWithRunLoop(
      manager, CFRunLoopGetMain(), CFRunLoopMode.commonModes.rawValue)
  }

  public func stop() {
    guard started else { return }
    started = false
    for iface in interfaces { detach(iface.device) }
    IOHIDManagerUnscheduleFromRunLoop(
      manager, CFRunLoopGetMain(), CFRunLoopMode.commonModes.rawValue)
  }

  public func interface(_ kind: HIDInterfaceKind) -> HIDInterface? {
    interfaces.first { $0.kind == kind }
  }

  private func attach(_ device: IOHIDDevice) {
    guard !interfaces.contains(where: { $0.device == device }) else { return }
    let iface = HIDInterface(device: device, link: self)
    iface.registerInputCallback()
    interfaces.append(iface)
    onAttach?(iface)
  }

  private func detach(_ device: IOHIDDevice) {
    guard let index = interfaces.firstIndex(where: { $0.device == device }) else { return }
    let iface = interfaces.remove(at: index)
    iface.unregisterInputCallback()
    iface.close()
    onDetach?(iface)
  }
}
