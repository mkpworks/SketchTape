import AppKit
import WebKit
import AVFoundation
import UniformTypeIdentifiers
import Darwin

final class LibraryApp: NSObject, NSApplicationDelegate, WKScriptMessageHandlerWithReply, WKNavigationDelegate, NSWindowDelegate {
    var window: NSWindow!
    var web: WKWebView!
    let recorderPanel = RecorderPanel(frame: .zero)
    lazy var attachments = AttachmentController(app: self)
    var attachmentContext: [String: String] = [:]
    var root = URL(fileURLWithPath: UserDefaults.standard.string(forKey: "libraryRoot") ?? NSHomeDirectory() + "/Music/Sketch Tape", isDirectory: true)
    var project = ""
    var selected = ""
    var player: AVAudioPlayer?
    var playbackLease: Int32 = -1
    func stopPlayback() { player?.stop(); player=nil; if playbackLease >= 0 { Darwin.close(playbackLease); playbackLease = -1 } }
    let worker = DispatchQueue(label: "local.sketchaudio.library.service", qos: .userInitiated)
    let jobWorker = DispatchQueue(label: "local.sketchaudio.library.jobs", qos: .utility)
    let statusWorker = DispatchQueue(label: "local.sketchaudio.library.status", qos: .utility)
    var webRoot: URL { Bundle.main.resourceURL!.appendingPathComponent("Web", isDirectory: true) }
    func applicationDidFinishLaunching(_ notification: Notification) {
        let menu = NSMenu()
        let appItem = NSMenuItem(); menu.addItem(appItem)
        let appMenu = NSMenu(); appItem.submenu = appMenu
        appMenu.addItem(withTitle: "Quit SketchTape Library", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        let editItem = NSMenuItem(); menu.addItem(editItem); let editMenu = NSMenu(title: "Edit"); editItem.submenu = editMenu
        for (name, selector, key) in [("Undo", "undo:", "z"), ("Cut", "cut:", "x"), ("Copy", "copy:", "c"), ("Paste", "paste:", "v"), ("Select All", "selectAll:", "a")] {
            let item = editMenu.addItem(withTitle: name, action: name == "Paste" ? #selector(pasteFromMenu(_:)) : Selector(selector), keyEquivalent: key)
            if name == "Paste" { item.target = self }
        }
        NSApp.mainMenu = menu
        let configuration = WKWebViewConfiguration()
        configuration.userContentController.addScriptMessageHandler(self, contentWorld: .page, name: "library")
        configuration.setURLSchemeHandler(attachments, forURLScheme: "sketch-image")
        let imageWeb = AttachmentWebView(frame: .zero, configuration: configuration)
        imageWeb.acceptDrop = { [weak self] board in self?.attachments.pasteIntoContext(board, source: "file drop"); return true }
        web = imageWeb
        web.navigationDelegate = self
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1200, height: 780), styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        window.title = "SketchTape Library"; window.minSize = NSSize(width: 880, height: 600)
        window.delegate = self
        let container = NSView(frame: .zero)
        recorderPanel.translatesAutoresizingMaskIntoConstraints = false
        web.translatesAutoresizingMaskIntoConstraints = false
        container.addSubview(recorderPanel)
        container.addSubview(web)
        NSLayoutConstraint.activate([
            recorderPanel.leadingAnchor.constraint(equalTo: container.leadingAnchor),
            recorderPanel.trailingAnchor.constraint(equalTo: container.trailingAnchor),
            recorderPanel.topAnchor.constraint(equalTo: container.topAnchor),
            recorderPanel.heightAnchor.constraint(equalToConstant: 48),
            web.leadingAnchor.constraint(equalTo: container.leadingAnchor),
            web.trailingAnchor.constraint(equalTo: container.trailingAnchor),
            web.topAnchor.constraint(equalTo: recorderPanel.bottomAnchor),
            web.bottomAnchor.constraint(equalTo: container.bottomAnchor)
        ])
        recorderPanel.libraryRoot = root
        recorderPanel.onTapeFinalized = { [weak self] folder in
            self?.selected = URL(fileURLWithPath: folder.path).lastPathComponent
            self?.web.evaluateJavaScript("window.reloadContext && window.reloadContext()")
        }
        window.contentView = container; window.center(); window.makeKeyAndOrderFront(nil)
        web.loadFileURL(webRoot.appendingPathComponent("index.html"), allowingReadAccessTo: webRoot)
        NSApp.activate(ignoringOtherApps: true)
    }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard web != nil else { return .terminateNow }
        Task { @MainActor in
            do {
                _ = try await web.callAsyncJavaScript("await window.flushAnnotations()", arguments: [:], in: nil, contentWorld: .page)
                NSApp.reply(toApplicationShouldTerminate: true)
            } catch {
                let alert = NSAlert(); alert.messageText = "Annotations could not be saved"; alert.informativeText = error.localizedDescription
                alert.addButton(withTitle: "Keep Library Open"); alert.runModal()
                NSApp.reply(toApplicationShouldTerminate: false)
            }
        }
        return .terminateLater
    }
    func windowShouldClose(_ sender: NSWindow) -> Bool { NSApp.terminate(nil); return false }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    func application(_ application: NSApplication, open urls: [URL]) {
        guard let web else { applyLaunchURLs(urls); return }
        Task { @MainActor in
            do {
                _ = try await web.callAsyncJavaScript("if(window.flushAnnotations) await window.flushAnnotations()", arguments: [:], in: nil, contentWorld: .page)
                applyLaunchURLs(urls)
            } catch { attachments.announce(nil, "Save current notes before switching context: \(error.localizedDescription)") }
        }
    }
    var launchGeneration = 0
    var pendingVisual = ""
    var pendingRoute = ""
    func applyLaunchURLs(_ urls: [URL]) {
        guard let url = urls.first, url.scheme == "sketchtape-library", let components = URLComponents(url: url, resolvingAgainstBaseURL: false) else { return }
        let values = components.queryItems ?? []
        let generation = { launchGeneration += 1; return launchGeneration }()
        // Only an explicit plugin launch URL can select a filesystem root; JavaScript cannot.
            if let path = values.first(where: { $0.name == "root" })?.value, path.hasPrefix("/") {
            root = URL(fileURLWithPath: path, isDirectory: true)
            UserDefaults.standard.set(path, forKey: "libraryRoot")
            recorderPanel.libraryRoot = root
        }
        project = values.first(where: { $0.name == "project" })?.value ?? ""
        selected = values.first(where: { $0.name == "recording" })?.value ?? ""
        pendingVisual = values.first(where: { $0.name == "visual" })?.value ?? ""
        pendingRoute = values.first(where: { $0.name == "route" })?.value ?? ""
        attachmentContext = [:]
        if let type = values.first(where: { $0.name == "imageTargetType" })?.value,
           let id = values.first(where: { $0.name == "imageTargetId" })?.value {
            attachmentContext = ["type": type, "id": id, "recordingId": type == "project" ? "" : selected]
        }
        if let name = values.first(where: { $0.name == "projectName" })?.value, !name.isEmpty, UUID(uuidString: project) != nil {
            let launchRoot = root, launchProject = project, launchSelected = selected, launchVisual = pendingVisual, launchRoute = pendingRoute
            worker.async {
                do {
                    let result = try self.nativeRequest("listProjects", [:], root: launchRoot)
                    let projects = result["projects"] as? [[String: Any]] ?? []
                    if !projects.contains(where: { ($0["id"] as? String) == launchProject }) {
                        _ = try self.nativeRequest("saveProject", ["id": launchProject, "name": name], root: launchRoot)
                    }
                    DispatchQueue.main.async {
                        guard generation == self.launchGeneration, self.root == launchRoot, self.project == launchProject else { return }
                        self.finishLaunch(selected: launchSelected, visual: launchVisual, route: launchRoute)
                    }
                } catch { DispatchQueue.main.async { self.attachments.announce(nil, error.localizedDescription) } }
            }
        } else {
            finishLaunch(selected: selected, visual: pendingVisual, route: pendingRoute)
        }
        window?.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
    }
    func finishLaunch(selected recordingId: String, visual: String, route: String) {
        if route == "editor", !recordingId.isEmpty, let web {
            let script = "window.openSharedEditor && window.openSharedEditor(\(jsonString(recordingId)), \(jsonString(visual)))"
            web.evaluateJavaScript(script)
        } else if let web {
            web.evaluateJavaScript("window.reloadContext && window.reloadContext()")
        }
    }
    func jsonString(_ value: String) -> String {
        let data = try? JSONSerialization.data(withJSONObject: value, options: [])
        return data.flatMap { String(data: $0, encoding: .utf8) } ?? "\"\""
    }
    func chooseExportDestination(_ completion: @escaping (URL?) -> Void) {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.allowsMultipleSelection = false
        panel.prompt = "Export Here"
        panel.message = "Choose a folder for the exported audio files"
        panel.beginSheetModal(for: window) { response in
            completion(response == .OK ? panel.url : nil)
        }
    }
    func revealExportedPaths(_ paths: [String]) {
        let urls = paths.filter { !$0.isEmpty }.map { URL(fileURLWithPath: $0) }
        guard !urls.isEmpty else { return }
        NSWorkspace.shared.activateFileViewerSelecting(urls)
    }
    func dispatchNative(operation: String, arguments: [String: Any], replyHandler: @escaping (Any?, String?) -> Void) {
        let libraryRoot = root
        let catalogPath = sketch_catalog_path(libraryRoot.path).map { path -> String in
            defer { sketch_catalog_path_free(path) }
            return String(cString: path)
        } ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("Sketch Tape/Catalogs/unknown.sqlite").path
        var native: [String: Any] = ["version": 1, "operation": operation, "arguments": arguments]
        if operation == "play" { native["operation"] = "getPlaybackAsset" }
        if operation == "revealInFinder" { native["operation"] = "getRevealAsset" }
        if operation == "saveRecordingFields" { native["operation"] = "updateRecordingMetadata" }
        if operation == "saveVisualFields" { native["operation"] = "updateImageMetadata" }
        let queue = ["getJobs", "cancelJob"].contains(operation) ? statusWorker : ["executeJob", "exportCollectionToMusic", "archiveLossless", "exportAAC", "exportWave", "play"].contains(operation) ? jobWorker : worker
        queue.async {
            do {
                let data = try JSONSerialization.data(withJSONObject: native)
                let json = String(decoding: data, as: UTF8.self)
                guard let result = sketch_library_request(libraryRoot.path, catalogPath, json) else { throw NSError(domain: "Library", code: 1) }
                let responseData = Data(bytes: result, count: strlen(result)); sketch_library_free(result)
                guard let response = try JSONSerialization.jsonObject(with: responseData) as? [String: Any] else { throw NSError(domain: "Library", code: 2) }
                if operation == "createJob", let jobID = response["jobId"] as? String {
                    self.jobWorker.async {
                        let job: [String: Any] = ["version": 1, "operation": "executeJob", "arguments": ["id": jobID]]
                        guard let data = try? JSONSerialization.data(withJSONObject: job),
                              let result = sketch_library_request(libraryRoot.path, catalogPath, String(decoding: data, as: UTF8.self)) else { return }
                        defer { sketch_library_free(result) }
                        guard let finished = try? JSONSerialization.jsonObject(with: Data(bytes: result, count: strlen(result))) as? [String: Any],
                              let jobInfo = finished["job"] as? [String: Any] else { return }
                        let paths = ((jobInfo["items"] as? [[String: Any]]) ?? []).compactMap { $0["exportPath"] as? String }
                        DispatchQueue.main.async { self.revealExportedPaths(paths) }
                    }
                }
                DispatchQueue.main.async {
                    if let error = response["error"] as? String { replyHandler(nil, error); return }
                    if operation == "play", let path = response["path"] as? String {
                        do {
                            self.stopPlayback()
                            let folder = response["folder"] as? String ?? URL(fileURLWithPath: path).deletingLastPathComponent().path
                            self.playbackLease = Darwin.open(folder, O_RDONLY | O_DIRECTORY | O_NOFOLLOW)
                            guard self.playbackLease >= 0, flock(self.playbackLease, LOCK_SH | LOCK_NB) == 0 else { self.stopPlayback(); throw NSError(domain: "Recording is being managed; retry playback", code: 1) }
                            self.player = try AVAudioPlayer(contentsOf: URL(fileURLWithPath: path))
                            let seconds = arguments["seconds"] as? Double ?? 0
                            if seconds.isFinite { self.player?.currentTime = max(0, min(seconds, self.player?.duration ?? 0)) }
                            let autostart = arguments["autostart"] as? Bool ?? true
                            if autostart { self.player?.play() }
                            replyHandler(["playing": self.player?.isPlaying ?? false, "position": self.player?.currentTime ?? 0, "duration": self.player?.duration ?? 0, "finalized": true], nil)
                        }
                        catch { self.stopPlayback(); replyHandler(nil, error.localizedDescription) }
                    } else if operation == "revealInFinder" || operation == "exportWave" || operation == "exportAAC", let path = response["path"] as? String {
                        self.revealExportedPaths([path]); replyHandler(["completed": true, "path": path], nil)
                    } else { replyHandler(response, nil) }
                }
            } catch { DispatchQueue.main.async { replyHandler(nil, error.localizedDescription) } }
        }
    }
    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction, decisionHandler: @escaping (WKNavigationActionPolicy) -> Void) {
        decisionHandler(action.request.url?.standardizedFileURL == webRoot.appendingPathComponent("index.html").standardizedFileURL ? .allow : .cancel)
    }
    func userContentController(_ controller: WKUserContentController, didReceive message: WKScriptMessage, replyHandler: @escaping (Any?, String?) -> Void) {
        guard message.frameInfo.isMainFrame,
              message.frameInfo.request.url?.standardizedFileURL == webRoot.appendingPathComponent("index.html").standardizedFileURL,
              let body = message.body as? [String: Any], body["version"] as? Int == 1,
              let operation = body["operation"] as? String else { replyHandler(nil, "Invalid library request"); return }
        let arguments = body["arguments"] as? [String: Any] ?? [:]
        if attachments.handle(operation, arguments: arguments, reply: replyHandler) { return }
        if operation == "context" {
            replyHandler(["root": root.path, "projectId": project, "recordingId": selected, "attachmentContext": attachmentContext, "visualId": pendingVisual, "route": pendingRoute], nil); return
        }
        if operation == "chooseLibrary" {
            let panel = NSOpenPanel(); panel.canChooseFiles = false; panel.canChooseDirectories = true; panel.allowsMultipleSelection = false
            panel.beginSheetModal(for: window) { response in
                if response == .OK, let url = panel.url { self.stopPlayback(); self.root = url; UserDefaults.standard.set(url.path, forKey: "libraryRoot") }
                replyHandler(["root": self.root.path], nil)
            }; return
        }
        if operation == "playback" {
            switch arguments["action"] as? String {
            case "pause": player?.pause()
            case "resume": player?.play()
            case "stop": stopPlayback()
            case "seek": if let seconds = arguments["seconds"] as? Double, seconds.isFinite { player?.currentTime = max(0, min(seconds, player?.duration ?? 0)) }
            case "loop": player?.numberOfLoops = (arguments["enabled"] as? Bool == true) ? -1 : 0
            case "poll": break
            default: break
            }
            let state: [String: Any] = ["position": player?.currentTime ?? 0, "duration": player?.duration ?? 0, "playing": (player?.isPlaying ?? false) as Bool]
            replyHandler(state, nil); return
        }
        if operation == "addLibrarySource" {
            let panel = NSOpenPanel(); panel.canChooseFiles = false; panel.canChooseDirectories = true; panel.allowsMultipleSelection = false
            panel.message = "Choose a folder to index in place (files are not copied)."
            panel.beginSheetModal(for: window) { response in
                guard response == .OK, let url = panel.url else { replyHandler(["cancelled": true], nil); return }
                self.dispatchNative(operation: "addLibrarySource", arguments: ["path": url.path, "displayName": url.lastPathComponent], replyHandler: { result, error in
                    if let error { replyHandler(nil, error); return }
                    if let id = (result as? [String: Any])?["id"] as? String {
                        self.dispatchNative(operation: "scanLibrarySource", arguments: ["id": id], replyHandler: replyHandler)
                    } else {
                        replyHandler(result, nil)
                    }
                })
            }
            return
        }
        if operation == "importAudio" {
            let panel = NSOpenPanel(); panel.canChooseFiles = true; panel.canChooseDirectories = false; panel.allowsMultipleSelection = true
            panel.allowedContentTypes = [.audio, .wav, .aiff, .mpeg4Audio]
            panel.message = "Import copies selected audio into the SketchTape library."
            panel.beginSheetModal(for: window) { response in
                guard response == .OK else { replyHandler(["cancelled": true], nil); return }
                let paths = panel.urls.map(\.path)
                self.dispatchNative(operation: "importAudio", arguments: ["paths": paths], replyHandler: replyHandler)
            }
            return
        }
        let allowed: Set<String> = ["listImages", "getImage", "updateImageMetadata", "linkImage", "unlinkImage", "deleteImage", "imageStorageStatistics", "listMusicPlaylists", "exportCollectionToMusic", "createJob", "getJobs", "cancelJob", "executeJob", "refresh", "rebuild", "listRecordings", "getRecording", "getWaveform", "updateRecordingMetadata", "getMarkers", "placeMarker", "stepMarker", "listProjects", "saveProject", "listCollections", "saveCollection", "deleteCollection", "getStorageStatistics", "archiveLossless", "exportAAC", "play", "revealInFinder", "exportWave", "searchLibrary", "loadEditor", "saveRecordingFields", "saveVisualFields", "listVideoSources", "previewVideoFrame", "saveVideoKeyframe", "publishVideoSource", "editorContext", "editorHostAction", "getImageCanvas", "saveImageCanvas", "currentSequence", "changesSince", "listLibrarySources", "addLibrarySource", "scanLibrarySource", "importAudio", "saveClip", "exportSelection"]
        guard allowed.contains(operation) else { replyHandler(nil, "Unsupported operation"); return }
        if operation == "exportWave" || operation == "exportAAC" ||
            (operation == "createJob" && ["exportWave", "exportAAC"].contains(arguments["jobOperation"] as? String ?? "")) {
            chooseExportDestination { destination in
                guard let destination else { replyHandler(["cancelled": true], nil); return }
                var args = arguments
                args.removeValue(forKey: "destinationDirectory")
                args["destinationDirectory"] = destination.path
                self.dispatchNative(operation: operation, arguments: args, replyHandler: replyHandler)
            }
            return
        }
        if operation == "editorContext" {
            replyHandler(["root": root.path, "recordingId": selected, "visualId": pendingVisual, "generation": 1, "route": pendingRoute.isEmpty ? "library" : pendingRoute, "capabilities": ["screenshot": true, "chooseVideo": true, "openInLibrary": false, "host": "library"]], nil)
            return
        }
        if operation == "editorHostAction" {
            let action = arguments["action"] as? String ?? ""
            if action == "chooseVideo" {
                let panel = NSOpenPanel(); panel.allowedContentTypes = [.movie, .mpeg4Movie, .quickTimeMovie]
                panel.beginSheetModal(for: window) { response in
                    guard response == .OK, let url = panel.url else { replyHandler(["cancelled": true], nil); return }
                    self.worker.async {
                        do {
                            let published = try self.nativeRequest("publishVideoSource", ["id": self.selected, "path": url.path, "label": url.lastPathComponent], root: self.root)
                            DispatchQueue.main.async { replyHandler(published, nil) }
                        } catch { DispatchQueue.main.async { replyHandler(nil, error.localizedDescription) } }
                    }
                }
                return
            }
            if action == "play" || action == "pause" || action == "resume" || action == "stop" || action == "seek" {
                if action == "play" || action == "resume" {
                    if let player, !player.isPlaying {
                        player.play()
                        replyHandler(["position": player.currentTime, "duration": player.duration, "playing": true], nil)
                        return
                    }
                    if player == nil || action == "play" {
                        let id = arguments["id"] as? String ?? selected
                        dispatchNative(operation: "play", arguments: ["id": id], replyHandler: replyHandler)
                        return
                    }
                }
                switch action {
                case "pause": player?.pause()
                case "stop": stopPlayback()
                case "seek":
                    if let seconds = arguments["seconds"] as? Double, seconds.isFinite {
                        player?.currentTime = max(0, min(seconds, player?.duration ?? 0))
                    }
                default: break
                }
                replyHandler(["position": player?.currentTime ?? 0, "duration": player?.duration ?? 0, "playing": player?.isPlaying ?? false], nil)
                return
            }
            if action == "reveal" {
                do {
                    let result = try nativeRequest("getRevealAsset", ["id": selected], root: root)
                    if let path = result["path"] as? String {
                        NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: path)])
                    }
                    replyHandler(["ok": true], nil)
                } catch {
                    replyHandler(nil, error.localizedDescription)
                }
                return
            }
            replyHandler(["ok": true], nil)
            return
        }
        if operation == "loadEditor" {
            let id = arguments["id"] as? String ?? selected
            if !id.isEmpty { selected = id }
            worker.async {
                do {
                    let recording = try self.nativeRequest("getRecording", ["id": id], root: self.root)
                    let markers = try self.nativeRequest("getMarkers", ["id": id], root: self.root)
                    let visuals = try self.nativeRequest("listImages", ["recordingId": id, "relatedRecording": true, "offset": arguments["offset"] ?? 0], root: self.root)
                    var payload: [String: Any] = [
                        "recording": recording["recording"] as Any,
                        "markers": markers["markers"] as Any,
                        "ideas": markers["ideas"] as Any,
                        "visuals": visuals["images"] as Any,
                        "generation": 1
                    ]
                    if let visualId = arguments["visualId"] as? String, !visualId.isEmpty {
                        if let focused = try? self.nativeRequest("getImage", ["id": visualId], root: self.root) {
                            payload["focusedVisual"] = focused["image"] as Any
                        }
                    }
                    DispatchQueue.main.async { replyHandler(payload, nil) }
                } catch { DispatchQueue.main.async { replyHandler(nil, error.localizedDescription) } }
            }
            return
        }
        var args = arguments
        args.removeValue(forKey: "destinationDirectory")
        dispatchNative(operation: operation, arguments: args, replyHandler: replyHandler)
    }
}
#if IMAGE_CLIPBOARD_TESTS
runAttachmentClipboardTests()
#else
let app = NSApplication.shared
let delegate = LibraryApp()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.run()

#endif
