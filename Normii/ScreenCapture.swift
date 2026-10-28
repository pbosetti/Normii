import CoreMedia
import Foundation
import os
@preconcurrency import ScreenCaptureKit

/// Streams one display (minus Normii's own windows) for the magnifier.
@MainActor
final class ScreenCapture {
  var onFrame: ((IOSurfaceRef, CGDirectDisplayID) -> Void)?

  private let log = Logger(subsystem: "it.bosetti.Normii", category: "capture")
  private var stream: SCStream?
  private var receiver: FrameReceiver?
  private var displayID: CGDirectDisplayID?
  /// Bumped on every start/stop so late async completions can be discarded.
  private var generation = 0

  func start(displayID: CGDirectDisplayID) {
    if self.displayID == displayID { return }
    stop()
    self.displayID = displayID
    let generation = self.generation
    Task {
      do {
        try await startStream(displayID: displayID, generation: generation)
      } catch {
        log.error("capture failed: \(error.localizedDescription)")
      }
    }
  }

  func stop() {
    generation += 1
    displayID = nil
    receiver = nil
    if let stream {
      self.stream = nil
      Task { try? await stream.stopCapture() }
    }
  }

  private func startStream(displayID: CGDirectDisplayID, generation: Int) async throws {
    let content = try await SCShareableContent.excludingDesktopWindows(
      false, onScreenWindowsOnly: true)
    guard generation == self.generation,
      let display = content.displays.first(where: { $0.displayID == displayID })
    else { return }
    let pid = ProcessInfo.processInfo.processIdentifier
    let ownApps = content.applications.filter { $0.processID == pid }
    let filter = SCContentFilter(display: display, excludingApplications: ownApps, exceptingWindows: [])

    let config = SCStreamConfiguration()
    let scale = Int(filter.pointPixelScale.rounded())
    config.width = display.width * scale
    config.height = display.height * scale
    config.minimumFrameInterval = CMTime(value: 1, timescale: 60)
    config.queueDepth = 4
    config.showsCursor = false
    config.pixelFormat = kCVPixelFormatType_32BGRA

    let receiver = FrameReceiver { [weak self] box in
      Task { @MainActor in
        guard let self, generation == self.generation else { return }
        self.onFrame?(box.surface, displayID)
      }
    }
    let stream = SCStream(filter: filter, configuration: config, delegate: nil)
    try stream.addStreamOutput(receiver, type: .screen, sampleHandlerQueue: receiver.queue)
    self.stream = stream
    self.receiver = receiver
    try await stream.startCapture()
    if generation != self.generation { try? await stream.stopCapture() }
  }
}

private struct SurfaceBox: @unchecked Sendable {
  let surface: IOSurfaceRef
}

private final class FrameReceiver: NSObject, SCStreamOutput, @unchecked Sendable {
  let queue = DispatchQueue(label: "it.bosetti.Normii.capture")
  private let handler: @Sendable (SurfaceBox) -> Void

  init(handler: @escaping @Sendable (SurfaceBox) -> Void) {
    self.handler = handler
  }

  func stream(
    _ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer,
    of type: SCStreamOutputType
  ) {
    guard type == .screen, sampleBuffer.isValid,
      let attachments = CMSampleBufferGetSampleAttachmentsArray(
        sampleBuffer, createIfNecessary: false) as? [[SCStreamFrameInfo: Any]],
      let rawStatus = attachments.first?[.status] as? Int,
      SCFrameStatus(rawValue: rawStatus) == .complete,
      let pixelBuffer = sampleBuffer.imageBuffer,
      let surface = CVPixelBufferGetIOSurface(pixelBuffer)?.takeUnretainedValue()
    else { return }
    handler(SurfaceBox(surface: surface))
  }
}
