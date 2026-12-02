import Foundation
import Observation

/// Flashes the bundled Nesso N1 firmware over USB with the bundled espflash
/// (both copied into the app by build.sh).
@MainActor
@Observable
final class FirmwareInstaller {
  /// The latest espflash output line, or what went wrong.
  private(set) var status = ""
  private(set) var isRunning = false

  @ObservationIgnored private let tool = Bundle.main.url(
    forResource: "espflash", withExtension: nil)
  @ObservationIgnored private let image = Bundle.main.url(
    forResource: "nesso", withExtension: "bin")
  @ObservationIgnored private var lastLine = ""

  var isAvailable: Bool { tool != nil && image != nil }

  func install() {
    guard let tool, let image, !isRunning else { return }
    // The ESP32-C6 shows up as a USB Serial/JTAG modem.
    let ports = ((try? FileManager.default.contentsOfDirectory(atPath: "/dev")) ?? [])
      .filter { $0.hasPrefix("cu.usbmodem") }
    guard ports.count == 1 else {
      status =
        ports.isEmpty
        ? "Connect the Nesso with USB-C." : "Several USB serial devices: unplug all but the Nesso."
      return
    }

    let process = Process()
    process.executableURL = tool
    process.arguments = [
      "write-bin", "--non-interactive", "--skip-update-check", "--port", "/dev/" + ports[0], "0x0",
      image.path,
    ]
    process.standardInput = FileHandle.nullDevice
    let pipe = Pipe()
    process.standardOutput = pipe
    process.standardError = pipe
    pipe.fileHandleForReading.readabilityHandler = { handle in
      let data = handle.availableData
      if data.isEmpty { handle.readabilityHandler = nil }
      DispatchQueue.main.async { MainActor.assumeIsolated { self.received(data) } }
    }
    process.terminationHandler = { process in
      let ok = process.terminationStatus == 0
      DispatchQueue.main.async { MainActor.assumeIsolated { self.finished(ok) } }
    }
    do {
      try process.run()
      isRunning = true
      status = "Starting…"
    } catch {
      status = "Could not run espflash: \(error.localizedDescription)"
    }
  }

  private func received(_ data: Data) {
    let lines = String(decoding: data, as: UTF8.self)
      .replacing(/\u{1B}\[[0-9;]*[A-Za-z]/, with: "")
      .split(whereSeparator: { $0 == "\n" || $0 == "\r" })
      .map { $0.trimmingCharacters(in: .whitespaces) }
      .filter { !$0.isEmpty }
    guard let line = lines.last else { return }
    lastLine = line
    if isRunning { status = line }
  }

  private func finished(_ ok: Bool) {
    isRunning = false
    status =
      ok
      ? "Installed. Pair the Nesso in Bluetooth settings (forget it there first if it was paired)."
      : "Failed: \(lastLine)"
  }
}
