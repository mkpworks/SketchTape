import AppKit
import AVFoundation
import ScreenCaptureKit
import CoreImage
import os

@MainActor final class Region: NSObject, NSWindowDelegate {
    let defaults = UserDefaults.standard
    private var panel: NSPanel?
    private var dimensions: NSTextField?
    private var targetDisplay: CGDirectDisplayID?
    var isVisible: Bool { panel?.isVisible == true }
    var isConfiguring: Bool { panel?.isVisible == true && panel?.ignoresMouseEvents == false }
    private func displayKey(_ id: CGDirectDisplayID) -> String {
        if let identity = CGDisplayCreateUUIDFromDisplayID(id)?.takeRetainedValue() {
            return CFUUIDCreateString(nil, identity) as String
        }
        return String(id)
    }
    func show(display: CGDirectDisplayID) throws {
        guard let screen = NSScreen.screens.first(where: { Self.id($0) == display }) else {
            throw CaptureError("The selected display is no longer connected.")
        }
        panel?.orderOut(nil)
        targetDisplay = display
        let rect = normalized(display)
        let bounds = screen.frame
        let frame = NSRect(x: bounds.minX + rect.minX * bounds.width,
                           y: bounds.maxY - rect.maxY * bounds.height,
                           width: rect.width * bounds.width, height: rect.height * bounds.height)
        let p = NSPanel(contentRect: frame, styleMask: [.titled, .closable, .resizable],
                        backing: .buffered, defer: false)
        p.title = "Sketch Tape capture region"
        p.isReleasedWhenClosed = false
        p.minSize = NSSize(width: 270, height: 120)
        p.delegate = self
        p.level = .floating
        p.isOpaque = false
        p.backgroundColor = .clear
        p.isMovableByWindowBackground = true
        p.hidesOnDeactivate = false
        p.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        let content = NSView()
        content.wantsLayer = true
        content.layer?.borderColor = NSColor.systemOrange.cgColor
        content.layer?.borderWidth = 3
        content.layer?.backgroundColor = NSColor.systemOrange.withAlphaComponent(0.09).cgColor
        let button = NSButton(title: "Save & Hide", target: self, action: #selector(saveAndHide))
        button.frame = NSRect(x: 10, y: 8, width: 115, height: 30)
        content.addSubview(button)
        let lock = NSButton(title: "Lock Outline", target: self, action: #selector(lockOutline))
        lock.frame = NSRect(x: 130, y: 8, width: 120, height: 30)
        content.addSubview(lock)
        let size = NSTextField(labelWithString: "")
        size.font = .monospacedDigitSystemFont(ofSize: 12, weight: .medium)
        size.textColor = .white
        size.frame = NSRect(x: 12, y: 42, width: 230, height: 18)
        content.addSubview(size)
        dimensions = size
        p.contentView = content
        panel = p
        constrain()
        p.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
    }
    func windowDidResize(_ notification: Notification) { updateDimensions() }
    func windowDidMove(_ notification: Notification) { updateDimensions() }
    private func updateDimensions() {
        guard let p = panel, let bounds = p.contentView?.bounds else { return }
        let scale = p.screen?.backingScaleFactor ?? 1
        dimensions?.stringValue = "\(Int(bounds.width * scale)) × \(Int(bounds.height * scale)) pixels"
    }
    private func constrain() {
        guard let p = panel, let id = targetDisplay,
              let screen = NSScreen.screens.first(where: { Self.id($0) == id }) else { return }
        let b = screen.visibleFrame
        let width = min(p.frame.width, b.width), height = min(p.frame.height, b.height)
        let x = min(max(p.frame.minX, b.minX), b.maxX - width)
        let y = min(max(p.frame.minY, b.minY), b.maxY - height)
        p.setFrame(NSRect(x: x, y: y, width: width, height: height), display: true)
        updateDimensions()
    }
    @objc private func saveAndHide() { save(visible: false) }
    @objc private func lockOutline() { save(visible: true) }
    private func save(visible: Bool) {
        guard let p = panel, let view = p.contentView,
              let id = targetDisplay, let screen = NSScreen.screens.first(where: { Self.id($0) == id })
        else { return }
        constrain()
        let rect = p.convertToScreen(view.convert(view.bounds, to: nil))
        let b = screen.frame, r = b.intersection(rect)
        guard !r.isEmpty else { return }
        let key = displayKey(id)
        defaults.set(key, forKey: "regionDisplay")
        defaults.set([(r.minX-b.minX)/b.width, (b.maxY-r.maxY)/b.height,
                      r.width/b.width, r.height/b.height], forKey: "region.\(key)")
        if visible {
            for child in view.subviews { child.isHidden = true }
            view.layer?.backgroundColor = NSColor.clear.cgColor
            p.ignoresMouseEvents = true
            p.resignKey()
        } else { p.orderOut(nil) }
    }
    func normalized(_ id: CGDirectDisplayID) -> CGRect {
        guard let a = defaults.array(forKey: "region.\(displayKey(id))") as? [Double], a.count == 4 else {
            return CGRect(x: 0.2, y: 0.2, width: 0.6, height: 0.6)
        }
        return CGRect(x: a[0], y: a[1], width: a[2], height: a[3])
    }
    var display: CGDirectDisplayID? {
        guard let key = defaults.string(forKey: "regionDisplay") else { return nil }
        return NSScreen.screens.compactMap(Self.id).first { displayKey($0) == key }
    }
    var displayMissing: Bool { defaults.string(forKey: "regionDisplay") != nil && display == nil }
    static func id(_ screen: NSScreen) -> CGDirectDisplayID? {
        (screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber)?.uint32Value
    }
}

struct ScreenSource {
    let filter: SCContentFilter
    let configuration: SCStreamConfiguration
    let name: String
    let app: String?
}
@MainActor func chooseScreen(_ request: Request, region: Region, snapshot: Bool) async throws -> ScreenSource {
    guard CGPreflightScreenCaptureAccess() || CGRequestScreenCaptureAccess() else {
        throw CaptureError("Allow Sketch Tape Capture in System Settings → Privacy & Security → Screen Recording, then retry.")
    }
    let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
    let mode = request.data["desktop"] as? String ?? "region"
    let filter: SCContentFilter
    var sourceRect: CGRect?
    var name: String
    var app: String?
    if mode == "window" {
        guard let id = request.data["window"] as? UInt32, let pid = request.data["windowPID"] as? Int32,
              let window = content.windows.first(where: { $0.windowID == id && $0.owningApplication?.processID == pid }),
              window.isOnScreen else { throw CaptureError("Choose a visible capture window.") }
        filter = SCContentFilter(desktopIndependentWindow: window)
        name = window.title ?? "Window"
        app = window.owningApplication?.applicationName
    } else {
        if mode == "region" && region.isConfiguring {
            throw CaptureError("Save or lock the capture region first.")
        }
        if mode == "region" && region.displayMissing && request.data["display"] == nil {
            throw CaptureError("Capture region display disconnected. Choose a display and set a new region.")
        }
        let id = mode == "region" ? ((request.data["display"] as? UInt32) ?? region.display ?? CGMainDisplayID())
                                  : (request.data["display"] as? UInt32) ?? CGMainDisplayID()
        guard let screen = content.displays.first(where: { $0.displayID == id }) else {
            throw CaptureError("Capture display disconnected. Select a display and configure the region again.")
        }
        filter = SCContentFilter(display: screen, excludingApplications: content.applications.filter {
            $0.processID == ProcessInfo.processInfo.processIdentifier
        }, exceptingWindows: [])
        name = NSScreen.screens.first(where: { Region.id($0) == id })?.localizedName ?? "Display"
        if mode == "region" {
            let rect = region.normalized(id)
            let frame = filter.contentRect
            sourceRect = CGRect(x: rect.minX * frame.width, y: rect.minY * frame.height,
                                width: rect.width * frame.width, height: rect.height * frame.height)
            name += " region"
        }
    }
    let config = SCStreamConfiguration()
    let rect = sourceRect ?? filter.contentRect
    if let sourceRect { config.sourceRect = sourceRect }
    guard rect.width > 0 && rect.height > 0 else { throw CaptureError("The selected capture source has no visible area.") }
    let scale = CGFloat(filter.pointPixelScale)
    let factor = snapshot ? scale : min(scale, 1920 / rect.width, 1080 / rect.height)
    config.width = max(2, Int(rect.width * factor) & ~1)
    config.height = max(2, Int(rect.height * factor) & ~1)
    config.minimumFrameInterval = CMTime(value: 1, timescale: 30)
    config.queueDepth = 3
    config.pixelFormat = kCVPixelFormatType_32BGRA
    config.capturesAudio = false
    config.showsCursor = false
    return ScreenSource(filter: filter, configuration: config, name: name, app: app)
}

func screenHostTime(_ sample: CMSampleBuffer) -> Double {
    let attachments = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false)
        as? [[SCStreamFrameInfo: Any]]
    if let tick = attachments?.first?[.displayTime] as? UInt64, tick > 0 {
        return CMClockMakeHostTimeFromSystemUnits(tick).seconds
    }
    return sample.presentationTimeStamp.seconds
}

func cameras() -> [AVCaptureDevice] {
    if #available(macOS 14.0, *) {
        return AVCaptureDevice.DiscoverySession(deviceTypes: [.builtInWideAngleCamera, .external, .continuityCamera],
                                                mediaType: .video, position: .unspecified).devices
    }
    return []
}

final class SampleSink: NSObject, SCStreamOutput, SCStreamDelegate, AVCaptureVideoDataOutputSampleBufferDelegate, @unchecked Sendable {
    let queue = DispatchQueue(label: "SketchTape.capture.samples")
    private let context = CIContext()
    private let temp: URL?
    private let preview: URL?
    private var writer: AVAssetWriter?
    private var input: AVAssetWriterInput?
    private var first: CMTime?
    private var last: CMTime?
    private var firstHost: Double?
    private var idleEnd: (CMTime, Double)?
    private let didEncode = OSAllocatedUnfairLock(initialState: false)
    var hasFrames: Bool { didEncode.withLock { $0 } }
    private var lastHost: Double?
    private var previewTime = 0.0
    private var dropped = 0
    private var stopped = false
    private var clock: CMClock?
    private let camera: Bool
    private let report: (String) -> Void

    init(temp: URL?, preview: URL?, camera: Bool, report: @escaping (String) -> Void) {
        self.temp = temp
        self.preview = preview
        self.camera = camera
        self.report = report
    }
    func setClock(_ clock: CMClock?) { queue.async { self.clock = clock } }
    func stream(_ stream: SCStream, didStopWithError error: Error) { report(error.localizedDescription) }
    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .screen,
              let a = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, createIfNecessary: false)
                as? [[SCStreamFrameInfo: Any]], let raw = a.first?[.status] as? Int else { return }
        if raw == SCFrameStatus.complete.rawValue {
            consume(sampleBuffer)
        } else if raw == SCFrameStatus.idle.rawValue, let last, !stopped {
            // An idle frame is an explicit report that the last desktop image remains current.
            let pts = sampleBuffer.presentationTimeStamp
            let host = screenHostTime(sampleBuffer)
            if pts.isNumeric && pts > last && host.isFinite && host > (lastHost ?? 0) {
                idleEnd = (pts, host)
            }
        }
    }
    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer, from connection: AVCaptureConnection) {
        consume(sampleBuffer)
    }
    func captureOutput(_ output: AVCaptureOutput, didDrop sampleBuffer: CMSampleBuffer, from connection: AVCaptureConnection) {
        dropped += 1
    }
    private func consume(_ sample: CMSampleBuffer) {
        guard !stopped, let pixels = sample.imageBuffer else { return }
        let pts = sample.presentationTimeStamp
        guard pts.isNumeric else { return }
        let host = camera ? clock.map { CMSyncConvertTime(pts, from: $0, to: hostClock).seconds } : screenHostTime(sample)
        if let preview, hostSeconds() - previewTime >= 0.33 {
            previewTime = hostSeconds()
            let image = CIImage(cvPixelBuffer: pixels)
            let scale = min(1, 400 / image.extent.width)
            if let jpeg = context.jpegRepresentation(of: image.transformed(by: CGAffineTransform(scaleX: scale, y: scale)),
                                                       colorSpace: CGColorSpaceCreateDeviceRGB()) {
                try? jpeg.write(to: preview, options: .atomic)
            }
        }
        guard let temp, let host, host.isFinite else { return }
        if let last, pts <= last { dropped += 1; return }
        do {
            if writer == nil {
                let w = try AVAssetWriter(outputURL: temp, fileType: .mov)
                let i = AVAssetWriterInput(mediaType: .video, outputSettings: [
                    AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: CVPixelBufferGetWidth(pixels),
                    AVVideoHeightKey: CVPixelBufferGetHeight(pixels),
                    AVVideoCompressionPropertiesKey: [AVVideoAverageBitRateKey: 6_000_000]
                ])
                i.expectsMediaDataInRealTime = true
                guard w.canAdd(i) else { throw CaptureError("Video encoder unavailable.") }
                w.add(i)
                guard w.startWriting() else { throw w.error ?? CaptureError("Could not start video encoder.") }
                w.startSession(atSourceTime: pts)
                input = i
                writer = w
            }
            guard let writer, let input else { return }
            if writer.status == .failed { throw writer.error ?? CaptureError("Video encoding failed.") }
            guard input.isReadyForMoreMediaData else { dropped += 1; return }
            guard input.append(sample) else { throw writer.error ?? CaptureError("Could not append video frame.") }
            if first == nil {
                first = pts
                firstHost = host
                didEncode.withLock { $0 = true }
            }
            idleEnd = nil
            last = pts
            lastHost = host
        } catch {
            stopped = true
            report(error.localizedDescription)
        }
    }
    func finish() async throws -> (first: Double, last: Double, mediaLast: Double, dropped: Int) {
        try await withCheckedThrowingContinuation { result in
            queue.async {
                self.stopped = true
                guard let w = self.writer, let first = self.first, let last = self.last,
                      let host = self.firstHost, let lastHost = self.lastHost else {
                    result.resume(throwing: CaptureError("No video frames were recorded."))
                    return
                }
                guard w.status == .writing else {
                    result.resume(throwing: w.error ?? CaptureError("Video could not be finalized."))
                    return
                }
                let end = self.idleEnd
                let value = (host, end?.1 ?? lastHost, ((end?.0 ?? last) - first).seconds, self.dropped)
                if let end { w.endSession(atSourceTime: end.0) }
                self.input?.markAsFinished()
                w.finishWriting {
                    if w.status == .completed { result.resume(returning: value) }
                    else { result.resume(throwing: w.error ?? CaptureError("Video could not be finalized.")) }
                }
            }
        }
    }
}
