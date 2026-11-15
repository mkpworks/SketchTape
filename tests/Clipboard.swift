import AppKit

func runAttachmentClipboardTests() {
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let app = LibraryApp(), folder = FileManager.default.temporaryDirectory.appendingPathComponent("SketchTape-clipboard-test-\(UUID().uuidString)")
    func check(_ condition: Bool, _ message: String) { if !condition { fatalError(message) } }
    do {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: folder) }
        let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 16, pixelsHigh: 8, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 64, bitsPerPixel: 32)!
        let png = bitmap.representation(using: .png, properties: [:])!, tiff = bitmap.tiffRepresentation!
        check(!AttachmentController.hasImage(board), "Empty clipboard recognized as image")
        board.setString("Normal notes", forType: .string)
        check(!AttachmentController.hasImage(board), "Text paste was intercepted")
        do { _ = try app.attachments.sources(board); fatalError("Text accepted as image") } catch is AttachmentError {}
        for (type, data) in [(NSPasteboard.PasteboardType.png, png), (.tiff, tiff)] {
            board.clearContents(); board.setData(data, forType: type)
            check(AttachmentController.hasImage(board), "Native bitmap missing")
            let sources = try app.attachments.sources(board)
            check(sources.count == 1 && sources[0].2, "Bitmap import not temporary")
            check(try Data(contentsOf: sources[0].0) == data, "Bitmap bytes changed")
            try FileManager.default.removeItem(at: sources[0].0)
        }
        board.clearContents(); board.setData(png, forType: .png); board.setData(tiff, forType: .tiff); board.setString("Screenshot", forType: .string)
        let representations = try app.attachments.sources(board)
        check(representations.count == 1, "Duplicate representations imported twice")
        try FileManager.default.removeItem(at: representations[0].0)
        let file = folder.appendingPathComponent("合成器.png"); try png.write(to: file)
        board.clearContents(); check(board.writeObjects([file as NSURL]), "File URL pasteboard write")
        check(AttachmentController.hasImage(board), "Image file URL missing")
        let files = try app.attachments.sources(board)
        check(files.count == 1 && files[0].0 == file && !files[0].2, "File URL import changed")
        board.clearContents(); board.declareTypes([.png], owner: nil)
        do { _ = try app.attachments.sources(board); fatalError("Unavailable clipboard bytes accepted") } catch is AttachmentError {}
        print("Clipboard: PNG, TIFF, file URL, text, empty, duplicate representations and unavailable bytes passed")
    } catch { fatalError("Clipboard test: \(error)") }
}
