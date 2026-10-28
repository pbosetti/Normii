import SwiftUI

@main
struct NormiiApp: App {
  @State private var model = AppModel()

  var body: some Scene {
    MenuBarExtra {
      StatusPanel(model: model)
    } label: {
      Image(nsImage: model.menuBarImage)
    }
    .menuBarExtraStyle(.window)
  }
}
