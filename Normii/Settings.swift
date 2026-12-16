import AppKit
import Observation

enum LaserColor: String, CaseIterable, Identifiable {
  case red, green, blue, yellow, magenta

  var id: Self { self }

  var nsColor: NSColor {
    switch self {
    case .red: NSColor(red: 1.0, green: 0.12, blue: 0.1, alpha: 1)
    case .green: NSColor(red: 0.2, green: 1.0, blue: 0.25, alpha: 1)
    case .blue: NSColor(red: 0.2, green: 0.55, blue: 1.0, alpha: 1)
    case .yellow: NSColor(red: 1.0, green: 0.9, blue: 0.1, alpha: 1)
    case .magenta: NSColor(red: 1.0, green: 0.2, blue: 0.85, alpha: 1)
    }
  }
}

/// Which presenter drives the pointer.
enum Controller: String {
  case norwii, nesso
}

/// User preferences, persisted in UserDefaults.
@MainActor
@Observable
final class Settings {
  var laserColor: LaserColor { didSet { save(laserColor.rawValue, "laserColor") } }
  /// Diameter of the laser dot core, in points.
  var laserSize: Double { didSet { save(laserSize, "laserSize") } }
  var magnifierZoom: Double { didSet { save(magnifierZoom, "magnifierZoom") } }
  /// Diameter of the magnifier circle, in points.
  var magnifierDiameter: Double { didSet { save(magnifierDiameter, "magnifierDiameter") } }
  var sensitivity: Double { didSet { save(sensitivity, "sensitivity") } }
  var showBatteryPercent: Bool { didSet { save(showBatteryPercent, "showBatteryPercent") } }
  /// Display ID the pointer stays on; 0 means all screens.
  var pointerScreen: Int { didSet { save(pointerScreen, "pointerScreen") } }
  var controller: Controller { didSet { save(controller.rawValue, "controller") } }
  /// ID of the Nesso to listen to; empty means the first one connected.
  var nessoID: String { didSet { save(nessoID, "nessoID") } }
  /// Minutes of inactivity before the connected Nesso deep-sleeps; 0 means never.
  var nessoStandby: Int { didSet { save(nessoStandby, "nessoStandby") } }
  /// The Nesso's screen is turned 180 degrees: it points with the USB end.
  var nessoFlip: Bool { didSet { save(nessoFlip, "nessoFlip") } }
  var buttonMappings: [ButtonMapping] {
    didSet { save((try? JSONEncoder().encode(buttonMappings)) ?? Data(), "buttonMappings") }
  }

  @ObservationIgnored private let defaults = UserDefaults.standard

  init() {
    defaults.register(defaults: [
      "laserColor": LaserColor.red.rawValue,
      "laserSize": 16.0,
      "magnifierZoom": 2.0,
      "magnifierDiameter": 300.0,
      "sensitivity": 1.0,
      "showBatteryPercent": true,
      "nessoStandby": 5,
    ])
    laserColor = LaserColor(rawValue: defaults.string(forKey: "laserColor") ?? "") ?? .red
    laserSize = defaults.double(forKey: "laserSize")
    magnifierZoom = defaults.double(forKey: "magnifierZoom")
    magnifierDiameter = defaults.double(forKey: "magnifierDiameter")
    sensitivity = defaults.double(forKey: "sensitivity")
    showBatteryPercent = defaults.bool(forKey: "showBatteryPercent")
    pointerScreen = defaults.integer(forKey: "pointerScreen")
    controller = Controller(rawValue: defaults.string(forKey: "controller") ?? "") ?? .norwii
    nessoID = defaults.string(forKey: "nessoID") ?? ""
    nessoStandby = defaults.integer(forKey: "nessoStandby")
    nessoFlip = defaults.bool(forKey: "nessoFlip")
    buttonMappings =
      defaults.data(forKey: "buttonMappings").flatMap {
        try? JSONDecoder().decode([ButtonMapping].self, from: $0)
      } ?? []
  }

  private func save(_ value: Any, _ key: String) {
    defaults.set(value, forKey: key)
  }
}
