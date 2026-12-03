// normii-log: streams the clicker's motion as CSV while the pointer button is held.
//
// Usage: normii-log [--rate HZ] [--tidy]
//
// Each press prints a header, then one row per motion report (or, with --rate,
// per sample period); each release prints an empty line. Columns:
//   t      seconds since the press
//   dx,dy  motion counts summed over the sample period (+x right, +y down)
//   x,y    motion counts accumulated since the press
//   wheel,pan  wheel and horizontal-pan clicks summed over the sample period
// With --tidy, each sample becomes one `time,variable,value` row per column.
// The clicker fuses its sensors on board: the dongle only reports relative
// motion (125 Hz), no raw gyro or accelerometer values.
// Status messages go to stderr, so `normii-log > data.csv` gets the CSV only.

import Foundation
import NorwiiKit

setvbuf(stdout, nil, _IOLBF, 0)

func fail(_ message: String) -> Never {
  FileHandle.standardError.write(Data((message + "\n").utf8))
  exit(2)
}

func note(_ message: String) {
  FileHandle.standardError.write(Data((message + "\n").utf8))
}

var rate: Double?
var tidy = false
var arguments = CommandLine.arguments.dropFirst().makeIterator()
while let arg = arguments.next() {
  switch arg {
  case "--rate", "-r":
    guard let value = arguments.next().flatMap(Double.init), value > 0, value <= 1000 else {
      fail("--rate needs a frequency in Hz between 0 and 1000")
    }
    rate = value
  case "--tidy", "-t":
    tidy = true
  case "--help", "-h":
    print(
      """
      usage: normii-log [--rate HZ] [--tidy]
        -r, --rate HZ  resample at HZ (default: one row per report, ~125 Hz)
        -t, --tidy     tidy CSV: time,variable,value
      """)
    exit(0)
  default:
    fail("unknown option \(arg); see --help")
  }
}
// The sample timer is not in step with the reports, so near 125 Hz rows randomly get 0 or 2 reports.
if let rate, rate > 60 {
  note("note: the clicker reports at ~125 Hz; rates above 60 Hz alias, omit --rate for one row per report")
}

@MainActor
final class Logger {
  let device = DeviceMonitor()
  /// nil: one row per report.
  let period: TimeInterval?
  var pressedAt: TimeInterval?
  var timer: Timer?
  var dx = 0, dy = 0, x = 0, y = 0, wheel = 0, pan = 0

  let tidy: Bool

  init(rate: Double?, tidy: Bool) {
    period = rate.map { 1 / $0 }
    self.tidy = tidy
    device.onPointer = { [unowned self] update in
      switch update {
      case .press: press()
      case .release: release()
      case .move, .mode, .zoom: break
      }
    }
    device.onMouseReport = { [unowned self] report in
      guard pressedAt != nil else { return }
      dx += report.dx
      dy += report.dy
      wheel += report.wheel
      pan += report.pan
      if period == nil { sample() }
    }
  }

  func start() {
    device.start()
    let check = Timer(timeInterval: 1.5, repeats: false) { [unowned self] _ in
      MainActor.assumeIsolated { reportStatus() }
    }
    RunLoop.main.add(check, forMode: .common)
  }

  private func reportStatus() {
    guard device.donglePresent else {
      return note("Dongle not found (or Input Monitoring not granted to this terminal).")
    }
    switch device.mouseMode {
    case .denied:
      note("Cannot open the clicker's mouse interface: quit Normii, which holds it exclusively.")
    case .shared:
      note("Mouse interface shared with macOS: the cursor will move while logging.")
    default:
      break
    }
    if device.keyboardMode != .shared {
      note("Keyboard interface unavailable: holds will not be detected, only double-tap streams.")
    }
    note("Ready: hold the pointer button to log, Ctrl-C to quit.")
  }

  private func press() {
    pressedAt = ProcessInfo.processInfo.systemUptime
    dx = 0; dy = 0; x = 0; y = 0; wheel = 0; pan = 0
    print(tidy ? "#clear\ntime,variable,value" : "#clear\nt,dx,dy,x,y,wheel,pan")
    guard let period else { return }
    let timer = Timer(timeInterval: period, repeats: true) { [unowned self] _ in
      MainActor.assumeIsolated { sample() }
    }
    RunLoop.main.add(timer, forMode: .common)
    self.timer = timer
  }

  private func sample() {
    guard let pressedAt else { return }
    let t = ProcessInfo.processInfo.systemUptime - pressedAt
    x += dx
    y += dy
    let time = String(format: "%.4f", t)
    if tidy {
      let values = [("dx", dx), ("dy", dy), ("x", x), ("y", y), ("wheel", wheel), ("pan", pan)]
      for (variable, value) in values { print("\(time),\(variable),\(value)") }
    } else {
      print("\(time),\(dx),\(dy),\(x),\(y),\(wheel),\(pan)")
    }
    dx = 0; dy = 0; wheel = 0; pan = 0
  }

  private func release() {
    guard pressedAt != nil else { return }
    timer?.invalidate()
    timer = nil
    pressedAt = nil
    print("")
  }
}

let logger = Logger(rate: rate, tidy: tidy)
logger.start()
RunLoop.main.run()
