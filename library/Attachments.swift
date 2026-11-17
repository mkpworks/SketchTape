import AppKit
import WebKit
import ImageIO
import UniformTypeIdentifiers

struct AttachmentError: LocalizedError {
    let message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}

final class AttachmentWebView: WKWebView {
    var acceptDrop: ((NSPasteboard) -> Bool)?
    override func draggingEntered(_ sender: NSDraggingInfo) -> NSDragOperation {
        AttachmentController.hasImage(sender.draggingPasteboard) ? .copy : super.draggingEntered(sender)
    }
    override func draggingUpdated(_ sender: NSDraggingInfo) -> NSDragOperation {
        AttachmentController.hasImage(sender.draggingPasteboard) ? .copy : super.draggingUpdated(sender)
    }
    override func performDragOperation(_ sender: NSDraggingInfo) -> Bool {
        if AttachmentController.hasImage(sender.draggingPasteboard) { return acceptDrop?(sender.draggingPasteboard) ?? false }
        return super.performDragOperation(sender)
    }
}

extension LibraryApp {
    // Filesystem paths enter this private native service only from trusted pickers/pasteboards.
    func nativeRequest(_ operation: String, _ arguments: [String: Any], root libraryRoot: URL) throws -> [String: Any] {
        guard let catalogC = sketch_catalog_path(libraryRoot.path) else { throw AttachmentError("Catalog path unavailable") }
        defer { sketch_catalog_path_free(catalogC) }
        let catalog = String(cString: catalogC)
        let body: [String: Any] = ["version": 1, "operation": operation, "arguments": arguments]
        let json = String(decoding: try JSONSerialization.data(withJSONObject: body), as: UTF8.self)
        guard let result = sketch_library_request(libraryRoot.path, catalog, json) else { throw AttachmentError("Native image service is unavailable") }
        defer { sketch_library_free(result) }
        guard let response = try JSONSerialization.jsonObject(with: Data(bytes: result, count: strlen(result))) as? [String: Any] else { throw AttachmentError("Invalid image service response") }
        if let error = response["error"] as? String { throw AttachmentError(error) }
        return response
    }
    @objc func pasteFromMenu(_ sender: Any?) {
        if AttachmentController.hasImage(.general) { attachments.pasteIntoContext(.general) }
        else { NSApp.sendAction(Selector(("paste:")), to: nil, from: sender) }
    }
}

final class AttachmentController: NSObject, WKURLSchemeHandler {
    unowned let app: LibraryApp
    let queue = DispatchQueue(label: "local.sketchaudio.library.images", qos: .userInitiated)
    var tasks = Set<ObjectIdentifier>() // main-thread-owned URL scheme task lifetime
    init(app: LibraryApp) { self.app = app }
    static let types: [NSPasteboard.PasteboardType] = [.png, .tiff, NSPasteboard.PasteboardType("public.jpeg"), NSPasteboard.PasteboardType("public.heic")]
    static func fileURLs(_ board: NSPasteboard) -> [URL] {
        (board.readObjects(forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true]) as? [URL] ?? []).filter { $0.isFileURL }
    }
    static func hasImage(_ board: NSPasteboard) -> Bool {
        if board.availableType(from: types) != nil { return true }
        return fileURLs(board).contains { url in
            guard let type = UTType(filenameExtension: url.pathExtension) else { return false }
            return type.conforms(to: .image)
        }
    }
    func sources(_ board: NSPasteboard) throws -> [(URL, String, Bool)] {
        let files = Self.fileURLs(board)
        if !files.isEmpty { return files.map { ($0, $0.lastPathComponent, false) } }
        guard let type = board.availableType(from: Self.types), let data = board.data(forType: type) else { throw AttachmentError("The clipboard contains no supported image. Text pastes normally into notes.") }
        guard data.count <= 100 * 1024 * 1024 else { throw AttachmentError("Clipboard image is larger than 100 MiB") }
        let ext = type == .png ? "png" : type == .tiff ? "tiff" : type.rawValue == "public.jpeg" ? "jpg" : "heic"
        let file = FileManager.default.temporaryDirectory.appendingPathComponent("SketchTape-paste-\(UUID().uuidString).\(ext)")
        try data.write(to: file, options: .atomic)
        return [(file, "Clipboard.\(ext)", true)]
    }
    func announce(_ response: [String: Any]?, _ error: String?) {
        app.web.callAsyncJavaScript("window.imageImportFinished(result, error)", arguments: ["result": response ?? [:], "error": error ?? ""], in: nil, in: .page, completionHandler: nil)
    }
    func pasteIntoContext(_ board: NSPasteboard, source: String = "paste") {
        // Snapshot the pasteboard once, at the explicit paste/drop action.
        let files: [(URL, String, Bool)]
        do { files = try sources(board) } catch { announce(nil, error.localizedDescription); return }
        let root = app.root
        app.web.evaluateJavaScript("window.imagePasteContext && window.imagePasteContext()") { value, error in
            var arguments = value as? [String: Any] ?? [:]
            if arguments["target"] == nil {
                arguments["target"] = ["type": "library", "id": "recent", "recordingId": ""]
            }
            guard arguments["target"] is [String: Any] else {
                for (url, _, temporary) in files where temporary { try? FileManager.default.removeItem(at: url) }
                self.announce(nil, "Could not determine an import destination."); return
            }
            self.importFiles(files, arguments: arguments, root: root, source: source) { response, message in self.announce(response, message) }
        }
    }
    func importFiles(_ files: [(URL, String, Bool)], arguments: [String: Any], root: URL, source: String,
                     reply: @escaping ([String: Any]?, String?) -> Void) {
        queue.async {
            var imported: [[String: Any]] = [], errors: [String] = []
            for (url, name, temporary) in files {
                let access = url.startAccessingSecurityScopedResource()
                defer { if access { url.stopAccessingSecurityScopedResource() }; if temporary { try? FileManager.default.removeItem(at: url) } }
                do {
                    var args = arguments; args["path"] = url.path; args["source"] = source; args["originalFilename"] = name
                    let result = try self.app.nativeRequest("importImageFile", args, root: root)
                    if let image = result["image"] as? [String: Any] { imported.append(image) }
                } catch { errors.append("\(name): \(error.localizedDescription)") }
            }
            DispatchQueue.main.async { reply(["images": imported, "errors": errors], nil) }
        }
    }
    func handle(_ operation: String, arguments: [String: Any], reply: @escaping (Any?, String?) -> Void) -> Bool {
        let root = app.root
        if operation == "pasteImage" {
            do { importFiles(try sources(.general), arguments: arguments, root: root, source: "paste", reply: reply) }
            catch { reply(nil, error.localizedDescription) }; return true
        }
        if operation == "addImages" {
            let panel = NSOpenPanel(); panel.allowsMultipleSelection = true; panel.canChooseDirectories = false
            panel.allowedContentTypes = [.png, .jpeg, .tiff, .heic, .heif]
            panel.beginSheetModal(for: app.window) { result in
                guard result == .OK else { reply(["cancelled": true], nil); return }
                self.importFiles(panel.urls.map { ($0, $0.lastPathComponent, false) }, arguments: arguments, root: root, source: "file import", reply: reply)
            }; return true
        }
        if operation == "repairImage" {
            let panel = NSOpenPanel(); panel.canChooseDirectories = false; panel.allowsMultipleSelection = false; panel.allowedContentTypes = [.png,.jpeg,.tiff,.heic,.heif]
            panel.beginSheetModal(for: app.window) { result in
                guard result == .OK, let file = panel.url else { reply(["cancelled":true],nil); return }
                self.queue.async { do { var args=arguments; args["path"]=file.path; let result=try self.app.nativeRequest("repairImageFile",args,root:root);DispatchQueue.main.async { reply(result,nil) } } catch { DispatchQueue.main.async { reply(nil,error.localizedDescription) } } }
            }; return true
        }
        if operation == "captureScreenshot" {
            Task { @MainActor in
                do {
                    let capture = try await StillScreenshot.capture(parent: app.window)
                    guard let capture else { reply(["cancelled": true], nil); return }
                    var args = arguments; args["capturedAt"] = capture.capturedAt
                    if let application = capture.application { args["sourceApplication"] = application }
                    if let title = capture.windowTitle { args["sourceWindowTitle"] = title }
                    self.importFiles([(capture.file, "Screenshot.png", true)], arguments: args, root: root, source: "screenshot", reply: reply)
                } catch { reply(nil, error.localizedDescription) }
            }; return true
        }
        if operation == "screenPrivacySettings" {
            NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture")!)
            reply(["opened": true], nil); return true
        }
        if ["openImage", "revealImageInFinder", "copyImage"].contains(operation) {
            queue.async {
                do {
                    let result = try self.app.nativeRequest("imageFile", ["id": arguments["id"] ?? "", "variant": operation == "copyImage" ? "display" : "original"], root: root)
                    guard let path = result["path"] as? String else { throw AttachmentError("Image is unavailable") }
                    let url = URL(fileURLWithPath: path)
                    // Decode/copy bytes off the UI thread; only native pasteboard mutation is on main.
                    let data = operation == "copyImage" ? try Data(contentsOf: url) : nil
                    DispatchQueue.main.async {
                        if let data { NSPasteboard.general.clearContents(); NSPasteboard.general.setData(data, forType: .png) }
                        else if operation == "revealImageInFinder" { NSWorkspace.shared.activateFileViewerSelecting([url]) }
                        else { NSWorkspace.shared.open(url) }
                        reply(["completed": true], nil)
                    }
                } catch { DispatchQueue.main.async { reply(nil, error.localizedDescription) } }
            }; return true
        }
        return false
    }
    func webView(_ webView: WKWebView, start urlSchemeTask: WKURLSchemeTask) {
        let key = ObjectIdentifier(urlSchemeTask); tasks.insert(key)
        let root = app.root
        guard let url = urlSchemeTask.request.url, url.host == "image", url.pathComponents.count == 3,
              UUID(uuidString: url.pathComponents[1]) != nil,
              ["thumbnail", "small", "display"].contains(url.pathComponents[2]) else {
            tasks.remove(key); urlSchemeTask.didFailWithError(AttachmentError("Invalid image URL")); return
        }
        queue.async {
            do {
                let response = try self.app.nativeRequest("imageFile", ["id": url.pathComponents[1], "variant": url.pathComponents[2]], root: root)
                guard let path = response["path"] as? String, let mime = response["mime"] as? String else { throw AttachmentError("Image is unavailable") }
                let data = try Data(contentsOf: URL(fileURLWithPath: path), options: .mappedIfSafe)
                DispatchQueue.main.async {
                    guard self.tasks.remove(key) != nil else { return }
                    urlSchemeTask.didReceive(URLResponse(url: url, mimeType: mime, expectedContentLength: data.count, textEncodingName: nil))
                    urlSchemeTask.didReceive(data); urlSchemeTask.didFinish()
                }
            } catch { DispatchQueue.main.async { if self.tasks.remove(key) != nil { urlSchemeTask.didFailWithError(error) } } }
        }
    }
    func webView(_ webView: WKWebView, stop urlSchemeTask: WKURLSchemeTask) { tasks.remove(ObjectIdentifier(urlSchemeTask)) }
}
