import AppKit
import WebKit
import AVFoundation
import CryptoKit
import Darwin

final class LibraryApp: NSObject, NSApplicationDelegate, WKScriptMessageHandlerWithReply, WKNavigationDelegate, NSWindowDelegate {
    var window: NSWindow!
    var web: WKWebView!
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
        appMenu.addItem(withTitle: "Quit Sketch Tape Library", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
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
        window.title = "Sketch Tape Library"; window.minSize = NSSize(width: 880, height: 600)
        window.delegate = self
        window.contentView = web; window.center(); window.makeKeyAndOrderFront(nil)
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
    func applyLaunchURLs(_ urls: [URL]) {
        guard let url = urls.first, url.scheme == "sketchtape-library", let components = URLComponents(url: url, resolvingAgainstBaseURL: false) else { return }
        let values = components.queryItems ?? []
        // Only an explicit plugin launch URL can select a filesystem root; JavaScript cannot.
        if let path = values.first(where: { $0.name == "root" })?.value, path.hasPrefix("/") {
            root = URL(fileURLWithPath: path, isDirectory: true)
            UserDefaults.standard.set(path, forKey: "libraryRoot")
        }
        project = values.first(where: { $0.name == "project" })?.value ?? ""
        selected = values.first(where: { $0.name == "recording" })?.value ?? ""
        attachmentContext = [:]
        if let type = values.first(where: { $0.name == "imageTargetType" })?.value,
           let id = values.first(where: { $0.name == "imageTargetId" })?.value {
            attachmentContext = ["type": type, "id": id, "recordingId": type == "project" ? "" : selected]
        }
        if let name = values.first(where: { $0.name == "projectName" })?.value, !name.isEmpty, UUID(uuidString: project) != nil {
            let launchRoot = root, launchProject = project
            worker.async {
                do {
                    let result = try self.nativeRequest("listProjects", [:], root: launchRoot)
                    let projects = result["projects"] as? [[String: Any]] ?? []
                    if !projects.contains(where: { ($0["id"] as? String) == launchProject }) {
                        _ = try self.nativeRequest("saveProject", ["id": launchProject, "name": name], root: launchRoot)
                    }
                    DispatchQueue.main.async {
                        if self.root == launchRoot, self.project == launchProject { self.web?.evaluateJavaScript("window.reloadContext && window.reloadContext()") }
                    }
                } catch { DispatchQueue.main.async { self.attachments.announce(nil, error.localizedDescription) } }
            }
        } else if let web { web.evaluateJavaScript("window.reloadContext && window.reloadContext()") }
        window?.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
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
            replyHandler(["root": root.path, "projectId": project, "recordingId": selected, "attachmentContext": attachmentContext], nil); return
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
            default: break
            }
            let state: [String: Any] = ["position": player?.currentTime ?? 0, "duration": player?.duration ?? 0, "playing": (player?.isPlaying ?? false) as Bool]
            replyHandler(state, nil); return
        }
        let allowed: Set<String> = ["listImages", "getImage", "updateImageMetadata", "linkImage", "unlinkImage", "deleteImage", "imageStorageStatistics", "listMusicPlaylists", "exportCollectionToMusic", "createJob", "getJobs", "cancelJob", "executeJob", "refresh", "rebuild", "listRecordings", "getRecording", "getWaveform", "updateRecordingMetadata", "getMarkers", "listProjects", "saveProject", "listCollections", "saveCollection", "deleteCollection", "getStorageStatistics", "archiveLossless", "exportAAC", "play", "revealInFinder", "exportWave"]
        guard allowed.contains(operation) else { replyHandler(nil, "Unsupported operation"); return }
        let libraryRoot = root
        let digest = SHA256.hash(data: Data(libraryRoot.standardizedFileURL.path.utf8)).map { String(format: "%02x", $0) }.joined()
        let catalog = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("Sketch Tape/Catalogs/\(digest).sqlite")
        var native = body
        if operation == "play" { native["operation"] = "getPlaybackAsset" }
        if operation == "revealInFinder" { native["operation"] = "getRevealAsset" }
        let queue = ["getJobs", "cancelJob"].contains(operation) ? statusWorker : ["executeJob", "exportCollectionToMusic", "archiveLossless", "exportAAC", "exportWave", "play"].contains(operation) ? jobWorker : worker
        queue.async {
            do {
                let data = try JSONSerialization.data(withJSONObject: native)
                let json = String(decoding: data, as: UTF8.self)
                guard let result = sketch_library_request(libraryRoot.path, catalog.path, json) else { throw NSError(domain: "Library", code: 1) }
                let responseData = Data(bytes: result, count: strlen(result)); sketch_library_free(result)
                guard let response = try JSONSerialization.jsonObject(with: responseData) as? [String: Any] else { throw NSError(domain: "Library", code: 2) }
                if operation == "createJob", let jobID = response["jobId"] as? String {
                    self.jobWorker.async {
                        let job: [String: Any] = ["version": 1, "operation": "executeJob", "arguments": ["id": jobID]]
                        if let data = try? JSONSerialization.data(withJSONObject: job), let result = sketch_library_request(libraryRoot.path, catalog.path, String(decoding: data, as: UTF8.self)) { sketch_library_free(result) }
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
                            self.player = try AVAudioPlayer(contentsOf: URL(fileURLWithPath: path)); self.player?.play(); replyHandler(["playing": true], nil)
                        }
                        catch { self.stopPlayback(); replyHandler(nil, error.localizedDescription) }
                    } else if operation == "revealInFinder" || operation == "exportWave" || operation == "exportAAC", let path = response["path"] as? String {
                        NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: path)]); replyHandler(["completed": true], nil)
                    } else { replyHandler(response, nil) }
                }
            } catch { DispatchQueue.main.async { replyHandler(nil, error.localizedDescription) } }
        }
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
