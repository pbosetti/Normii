// swift-tools-version: 6.0
import PackageDescription

let package = Package(
  name: "NorwiiKit",
  platforms: [.macOS(.v14)],
  products: [
    .library(name: "NorwiiKit", targets: ["NorwiiKit"]),
    .executable(name: "normii-probe", targets: ["normii-probe"]),
  ],
  targets: [
    .target(name: "NorwiiKit"),
    .executableTarget(name: "normii-probe", dependencies: ["NorwiiKit"]),
    .testTarget(name: "NorwiiKitTests", dependencies: ["NorwiiKit"]),
  ]
)
