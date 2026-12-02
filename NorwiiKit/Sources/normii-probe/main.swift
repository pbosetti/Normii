// normii-probe: dumps every input report of a Norwii dongle and sends vendor
// queries, to reverse-engineer the protocol.
//
// Usage: normii-probe [--seize-mouse] [--keyboard] [--seize-keyboard] [--auto] [--effect HEX]
//                     [--duration SECONDS] [--script] [--out FILE] [--nesso]
// --nesso watches paired Nesso N1 boards (vendor page 0xFF4E) instead of the dongle.
// --script prompts a fixed sequence of gestures (with and without the app
// mouse effect) and marks each step in the log.
// Stdin commands: b (battery), s (TX status), e HEX (app mouse effect),
//                 c (close effect), x HEX… (raw frame), q (quit)

import Foundation
import IOKit.hid
import NorwiiKit

setvbuf(stdout, nil, _IOLBF, 0)

struct Options {
  var seizeMouse = false
  var keyboard = false
  var seizeKeyboard = false
  var auto = false
  var effect: UInt8?
  var duration: TimeInterval?
  var script = false
  var out: String?
  var nesso = false

  init(_ args: [String]) {
    var it = args.dropFirst().makeIterator()
    while let arg = it.next() {
      switch arg {
      case "--seize-mouse": seizeMouse = true
      case "--keyboard": keyboard = true
      case "--seize-keyboard":
        keyboard = true
        seizeKeyboard = true
      case "--auto": auto = true
      case "--effect": effect = it.next().flatMap { UInt8($0, radix: 16) }
      case "--duration": duration = it.next().flatMap { TimeInterval($0) }
      case "--script": script = true
      case "--out": out = it.next()
      case "--nesso": nesso = true
      default:
        print("unknown option \(arg)")
        exit(2)
      }
    }
  }
}

@MainActor
final class Probe {
  let options: Options
  let link: HIDLink
  let t0 = ProcessInfo.processInfo.systemUptime
  var timer: Timer?
  let outFile: FileHandle?

  init(options: Options) {
    self.options = options
    link =
      options.nesso
      ? HIDLink(matching: [kIOHIDDeviceUsagePageKey: NessoReport.usagePage]) : HIDLink()
    if let path = options.out {
      FileManager.default.createFile(atPath: path, contents: nil)
      outFile = FileHandle(forWritingAtPath: path)
    } else {
      outFile = nil
    }
  }

  func log(_ msg: String) {
    let t = ProcessInfo.processInfo.systemUptime - t0
    let line = String(format: "%9.3f  ", t) + msg
    if let outFile {
      outFile.write(Data((line + "\n").utf8))
      // Keep the terminal readable: only show non-mouse lines while logging to file.
      if !msg.hasPrefix("RX mouse") { print(line) }
    } else {
      print(line)
    }
  }

  struct Step {
    let label: String
    let seconds: Int
    var action: (@MainActor (Probe) -> Void)? = nil
  }

  static let gestureSteps: [Step] = [
    Step(label: "Keep the clicker still, touch nothing", seconds: 4),
    Step(label: "ONE short TAP on the pointer button", seconds: 5),
    Step(label: "HOLD the pointer button ~3 s while moving, then release", seconds: 7),
    Step(label: "DOUBLE-TAP the pointer button (no hold), then let go", seconds: 5),
    Step(label: "Don't touch anything, just move the clicker around", seconds: 5),
    Step(label: "ONE short TAP on the pointer button", seconds: 5),
    Step(label: "HOLD the pointer button ~3 s while moving, then release", seconds: 7),
    Step(label: "DOUBLE-TAP the pointer button (no hold), then let go", seconds: 5),
    Step(label: "Don't touch anything, just move the clicker around", seconds: 5),
  ]

  func runScript() {
    var steps: [Step] = [
      Step(label: "Part A: effect OFF", seconds: 1) {
        $0.send(NorwiiCommand.closeAppMouseEffect, "close effect")
      }
    ]
    steps += Self.gestureSteps
    steps.append(
      Step(label: "Part B: effect ON (01)", seconds: 1) {
        $0.send(NorwiiCommand.appMouseEffect(0x01), "app mouse effect")
      })
    steps += Self.gestureSteps
    steps.append(
      Step(label: "Finished, thank you", seconds: 1) {
        $0.send(NorwiiCommand.closeAppMouseEffect, "close effect")
      })
    runStep(steps[...], index: 1)
  }

  private func runStep(_ steps: ArraySlice<Step>, index: Int) {
    guard let step = steps.first else { quit() }
    log("=== STEP \(index): \(step.label) (\(step.seconds) s)")
    step.action?(self)
    for remaining in stride(from: step.seconds, to: 0, by: -1) {
      let delay = TimeInterval(step.seconds - remaining)
      Timer.scheduledTimer(withTimeInterval: delay, repeats: false) { _ in
        print("      \(remaining)…")
      }
    }
    Timer.scheduledTimer(withTimeInterval: TimeInterval(step.seconds), repeats: false) { _ in
      MainActor.assumeIsolated { self.runStep(steps.dropFirst(), index: index + 1) }
    }
  }

  func start() {
    link.onAttach = { [unowned self] iface in
      log(
        "ATTACH \(iface.kind) page=0x\(String(iface.usagePage, radix: 16)) "
          + "usage=0x\(String(iface.usage, radix: 16)) "
          + "pid=0x\(String(iface.productID, radix: 16)) "
          + "loc=0x\(String(iface.locationID, radix: 16)) \(iface.product)")
      let result: IOReturn
      switch iface.kind {
      case _ where options.nesso:
        result = iface.open()
      case .vendor:
        result = iface.open()
      case .mouse:
        result = iface.open(seize: options.seizeMouse)
      case .keyboard where options.keyboard:
        result = iface.open(seize: options.seizeKeyboard)
      default:
        return
      }
      log("  open \(iface.kind) -> \(describe(result))")
      if iface.kind == .vendor {
        if let effect = options.effect {
          send(NorwiiCommand.appMouseEffect(effect), "app mouse effect")
        }
        if options.auto {
          send(NorwiiCommand.queryBattery, "battery")
          send(NorwiiCommand.queryTXStatus, "tx status")
        }
      }
    }
    link.onDetach = { [unowned self] iface in
      log("DETACH \(iface.kind)")
    }
    link.onReport = { [unowned self] iface, bytes in
      var line = "RX \(iface.kind.rawValue.padding(toLength: 8, withPad: " ", startingAt: 0)) "
      line += bytes.hexString
      if iface.kind == .mouse, let m = MouseReport(bytes) {
        line += "   [btn=\(m.buttons) dx=\(m.dx) dy=\(m.dy) wheel=\(m.wheel) pan=\(m.pan)]"
      }
      log(line)
    }
    link.start()

    if options.auto {
      timer = Timer.scheduledTimer(withTimeInterval: 5, repeats: true) { _ in
        MainActor.assumeIsolated {
          self.send(NorwiiCommand.queryBattery, "battery")
          self.send(NorwiiCommand.queryTXStatus, "tx status")
        }
      }
    }
  }

  func send(_ frame: [UInt8], _ label: String) {
    guard let vendor = link.interface(.vendor) else {
      log("no vendor interface")
      return
    }
    let result = vendor.setReport(frame)
    log("TX \(label): \(frame.hexString) -> \(describe(result))")
  }

  func command(_ line: String) {
    let parts = line.split(separator: " ").map(String.init)
    guard let cmd = parts.first else { return }
    switch cmd {
    case "b": send(NorwiiCommand.queryBattery, "battery")
    case "s": send(NorwiiCommand.queryTXStatus, "tx status")
    case "e":
      guard parts.count > 1, let mode = UInt8(parts[1], radix: 16) else { return }
      send(NorwiiCommand.appMouseEffect(mode), "app mouse effect")
    case "c": send(NorwiiCommand.closeAppMouseEffect, "close effect")
    case "x":
      var frame = parts.dropFirst().compactMap { UInt8($0, radix: 16) }
      while frame.count < NorwiiCommand.frameLength { frame.append(0) }
      send(frame, "raw")
    case "q": quit()
    default: log("commands: b s e<hex> c x<hex…> q")
    }
  }

  func quit() -> Never {
    link.stop()
    try? outFile?.close()
    exit(0)
  }

  private func describe(_ r: IOReturn) -> String {
    r == kIOReturnSuccess ? "ok" : String(format: "error 0x%08X", UInt32(bitPattern: r))
  }
}

/// Feeds a capture log through KeyboardFilter and PointerTracker and prints
/// what Normii would show.
func replay(_ path: String) -> Never {
  guard let text = try? String(contentsOfFile: path, encoding: .utf8) else {
    print("cannot read \(path)")
    exit(1)
  }
  var filter = KeyboardFilter()
  var tracker = PointerTracker()
  var moves = 0
  func show(_ updates: [PointerUpdate], _ t: TimeInterval) {
    for update in updates {
      if case .move = update {
        moves += 1
        continue
      }
      print(String(format: "%9.3f  ", t) + "\(update)" + (update == .release ? "  (\(moves) moves)" : ""))
      if update == .release { moves = 0 }
    }
  }
  for line in text.split(separator: "\n") {
    let fields = line.split(separator: " ", omittingEmptySubsequences: true)
    guard let t = fields.first.flatMap({ TimeInterval($0) }) else { continue }
    if line.contains("=== STEP") {
      show(tracker.tick(at: t), t)
      print(line)
      continue
    }
    guard fields.count > 3, fields[1] == "RX" else { continue }
    show(tracker.tick(at: t), t)
    let bytes = fields.dropFirst(3).prefix { $0 != "[btn" && !$0.hasPrefix("[") }
      .compactMap { UInt8($0, radix: 16) }
    switch fields[2] {
    case "mouse":
      if let report = MouseReport(bytes) { show(tracker.mouse(report, at: t), t) }
    case "keyboard":
      if let report = KeyboardReport(bytes) {
        let (events, shortcuts) = filter.process(report)
        for shortcut in shortcuts { show(tracker.shortcut(shortcut, at: t), t) }
        for event in events { print(String(format: "%9.3f  ", t) + "key \(event)") }
      }
    default:
      break
    }
  }
  exit(0)
}

if let index = CommandLine.arguments.firstIndex(of: "--replay"),
  index + 1 < CommandLine.arguments.count
{
  replay(CommandLine.arguments[index + 1])
}

let probe = Probe(options: Options(CommandLine.arguments))
probe.start()

FileHandle.standardInput.readabilityHandler = { handle in
  let data = handle.availableData
  guard !data.isEmpty, let text = String(data: data, encoding: .utf8) else { return }
  for line in text.split(separator: "\n") {
    let cmd = String(line)
    Task { @MainActor in probe.command(cmd) }
  }
}

if probe.options.script {
  // Give the dongle a moment to enumerate before the first step.
  Timer.scheduledTimer(withTimeInterval: 1, repeats: false) { _ in
    MainActor.assumeIsolated { probe.runScript() }
  }
  RunLoop.main.run()
} else if let duration = probe.options.duration {
  RunLoop.main.run(until: Date(timeIntervalSinceNow: duration))
  probe.quit()
} else {
  RunLoop.main.run()
}
