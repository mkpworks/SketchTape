import AppKit
@preconcurrency import AVFoundation
import ScreenCaptureKit
import CoreImage
import os

@available(macOS 14.0, *)
@MainActor final class Agent: NSObject, NSApplicationDelegate {
    let root: URL
    let region = Region()
    let logger = Logger(subsystem: "local.sketchaudio.sketchtape.capture", category: "capture")
    var polling = false
    var timer: Timer?
    var streams: [(String, String, URL, SampleSink)] = []
    var desktop: SCStream?
    var camera: AVCaptureSession?
    var previewCamera: AVCaptureSession?
    var previewOwner: String?
    var active: (request: Request, session: Session, started: Double)?
    var captureWarning: String?
    var stopScheduled = false
    var exportJobs: [String: AVAssetExportSession] = [:]
    var ticks = 0
    var lastRequestAt = hostSeconds()
    var processed: [String: Double] = [:]
    let cameraQueue = DispatchQueue(label: "SketchTape.capture.camera")
    var deviceObserver: NSObjectProtocol?
    var displayObserver: NSObjectProtocol?
    var displaySet = Set<CGDirectDisplayID>()

    override init() {
        let support = fm.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        if CommandLine.arguments.count == 3 && CommandLine.arguments[1] == "--test-root" {
            root = URL(fileURLWithPath: CommandLine.arguments[2], isDirectory: true)
        } else {
            root = support.appendingPathComponent("Sketch Tape/Capture-v1", isDirectory: true)
        }
    }
    func applicationDidFinishLaunching(_ notification: Notification) {
        do {
            try fm.createDirectory(at: root, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
            try fm.createDirectory(at: root.appendingPathComponent("Requests"), withIntermediateDirectories: true,
                                   attributes: [.posixPermissions: 0o700])
        } catch {
            logger.error("Capture service storage unavailable")
            NSApp.terminate(nil)
            return
        }
        deviceObserver = NotificationCenter.default.addObserver(forName: AVCaptureDevice.wasDisconnectedNotification,
            object: nil, queue: .main) { [weak self] event in
            let id = (event.object as? AVCaptureDevice)?.uniqueID
            Task { @MainActor in
                guard let self, let id else { return }
                if self.camera?.inputs.compactMap({ ($0 as? AVCaptureDeviceInput)?.device.uniqueID }).contains(id) == true {
                    self.handleStreamError("Camera disconnected.")
                }
                if self.previewCamera?.inputs.compactMap({ ($0 as? AVCaptureDeviceInput)?.device.uniqueID }).contains(id) == true {
                    await self.stopPreview()
                }
            }
        }
        displayObserver = NotificationCenter.default.addObserver(forName: NSApplication.didChangeScreenParametersNotification,
            object: nil, queue: .main) { [weak self] _ in
            Task { @MainActor in
                guard let self, self.desktop != nil,
                      self.displaySet != Set(NSScreen.screens.compactMap(Region.id)) else { return }
                self.handleStreamError("Display configuration changed; desktop capture ended.")
            }
        }
        heartbeat()
        timer = Timer.scheduledTimer(withTimeInterval: 0.2, repeats: true) { [weak self] _ in
            Task { @MainActor in await self?.poll() }
        }
    }
    func heartbeat() {
        let data: [String: Any] = ["version": 1, "hostTime": hostSeconds(), "boot": boot,
                                    "recordingOwner": active?.request.owner ?? "",
                                    "started": active?.started ?? 0, "previewOwner": previewOwner ?? "",
                                    "exportProgress": exportJobs.mapValues { Double($0.progress) }]
        try? writeJSON(data, root.appendingPathComponent("status.json"))
    }
    func response(_ r: Request, _ message: String, _ extra: [String: Any] = [:]) {
        var data = extra
        data["id"] = r.id
        data["event"] = UUID().uuidString
        data["message"] = message
        data["version"] = 1
        try? writeJSON(data, root.appendingPathComponent(r.owner + ".json"))
    }
    func poll() async {
        ticks += 1
        if ticks % 4 == 0 { heartbeat() }
        guard !polling else { return }
        polling = true
        defer { polling = false }
        if let owner = previewOwner {
            let file = root.appendingPathComponent(owner + ".preview")
            let age = (try? file.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate)
                .map { Date().timeIntervalSince($0) } ?? 60
            if age > 6 { await stopPreview() }
        }
        if let active, (try? active.session.manifest()["final"] as? Bool) == true {
            await stopVideo(active.request)
        }
        if let active, ticks % 20 == 0,
           let size = try? active.session.assets.resourceValues(forKeys: [.volumeAvailableCapacityKey]),
           let free = size.volumeAvailableCapacity, free < 805_306_368 {
            captureWarning = "Disk reserve reached."
            await stopVideo(active.request)
        }
        if let active, hostSeconds() - active.started > 8,
           streams.contains(where: { !$0.3.hasFrames }) {
            captureWarning = "A capture source did not produce any frames."
            await stopVideo(active.request)
        }
        if let active, ticks % 20 == 0 {
            let checkpoint = active.session.url.appendingPathComponent("recording.json")
            let age = (try? checkpoint.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate)
                .map { Date().timeIntervalSince($0) } ?? 60
            if age > 15 {
                captureWarning = "The audio recording is no longer updating."
                await stopVideo(active.request)
            }
        }
        processed = processed.filter { hostSeconds() - $0.value < 60 }
        let queue = root.appendingPathComponent("Requests")
        let files = (try? fm.contentsOfDirectory(at: queue, includingPropertiesForKeys: [.creationDateKey],
                                                   options: [.skipsHiddenFiles])) ?? []
        for file in files.filter({ $0.pathExtension == "json" }).sorted(by: {
            let a = (try? $0.resourceValues(forKeys: [.creationDateKey]).creationDate) ?? .distantPast
            let b = (try? $1.resourceValues(forKeys: [.creationDateKey]).creationDate) ?? .distantPast
            return a == b ? $0.lastPathComponent < $1.lastPathComponent : a < b
        }).prefix(16) {
            guard let data = try? readJSON(file), let request = try? Request(data, file: file) else {
                try? fm.removeItem(at: file)
                continue
            }
            // Claim before executing. A crash never replays an old capture command.
            do { try fm.removeItem(at: file) } catch { continue }
            guard processed[request.id] == nil else { continue }
            processed[request.id] = hostSeconds()
            lastRequestAt = hostSeconds()
            do { try await execute(request) }
            catch {
                logger.error("Capture request \(request.command, privacy: .public) failed")
                response(request, error.localizedDescription, request.command == "export" ? ["exporting": false] : [:])
            }
        }
        if active == nil && previewOwner == nil && exportJobs.isEmpty && !region.isVisible &&
            hostSeconds() - lastRequestAt > 120 && !CommandLine.arguments.contains("--test-root") {
            NSApp.terminate(nil)
        }
    }
    func execute(_ r: Request) async throws {
        switch r.command {
        case "sources", "windows":
            var windows: [[String: Any]]?
            if r.command == "windows" {
                guard CGPreflightScreenCaptureAccess() || CGRequestScreenCaptureAccess() else {
                    throw CaptureError("Allow screen recording for Sketch Tape Capture in System Settings, then retry.")
                }
                let content = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true)
                windows = content.windows.compactMap { w in
                    guard let app = w.owningApplication, let title = w.title, !title.isEmpty, w.frame.width >= 100, w.frame.height >= 80,
                          app.processID != ProcessInfo.processInfo.processIdentifier else { return nil }
                    return ["id": w.windowID, "pid": app.processID, "name": app.applicationName + " — " + title]
                }
            }
            var sources: [String: Any] = ["cameras": cameras().map { ["id": $0.uniqueID, "name": $0.localizedName] },
                                         "displays": NSScreen.screens.compactMap { screen -> [String: Any]? in
                guard let id = Region.id(screen) else { return nil }
                return ["id": id, "name": screen.localizedName]
            }, "screenPermission": CGPreflightScreenCaptureAccess(),
                "cameraPermission": AVCaptureDevice.authorizationStatus(for: .video).rawValue]
            if let windows { sources["windows"] = windows }
            response(r, "Capture ready", sources)
        case "region":
            let display = (r.data["display"] as? UInt32) ?? region.display ?? CGMainDisplayID()
            try region.show(display: display)
            response(r, "Resize or move the outline on this display, then save or lock it.")
        case "snapshot": try await snapshot(r)
        case "start": try await startVideo(r)
        case "stop":
            guard active?.request.owner == r.owner else { throw CaptureError("This plugin instance is not recording video.") }
            await stopVideo(r)
        case "preview":
            guard active == nil else { throw CaptureError("Stop video before changing camera preview.") }
            await stopPreview()
            let url = root.appendingPathComponent(r.owner + ".jpg")
            let sink = SampleSink(temp: nil, preview: url, camera: true) { [weak self] error in
                Task { @MainActor in self?.response(r, error) }
            }
            previewCamera = try await startCamera(r, sink: sink)
            previewOwner = r.owner
            heartbeat()
            response(r, "Camera preview")
        case "closePreview":
            if previewOwner == r.owner { await stopPreview() }
            response(r, "Camera preview off")
        case "export":
            guard exportJobs[r.owner] == nil else { throw CaptureError("An export is already running.") }
            let session = try r.session()
            let job = try await makeExport(r, session: session)
            exportJobs[r.owner] = job.session
            response(r, "Exporting video…", ["exporting": true])
            Task { await self.finishExport(r, job: job, session: session) }
        case "cancelExport":
            if let export = exportJobs[r.owner] {
                export.cancelExport()
                response(r, "Canceling export…", ["exporting": true])
            } else { response(r, "No export is running", ["exporting": false]) }
        default: throw CaptureError("Unknown capture command.")
        }
    }
    func snapshot(_ r: Request) async throws {
        let session = try r.session()
        try session.prepareAssets()
        let target = try await chooseScreen(r, region: region, snapshot: true)
        let sample = try await SCScreenshotManager.captureSampleBuffer(contentFilter: target.filter,
                                                                       configuration: target.configuration)
        guard let buffer = sample.imageBuffer else { throw CaptureError("The selected source returned no image.") }
        let captured = screenHostTime(sample)
        guard captured.isFinite else { throw CaptureError("The screenshot had no capture timestamp.") }
        let ci = CIImage(cvPixelBuffer: buffer)
        guard let image = CIContext().createCGImage(ci, from: ci.extent),
              let png = NSBitmapImageRep(cgImage: image).representation(using: .png, properties: [:])
        else { throw CaptureError("Screenshot could not be encoded.") }
        let name = r.id + ".png"
        try png.write(to: session.assets.appendingPathComponent(name), options: .atomic)
        // The disk writer may still be publishing the audio block which overlaps the image.
        if r.data["live"] as? Bool == true { try? await Task.sleep(for: .milliseconds(320)) }
        let requestTime = r.data["hostTime"] as? Double ?? captured
        let frame = session.position(at: captured)
        var meta: [String: Any] = ["kind": "snapshot", "file": name, "source": target.name, "mime": "image/png",
                                   "requestedHost": requestTime, "capturedHost": captured, "boot": boot,
                                   "delay": captured - requestTime, "requestFrame": r.data["frame"] ?? 0,
                                   "width": image.width, "height": image.height, "bytes": png.count,
                                   "project": r.data["project"] ?? "", "track": r.data["track"] ?? "",
                                   "tempo": r.data["tempo"] ?? NSNull(), "meter": r.data["meter"] ?? NSNull(),
                                   "timingSource": r.data["timingSource"] ?? "unavailable",
                                   "windowContextProvenance": target.app == nil ? "source only" : "ScreenCaptureKit"]
        if let frame { meta["frame"] = frame }
        if let app = target.app { meta["application"] = app }
        if let marker = r.data["nearbyMarker"] { meta["suggestedMarker"] = marker }
        if let markerFrame = r.data["nearbyMarkerFrame"] { meta["suggestedMarkerFrame"] = markerFrame }
        try session.saveAsset(meta, id: r.id)
        response(r, frame == nil ? "Snapshot saved at the review/request cursor" : "Snapshot saved",
                 ["asset": name])
    }
    func cameraAllowed() async -> Bool {
        switch AVCaptureDevice.authorizationStatus(for: .video) {
        case .authorized: return true
        case .notDetermined: return await AVCaptureDevice.requestAccess(for: .video)
        default: return false
        }
    }
    func startCamera(_ r: Request, sink: SampleSink) async throws -> AVCaptureSession {
        guard await cameraAllowed() else {
            throw CaptureError("Allow Sketch Tape Capture in System Settings → Privacy & Security → Camera.")
        }
        let devices = cameras()
        let id = r.data["camera"] as? String ?? ""
        guard let device = id.isEmpty ? devices.first : devices.first(where: { $0.uniqueID == id })
        else { throw CaptureError("The selected camera is not connected.") }
        return try await withCheckedThrowingContinuation { continuation in
            cameraQueue.async {
                do {
                    let session = AVCaptureSession()
                    session.beginConfiguration()
                    if session.canSetSessionPreset(.hd1920x1080) { session.sessionPreset = .hd1920x1080 }
                    else if session.canSetSessionPreset(.hd1280x720) { session.sessionPreset = .hd1280x720 }
                    let input = try AVCaptureDeviceInput(device: device)
                    let output = AVCaptureVideoDataOutput()
                    output.alwaysDiscardsLateVideoFrames = true
                    output.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA]
                    guard session.canAddInput(input), session.canAddOutput(output) else {
                        throw CaptureError("Camera format is unavailable.")
                    }
                    session.addInput(input)
                    session.addOutput(output)
                    output.setSampleBufferDelegate(sink, queue: sink.queue)
                    session.commitConfiguration()
                    if device.activeFormat.videoSupportedFrameRateRanges.contains(where: {
                        $0.minFrameRate <= 30 && $0.maxFrameRate >= 30
                    }), (try? device.lockForConfiguration()) != nil {
                        device.activeVideoMinFrameDuration = CMTime(value: 1, timescale: 30)
                        device.activeVideoMaxFrameDuration = CMTime(value: 1, timescale: 30)
                        device.unlockForConfiguration()
                    }
                    session.startRunning()
                    guard session.isRunning else { throw CaptureError("Camera could not start.") }
                    sink.setClock(session.synchronizationClock)
                    // Retain the delegate; AVCaptureVideoDataOutput does not own it.
                    objc_setAssociatedObject(session, &Self.sinkKey, sink, .OBJC_ASSOCIATION_RETAIN_NONATOMIC)
                    continuation.resume(returning: session)
                } catch { continuation.resume(throwing: error) }
            }
        }
    }
    nonisolated(unsafe) private static var sinkKey = 0
    func stopCamera(_ session: AVCaptureSession?) async {
        guard let session else { return }
        await withCheckedContinuation { (done: CheckedContinuation<Void, Never>) in
            cameraQueue.async { session.stopRunning(); done.resume() }
        }
    }
    func stopPreview() async {
        let p = previewCamera
        previewCamera = nil
        let owner = previewOwner
        previewOwner = nil
        await stopCamera(p)
        if let owner { try? fm.removeItem(at: root.appendingPathComponent(owner + ".jpg")) }
        heartbeat()
    }
    func startVideo(_ r: Request) async throws {
        guard active == nil else { throw CaptureError("A Sketch Tape instance is already recording video.") }
        let session = try r.session()
        guard r.data["live"] as? Bool == true, sameBoot(try session.manifest()["clockBoot"] as? String, boot),
              !session.clock().isEmpty else { throw CaptureError("Start audio recording and wait for the meter first.") }
        try session.prepareAssets()
        await stopPreview()
        captureWarning = nil
        var started: [String] = []
        var errors: [String] = []
        let mode = r.data["mode"] as? String ?? "desktop"
        var screenSource: ScreenSource?
        var cameraReady = false
        if mode == "desktop" || mode == "both" {
            do { screenSource = try await chooseScreen(r, region: region, snapshot: false) }
            catch { errors.append(error.localizedDescription) }
        }
        if mode == "camera" || mode == "both" {
            cameraReady = await cameraAllowed()
            if !cameraReady { errors.append("Camera permission is unavailable.") }
        }
        // Resolve OS permission prompts before turning on any source.
        guard hostSeconds() - (r.data["hostTime"] as? Double ?? 0) < 30 else {
            throw CaptureError("Permission check finished. Click Start Video again when ready.")
        }
        for kind in ["screen", "camera"] where kind == "screen" ? screenSource != nil : cameraReady {
            let id = UUID().uuidString
            let temp = session.assets.appendingPathComponent(id + ".partial.mov")
            let sink = SampleSink(temp: temp, preview: kind == "camera" ? root.appendingPathComponent(r.owner + ".jpg") : nil,
                                  camera: kind == "camera") { [weak self] message in
                Task { @MainActor in self?.handleStreamError(message) }
            }
            do {
                let name: String
                if kind == "screen" {
                    guard let source = screenSource else { continue }
                    let stream = SCStream(filter: source.filter, configuration: source.configuration, delegate: sink)
                    try stream.addStreamOutput(sink, type: .screen, sampleHandlerQueue: sink.queue)
                    try await stream.startCapture()
                    desktop = stream
                    displaySet = Set(NSScreen.screens.compactMap(Region.id))
                    name = source.name
                } else {
                    camera = try await startCamera(r, sink: sink)
                    name = (camera?.inputs.first as? AVCaptureDeviceInput)?.device.localizedName ?? "Camera"
                }
                streams.append((kind, name, temp, sink))
                started.append(kind == "screen" ? "desktop" : "camera")
            } catch { errors.append(error.localizedDescription) }
        }
        guard !streams.isEmpty else { throw CaptureError(errors.first ?? "Choose a video source.") }
        active = (r, session, hostSeconds())
        heartbeat()
        let warning = errors.isEmpty ? "" : " · " + errors.joined(separator: " ")
        response(r, "Recording " + started.joined(separator: " + ") + warning)
    }
    func handleStreamError(_ error: String) {
        guard let active else { return }
        captureWarning = error
        guard !stopScheduled else { return }
        stopScheduled = true
        Task {
            while polling { try? await Task.sleep(for: .milliseconds(50)) }
            guard self.active?.request.id == active.request.id else { self.stopScheduled = false; return }
            polling = true
            await stopVideo(active.request)
            polling = false
            stopScheduled = false
        }
    }
    func stopVideo(_ request: Request) async {
        guard let capture = active else { return }
        active = nil
        heartbeat()
        if let desktop { try? await desktop.stopCapture() }
        desktop = nil
        await stopCamera(camera)
        camera = nil
        var count = 0
        var errors: [String] = []
        for (kind, name, temp, sink) in streams {
            do {
                let data = try await sink.finish()
                let id = temp.lastPathComponent.components(separatedBy: ".").first ?? UUID().uuidString
                let file = id + ".mov"
                let final = capture.session.assets.appendingPathComponent(file)
                try fm.moveItem(at: temp, to: final)
                var meta: [String: Any] = ["kind": kind, "file": file, "source": name, "boot": boot,
                                           "mime": "video/quicktime", "codec": "h264",
                                           "firstHost": data.first, "lastHost": data.last, "mediaLast": data.mediaLast,
                                           "dropped": data.dropped,
                                           "bytes": (try? final.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0]
                let asset = AVURLAsset(url: final)
                if let duration = try? await asset.load(.duration), duration.seconds.isFinite {
                    meta["duration"] = duration.seconds
                }
                if let track = (try? await asset.loadTracks(withMediaType: .video))?.first {
                    if let size = try? await track.load(.naturalSize) {
                        meta["width"] = Int(size.width)
                        meta["height"] = Int(size.height)
                    }
                    if let fps = try? await track.load(.nominalFrameRate), fps.isFinite { meta["fps"] = fps }
                }
                if let first = capture.session.position(at: data.first) { meta["frame"] = first }
                if let last = capture.session.position(at: data.last) { meta["lastFrame"] = last }
                try capture.session.saveAsset(meta, id: id)
                count += 1
            } catch { errors.append(error.localizedDescription) }
        }
        streams.removeAll()
        try? fm.removeItem(at: root.appendingPathComponent(capture.request.owner + ".jpg"))
        if let captureWarning { errors.insert(captureWarning, at: 0) }
        let detail = errors.isEmpty ? "" : " · " + errors.joined(separator: " ")
        response(request, (count > 0 ? "Saved \(count) video track(s)" : "No video tracks saved") + detail)
    }
    func finishExport(_ request: Request, job: VideoExport, session: Session) async {
        await job.session.export()
        defer {
            withExtendedLifetime(session) {}
            exportJobs.removeValue(forKey: request.owner)
        }
        if job.session.status == .completed {
            do {
                try fm.moveItem(at: job.temporary, to: job.destination)
                response(request, "Saved " + job.destination.lastPathComponent, ["output": job.destination.path, "exporting": false])
            } catch { response(request, "Export encoded but could not be moved: " + error.localizedDescription, ["exporting": false]) }
        } else {
            try? fm.removeItem(at: job.temporary)
            response(request, job.session.status == .cancelled ? "Export canceled" :
                        "Export failed: " + (job.session.error?.localizedDescription ?? "unknown error"), ["exporting": false])
        }
    }
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    let agent = Agent()
    app.delegate = agent
    app.run()
}
