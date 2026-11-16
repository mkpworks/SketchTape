import AppKit

/// Compact standalone recorder strip: Follow Transport disabled/off, Free Record, source selector.
final class RecorderPanel: NSView {
    let capture = StandaloneCaptureController()
    private var recorder = sketch_standalone_recorder_create()
    private let follow = NSButton(checkboxWithTitle: "Follow Transport", target: nil, action: nil)
    private let freeRecord = NSButton(title: "Free Record", target: nil, action: nil)
    private let recordButton = NSButton(title: "Record", target: nil, action: nil)
    private let stopButton = NSButton(title: "Stop", target: nil, action: nil)
    private let source = NSPopUpButton(frame: .zero, pullsDown: false)
    private let status = NSTextField(labelWithString: "Standalone recorder")
    private var recording = false
    var libraryRoot: URL = URL(fileURLWithPath: NSHomeDirectory() + "/Music/Sketch Tape", isDirectory: true)
    var onTapeFinalized: ((URL) -> Void)?

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        layer?.backgroundColor = NSColor.windowBackgroundColor.cgColor
        follow.state = .off
        follow.isEnabled = false
        follow.toolTip = "Follow Transport is unavailable in standalone mode"
        freeRecord.bezelStyle = .rounded
        recordButton.bezelStyle = .rounded
        stopButton.bezelStyle = .rounded
        recordButton.target = self
        recordButton.action = #selector(toggleRecord)
        stopButton.target = self
        stopButton.action = #selector(stopRecord)
        source.addItems(withTitles: [
            "Microphone / Audio Interface",
            "System Audio",
            "App Audio",
            "Screen + Audio"
        ])
        source.target = self
        source.action = #selector(sourceChanged)
        status.font = .systemFont(ofSize: 11)
        for view in [follow, freeRecord, recordButton, stopButton, source, status] as [NSView] {
            view.translatesAutoresizingMaskIntoConstraints = false
            addSubview(view)
        }
        NSLayoutConstraint.activate([
            follow.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 12),
            follow.centerYAnchor.constraint(equalTo: centerYAnchor),
            freeRecord.leadingAnchor.constraint(equalTo: follow.trailingAnchor, constant: 12),
            freeRecord.centerYAnchor.constraint(equalTo: centerYAnchor),
            recordButton.leadingAnchor.constraint(equalTo: freeRecord.trailingAnchor, constant: 12),
            recordButton.centerYAnchor.constraint(equalTo: centerYAnchor),
            stopButton.leadingAnchor.constraint(equalTo: recordButton.trailingAnchor, constant: 8),
            stopButton.centerYAnchor.constraint(equalTo: centerYAnchor),
            source.leadingAnchor.constraint(equalTo: stopButton.trailingAnchor, constant: 16),
            source.centerYAnchor.constraint(equalTo: centerYAnchor),
            source.widthAnchor.constraint(equalToConstant: 220),
            status.leadingAnchor.constraint(equalTo: source.trailingAnchor, constant: 12),
            status.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor, constant: -12),
            status.centerYAnchor.constraint(equalTo: centerYAnchor)
        ])
        refreshSourceAvailability()
        capture.onAudio = { [weak self] left, right, channels, frames, rate in
            guard let self else { return }
            sketch_standalone_recorder_process(self.recorder, left, right, Int32(channels), Int32(frames), rate)
        }
        capture.onSourceLost = { [weak self] in self?.finalizeOnLoss() }
        capture.onFormatChange = { [weak self] in self?.restartTakeForFormatChange() }
    }

    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    deinit { if let recorder { sketch_standalone_recorder_destroy(recorder) } }

    func refreshSourceAvailability() {
        if let item = source.item(at: 1) { item.isEnabled = capture.systemAudioAvailable }
        if let item = source.item(at: 2) { item.isEnabled = capture.systemAudioAvailable }
        if let item = source.item(at: 3) { item.isEnabled = capture.screenCaptureAvailable }
        status.stringValue = capture.systemAudioAvailable
            ? "Free Record · Follow Transport off"
            : "Free Record · system audio needs macOS 14.2+"
    }

    @objc func sourceChanged() {
        let kinds: [CaptureSourceKind] = [.microphone, .systemAudio, .appAudio, .screenAudio]
        let kind = kinds[max(0, min(source.indexOfSelectedItem, kinds.count - 1))]
        do { try capture.setSource(kind) }
        catch { status.stringValue = error.localizedDescription }
    }

    @objc func toggleRecord() {
        if recording { stopRecord(); return }
        Task { @MainActor in
            do {
                if capture.sourceKind == .microphone {
                    guard await capture.requestMicrophoneAccess() else {
                        status.stringValue = "Microphone access denied"
                        return
                    }
                }
                let rate = 48000.0
                let channels = 2
                guard sketch_standalone_recorder_start(recorder, libraryRoot.path, "Standalone", "", rate, Int32(channels)) == 1 else {
                    status.stringValue = String(cString: sketch_standalone_recorder_error(recorder))
                    return
                }
                try capture.start()
                recording = true
                recordButton.title = "Pause"
                status.stringValue = "Recording…"
            } catch {
                sketch_standalone_recorder_stop(recorder)
                status.stringValue = error.localizedDescription
            }
        }
    }

    @objc func stopRecord() {
        capture.stop()
        sketch_standalone_recorder_finish(recorder)
        sketch_standalone_recorder_stop(recorder)
        recording = false
        recordButton.title = "Record"
        let folder = String(cString: sketch_standalone_recorder_folder(recorder))
        status.stringValue = folder.isEmpty ? "Stopped" : "Saved \(folder)"
        if !folder.isEmpty { onTapeFinalized?(URL(fileURLWithPath: folder, isDirectory: true)) }
    }

    private func finalizeOnLoss() {
        DispatchQueue.main.async {
            self.status.stringValue = "Source lost — finalizing take"
            self.stopRecord()
        }
    }

    private func restartTakeForFormatChange() {
        DispatchQueue.main.async {
            self.status.stringValue = "Device format changed — starting a new take"
            self.stopRecord()
        }
    }
}
