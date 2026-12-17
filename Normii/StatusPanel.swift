import NorwiiKit
import SwiftUI

struct StatusPanel: View {
  let model: AppModel
  /// This build's version, from the latest vX.Y.Z git tag (build.sh, CI).
  private let version =
    Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0.0.1"

  var body: some View {
    @Bindable var settings = model.settings
    let device = model.device

    VStack(alignment: .leading, spacing: 12) {
      HStack {
        Text("Normii").font(.headline)
        Text(version).italic().foregroundStyle(.secondary)
        Spacer()
        Picker("Controller", selection: $settings.controller) {
          Text("Norwii").tag(Controller.norwii)
          Text("Nesso").tag(Controller.nesso)
        }
        .pickerStyle(.segmented).labelsHidden().fixedSize()
      }

      VStack(alignment: .leading, spacing: 6) {
        if model.usesNesso {
          nessoStatus
        } else {
          StatusRow(
            title: "Dongle", ok: device.donglePresent,
            detail: device.donglePresent ? "Connected" : "Not found")
          StatusRow(title: "Presenter", ok: device.clicker == .connected, detail: clickerText)
          modeRow(
            model.pointerMode == .laser
              ? ("light.max", "Laser") : ("plus.magnifyingglass", "Magnifier"))
          if device.clicker == .connected { batteryRow(device.battery) }
        }
      }

      warnings

      Divider()

      Text("Laser").font(.subheadline.bold())
      HStack(spacing: 8) {
        ForEach(LaserColor.allCases) { color in
          Circle()
            .fill(Color(nsColor: color.nsColor))
            .frame(width: 18, height: 18)
            .overlay(
              Circle().stroke(Color.primary, lineWidth: settings.laserColor == color ? 2 : 0)
                .padding(-3)
            )
            .onTapGesture { settings.laserColor = color }
        }
        Spacer()
        Button("Try") { model.preview(.laser) }.controlSize(.small)
      }
      LabeledSlider(title: "Size", value: $settings.laserSize, range: 8...40, format: "%.0f pt")

      Text("Magnifier").font(.subheadline.bold())
      LabeledSlider(title: "Zoom", value: $settings.magnifierZoom, range: 1.25...5, format: "%.2g×")
      LabeledSlider(
        title: "Diameter", value: $settings.magnifierDiameter, range: 150...600, format: "%.0f pt")
      HStack {
        Spacer()
        Button("Try") { model.preview(.magnifier) }.controlSize(.small)
      }

      LabeledSlider(
        title: "Speed", value: $settings.sensitivity, range: 0.3...3, format: "%.1f×")
      Picker("Screen", selection: $settings.pointerScreen) {
        Text("All screens").tag(0)
        ForEach(NSScreen.screens, id: \.displayID) { screen in
          Text(screen.localizedName).tag(Int(screen.displayID))
        }
      }

      Text("Hold the pointer button to show the current mode; double-tap it to switch mode.")
        .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)

      Divider()

      buttonMappings

      Divider()

      Toggle("Show battery percentage", isOn: $settings.showBatteryPercent)
      Toggle(
        "Launch at login",
        isOn: Binding(get: { model.launchAtLogin }, set: { model.setLaunchAtLogin($0) }))

      HStack {
        Spacer()
        Button("Quit Normii") { NSApp.terminate(nil) }
      }
    }
    .padding(14)
    .frame(width: 320)
    .onDisappear { model.cancelLearning() }
  }

  @ViewBuilder private var nessoStatus: some View {
    let nesso = model.nesso
    Picker(
      "Device",
      selection: Binding(get: { model.settings.nessoID }, set: { model.selectNesso($0) })
    ) {
      Text(nesso.devices.isEmpty ? "None connected" : "First connected").tag("")
      ForEach(nesso.devices) { Text($0.name).tag($0.id) }
      // Keep a remembered Nesso selectable while it is off.
      if !model.settings.nessoID.isEmpty,
        !nesso.devices.contains(where: { $0.id == model.settings.nessoID })
      {
        Text("Remembered (off)").tag(model.settings.nessoID)
      }
    }
    StatusRow(
      title: "Nesso", ok: nesso.connected,
      detail: nesso.connected ? "Connected" : "Pair it in Bluetooth settings")
    if nesso.connected {
      switch nesso.mode {
      case .laser: modeRow(("light.max", "Laser"))
      case .lens: modeRow(("plus.magnifyingglass", "Magnifier"))
      case .mouse: modeRow(("computermouse", "Mouse"))
      }
      batteryRow(nesso.battery)
    }
    Picker(
      "Standby",
      selection: Binding(
        get: { model.settings.nessoStandby }, set: { model.setNessoStandby($0) })
    ) {
      Text("Never").tag(0)
      ForEach([5, 10, 20, 45], id: \.self) { Text("After \($0) min").tag($0) }
    }
    Toggle(
      "Flip screen",
      isOn: Binding(get: { model.settings.nessoFlip }, set: { model.setNessoFlip($0) }))
    HStack {
      Text("Pointer").frame(width: 70, alignment: .leading)
      Text("\(Int(model.position.x)), \(Int(model.position.y))")
        .monospacedDigit().foregroundStyle(.secondary)
    }
    HStack {
      Text("Firmware").frame(width: 70, alignment: .leading)
      if let v = nesso.firmwareVersion, nesso.connected {
        Text(v.map(String.init).joined(separator: ".")).foregroundStyle(.secondary)
      }
      if model.firmware.isRunning { ProgressView().controlSize(.small) }
      Spacer()
      Button("Install…") { model.firmware.install() }
        .controlSize(.small)
        .disabled(!model.firmware.isAvailable || model.firmware.isRunning)
    }
    let status =
      model.firmware.isAvailable
      ? model.firmware.status : "Not bundled: run ./build.sh with arduino-cli and espflash."
    if !status.isEmpty {
      Text(status).font(.caption).foregroundStyle(.secondary)
        .lineLimit(3).fixedSize(horizontal: false, vertical: true)
    }
  }

  private func modeRow(_ mode: (symbol: String, name: String)) -> some View {
    HStack {
      Text("Mode").frame(width: 70, alignment: .leading)
      Image(systemName: mode.symbol)
      Text(mode.name).foregroundStyle(.secondary)
    }
  }

  @ViewBuilder private func batteryRow(_ battery: Int?) -> some View {
    if let battery {
      HStack {
        Text("Battery").frame(width: 70, alignment: .leading)
        Gauge(value: Double(battery), in: 0...100) {}
          .gaugeStyle(.accessoryLinearCapacity)
          .tint(battery <= 15 ? .red : .green)
        Text("\(battery)%").monospacedDigit().frame(width: 40, alignment: .trailing)
      }
    }
  }

  @ViewBuilder private var buttonMappings: some View {
    Text("Button shortcuts").font(.subheadline.bold())
    ForEach(model.settings.buttonMappings) { mapping in
      HStack {
        Text(mapping.button.displayName).lineLimit(1).truncationMode(.middle)
        Image(systemName: "arrow.right").foregroundStyle(.secondary)
        Text(mapping.shortcut.displayName).monospaced()
        Spacer()
        Button {
          model.removeMapping(mapping)
        } label: {
          Image(systemName: "minus.circle.fill").foregroundStyle(.secondary)
        }
        .buttonStyle(.borderless)
        .help("Remove")
      }
    }
    HStack {
      switch model.learning {
      case .idle:
        Text(
          model.settings.buttonMappings.isEmpty
            ? (model.usesNesso
              ? "Make a swipe up or down type a shortcut."
              : "Make a clicker button (e.g. a side one) type a shortcut.") : ""
        )
        .font(.caption).foregroundStyle(.secondary)
        Spacer()
        Button("Add…") { model.startLearning() }.controlSize(.small)
      case .button:
        ProgressView().controlSize(.small)
        Text(model.usesNesso ? "Swipe up or down on the Nesso…" : "Press a button on the clicker…")
          .font(.callout)
        Spacer()
        Button("Cancel") { model.cancelLearning() }.controlSize(.small)
      case .shortcut(let button):
        Image(systemName: "keyboard")
        Text("Type the shortcut for \(button.displayName)…").font(.callout).lineLimit(2)
        Spacer()
        Button("Cancel") { model.cancelLearning() }.controlSize(.small)
      }
    }
  }

  private var clickerText: String {
    switch model.device.clicker {
    case .connected: "Connected"
    case .disconnected: "Off or out of range"
    case .unknown: model.device.donglePresent ? "Waiting…" : "—"
    }
  }

  @ViewBuilder private var warnings: some View {
    let permissions = model.permissions
    VStack(alignment: .leading, spacing: 6) {
      if model.usesNesso
        ? !permissions.inputMonitoring
        : model.device.mouseMode == .denied || model.device.keyboardMode == .denied
          || (model.device.donglePresent && !permissions.inputMonitoring)
      {
        Warning(text: "Input Monitoring is needed to read the clicker.") {
          Permissions.openSettings(.inputMonitoring)
        }
      }
      if !permissions.accessibility {
        Warning(
          text: model.usesNesso
            ? "Accessibility is needed to type button shortcuts."
            : "Accessibility is needed to filter the clicker's ⌘A/⌘L keys."
        ) {
          Permissions.openSettings(.accessibility)
        }
      }
      if !permissions.screenRecording {
        Warning(text: "Screen Recording is needed by the magnifier.") {
          Permissions.openSettings(.screenRecording)
        }
      }
      if model.usesNesso, model.nesso.connected, let text = firmwareMismatch {
        Warning(
          text: text, button: "Install…",
          action: model.firmware.isAvailable && !model.firmware.isRunning
            ? { model.firmware.install() } : nil)
      }
      if model.originalAppRunning, !model.usesNesso {
        Warning(text: "Quit Norwii Presenter: it competes for the dongle.", action: nil)
      }
    }
  }
}

extension StatusPanel {
  /// Major and minor must match; nil when they do.
  fileprivate var firmwareMismatch: String? {
    guard let firmware = model.nesso.firmwareVersion else {
      return "The Nesso's firmware is older than this Normii (\(version)): install the update."
    }
    if NessoReport.isCompatible(firmware: firmware, app: version) { return nil }
    let v = firmware.map(String.init).joined(separator: ".")
    return "The Nesso runs firmware \(v), but this Normii is \(version): install the matching firmware."
  }
}

private struct StatusRow: View {
  let title: String
  let ok: Bool
  let detail: String

  var body: some View {
    HStack {
      Text(title).frame(width: 70, alignment: .leading)
      Circle().fill(ok ? Color.green : Color.secondary.opacity(0.5)).frame(width: 8, height: 8)
      Text(detail).foregroundStyle(.secondary)
    }
  }
}

private struct Warning: View {
  let text: String
  var button = "Open…"
  let action: (() -> Void)?

  var body: some View {
    HStack(alignment: .firstTextBaseline) {
      Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.yellow)
      Text(text).font(.callout).fixedSize(horizontal: false, vertical: true)
      Spacer(minLength: 4)
      if let action {
        Button(button, action: action).controlSize(.small)
      }
    }
  }
}

private struct LabeledSlider: View {
  let title: String
  @Binding var value: Double
  let range: ClosedRange<Double>
  let format: String

  var body: some View {
    HStack {
      Text(title).frame(width: 70, alignment: .leading)
      Slider(value: $value, in: range)
      Text(String(format: format, value)).monospacedDigit().frame(width: 52, alignment: .trailing)
    }
  }
}
