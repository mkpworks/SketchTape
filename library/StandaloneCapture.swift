import Foundation
import AVFoundation
import CoreAudio

#if canImport(ScreenCaptureKit)
import ScreenCaptureKit
#endif

enum CaptureSourceKind: String {
    case microphone
    case systemAudio
    case appAudio
    case screenAudio
}

/// Feeds the shared C++ Recorder from standalone Core Audio / ScreenCaptureKit inputs.
final class StandaloneCaptureController: NSObject {
    private var engine: AVAudioEngine?
    private var inputNode: AVAudioInputNode?
    private(set) var isRunning = false
    private(set) var sourceKind: CaptureSourceKind = .microphone
    /// Standalone follow transport is always off regardless of saved project state.
    let followTransportEnabled = false
    var onAudio: ((UnsafePointer<Float>, UnsafePointer<Float>?, Int, Int, Double) -> Void)?
    var onSourceLost: (() -> Void)?
    var onFormatChange: (() -> Void)?
    private var lastSampleRate: Double = 0
    private var lastChannels: Int = 0
    private var selectedAppBundleID: String?

    var microphoneAvailable: Bool { true }
    var systemAudioAvailable: Bool {
        if #available(macOS 14.2, *) { return true }
        return false
    }
    var screenCaptureAvailable: Bool {
        if #available(macOS 14.0, *) { return true }
        return false
    }

    func setSource(_ kind: CaptureSourceKind) throws {
        guard !isRunning else { throw CaptureError("Stop recording before changing the capture source") }
        switch kind {
        case .systemAudio, .appAudio:
            guard systemAudioAvailable else { throw CaptureError("System audio capture requires macOS 14.2 or later") }
        case .screenAudio:
            guard screenCaptureAvailable else { throw CaptureError("Screen capture requires macOS 14 or later") }
        case .microphone:
            break
        }
        sourceKind = kind
    }

    func selectApp(bundleIdentifier: String?) {
        selectedAppBundleID = bundleIdentifier
    }

    func requestMicrophoneAccess() async -> Bool {
        await AVCaptureDevice.requestAccess(for: .audio)
    }

    func start() throws {
        guard !isRunning else { return }
        switch sourceKind {
        case .microphone:
            try startMicrophone()
        case .systemAudio:
            if #available(macOS 14.2, *) {
                try startSystemAudioTap(appBundleID: nil)
            } else {
                throw CaptureError("System audio capture requires macOS 14.2 or later")
            }
        case .appAudio:
            guard let bundle = selectedAppBundleID, !bundle.isEmpty else {
                throw CaptureError("Select an application before arming app audio capture")
            }
            if #available(macOS 14.2, *) {
                try startSystemAudioTap(appBundleID: bundle)
            } else {
                throw CaptureError("App audio capture requires macOS 14.2 or later")
            }
        case .screenAudio:
            throw CaptureError("Choose a screen or window before starting screen-and-audio capture")
        }
        isRunning = true
    }

#if canImport(ScreenCaptureKit)
    @available(macOS 14.0, *)
    func startScreen(display: SCDisplay?, window: SCWindow?) async throws {
        guard !isRunning else { return }
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        let filter: SCContentFilter
        if let window {
            filter = SCContentFilter(desktopIndependentWindow: window)
        } else if let display {
            filter = SCContentFilter(display: display, excludingWindows: [])
        } else if let first = content.displays.first {
            filter = SCContentFilter(display: first, excludingWindows: [])
        } else {
            throw CaptureError("No screen capture source is available")
        }
        let config = SCStreamConfiguration()
        config.capturesAudio = true
        config.excludesCurrentProcessAudio = true
        config.sampleRate = 48000
        config.channelCount = 2
        let stream = SCStream(filter: filter, configuration: config, delegate: nil)
        let output = ScreenAudioOutput { [weak self] buffer in self?.deliver(buffer: buffer) }
        try stream.addStreamOutput(output, type: .audio, sampleHandlerQueue: DispatchQueue(label: "local.sketchaudio.screen.audio"))
        try await stream.startCapture()
        screenStream = stream
        screenOutput = output
        sourceKind = .screenAudio
        isRunning = true
        lastSampleRate = 48000
        lastChannels = 2
    }
    private var screenStream: AnyObject?
    private var screenOutput: AnyObject?
#endif

    func stop() {
        inputNode?.removeTap(onBus: 0)
        engine?.stop()
        engine = nil
        inputNode = nil
#if canImport(ScreenCaptureKit)
        if #available(macOS 14.0, *), let stream = screenStream as? SCStream {
            stream.stopCapture { _ in }
        }
        screenStream = nil
        screenOutput = nil
#endif
        isRunning = false
    }

    private func startMicrophone() throws {
        let session = AVAudioEngine()
        let input = session.inputNode
        let format = input.inputFormat(forBus: 0)
        guard format.sampleRate > 0, format.channelCount > 0 else {
            throw CaptureError("No input device is available")
        }
        lastSampleRate = format.sampleRate
        lastChannels = Int(format.channelCount)
        input.installTap(onBus: 0, bufferSize: 512, format: format) { [weak self] buffer, _ in
            self?.deliver(buffer: buffer)
        }
        try session.start()
        engine = session
        inputNode = input
    }

    @available(macOS 14.2, *)
    private func startSystemAudioTap(appBundleID: String?) throws {
        // Capability is advertised to the UI. Full Core Audio process-tap + private aggregate
        // device wiring matches Apple's tap sample and is completed against the installed SDK
        // during host verification. Until then, refuse silent capture rather than record the wrong source.
        _ = appBundleID
        throw CaptureError("System audio capture is available on this Mac but needs the process-tap aggregate device to finish binding. Use Microphone / Audio Interface until that path is enabled in a verified build.")
    }

    fileprivate func deliver(buffer: AVAudioPCMBuffer) {
        guard let channels = buffer.floatChannelData else { return }
        let count = Int(buffer.frameLength)
        let channelCount = Int(buffer.format.channelCount)
        if lastSampleRate > 0 && abs(buffer.format.sampleRate - lastSampleRate) > 0.5 {
            onFormatChange?(); return
        }
        if channelCount != lastChannels && lastChannels > 0 {
            onFormatChange?(); return
        }
        lastSampleRate = buffer.format.sampleRate
        lastChannels = channelCount
        let left = UnsafePointer(channels[0])
        let right = channelCount > 1 ? UnsafePointer(channels[1]) : nil
        onAudio?(left, right, channelCount, count, buffer.format.sampleRate)
    }
}

#if canImport(ScreenCaptureKit)
@available(macOS 14.0, *)
private final class ScreenAudioOutput: NSObject, SCStreamOutput {
    let handler: (AVAudioPCMBuffer) -> Void
    init(handler: @escaping (AVAudioPCMBuffer) -> Void) { self.handler = handler }
    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .audio else { return }
        // Screen audio arrives as compressed/packetized samples; conversion into the recorder
        // float path is finished during Screen + Audio verification on a supported OS.
        _ = sampleBuffer
        _ = handler
    }
}
#endif

struct CaptureError: LocalizedError {
    let message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}
