import AppKit
import IOKit.hid
import Observation

/// The three privacy permissions Normii depends on.
@MainActor
@Observable
final class Permissions {
  /// Input Monitoring: needed to open the clicker's keyboard and mouse interfaces.
  private(set) var inputMonitoring = false
  /// Accessibility (event posting): needed to re-post the clicker's keys.
  private(set) var postEvents = false
  /// Screen Recording: needed by the magnifier.
  private(set) var screenRecording = false

  @ObservationIgnored private var askedScreenRecording = false

  func refresh() {
    let input = IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) == kIOHIDAccessTypeGranted
    if input != inputMonitoring { inputMonitoring = input }
    let post = CGPreflightPostEventAccess()
    if post != postEvents { postEvents = post }
    let screen = CGPreflightScreenCaptureAccess()
    if screen != screenRecording { screenRecording = screen }
  }

  func requestInputMonitoring() {
    IOHIDRequestAccess(kIOHIDRequestTypeListenEvent)
  }

  func requestPostEvents() {
    CGRequestPostEventAccess()
  }

  /// Asks at most once per launch; macOS only shows the prompt the first time anyway.
  func requestScreenRecordingOnce() {
    guard !askedScreenRecording else { return }
    askedScreenRecording = true
    CGRequestScreenCaptureAccess()
  }

  enum Pane: String {
    case inputMonitoring = "Privacy_ListenEvent"
    case accessibility = "Privacy_Accessibility"
    case screenRecording = "Privacy_ScreenCapture"
  }

  static func openSettings(_ pane: Pane) {
    let url = URL(
      string: "x-apple.systempreferences:com.apple.preference.security?\(pane.rawValue)")!
    NSWorkspace.shared.open(url)
  }
}
