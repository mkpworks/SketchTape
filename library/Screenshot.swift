import AppKit
import ScreenCaptureKit
import CoreImage
import CoreMedia

struct StillScreenshot {
    let file: URL
    let capturedAt: String
    let application: String?
    let windowTitle: String?
    @MainActor static func capture(parent: NSWindow) async throws -> StillScreenshot? {
        guard #available(macOS 14.0, *) else { throw AttachmentError("Direct screenshot capture requires macOS 14 or newer. Clipboard paste and Add Image work on macOS 13.") }
        guard CGPreflightScreenCaptureAccess() || CGRequestScreenCaptureAccess() else {
            throw AttachmentError("Allow Sketch Tape Library in System Settings → Privacy & Security → Screen Recording, then retry. Paste and Add Image do not need this permission.")
        }
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        let windows = content.windows.filter { $0.isOnScreen && $0.owningApplication?.processID != ProcessInfo.processInfo.processIdentifier && $0.frame.width > 1 && $0.frame.height > 1 }
        let alert = NSAlert(); alert.messageText = "Capture Screenshot"; alert.informativeText = "Choose a visible window, display, or a region of a display. Only one still image will be captured."
        let chooser = NSPopUpButton(frame: NSRect(x: 0, y: 0, width: 420, height: 28))
        for display in content.displays {
            let name = NSScreen.screens.first { ($0.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber)?.uint32Value == display.displayID }?.localizedName ?? "Display \(display.displayID)"
            chooser.addItem(withTitle: "Region — \(name)"); chooser.addItem(withTitle: "Full display — \(name)")
        }
        for window in windows { chooser.addItem(withTitle: "\(window.owningApplication?.applicationName ?? "Application") — \(window.title ?? "Window")") }
        alert.accessoryView = chooser; alert.addButton(withTitle: "Capture"); alert.addButton(withTitle: "Cancel")
        let result = await alert.beginSheetModal(for: parent)
        guard result == .alertFirstButtonReturn else { return nil }
        let selected = chooser.indexOfSelectedItem
        guard selected >= 0 else { throw AttachmentError("No capture source is available") }
        let filter: SCContentFilter
        var rect: CGRect?
        var application: String?, title: String?
        if selected < content.displays.count * 2 {
            let display = content.displays[selected / 2]
            filter = SCContentFilter(display: display, excludingApplications: content.applications.filter { $0.processID == ProcessInfo.processInfo.processIdentifier }, exceptingWindows: [])
            if selected % 2 == 0 {
                guard let screen = NSScreen.screens.first(where: { ($0.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber)?.uint32Value == display.displayID }) else { throw AttachmentError("The display was disconnected") }
                guard let region = await ScreenshotRegionPicker.select(on: screen) else { return nil }
                rect = region
            }
        } else {
            let window = windows[selected - content.displays.count * 2]
            filter = SCContentFilter(desktopIndependentWindow: window)
            application = window.owningApplication?.applicationName; title = window.title
        }
        // Matches the existing companion's still-image configuration: native scale, no audio/cursor.
        let configuration = SCStreamConfiguration()
        let bounds = rect ?? filter.contentRect
        let scale = CGFloat(filter.pointPixelScale)
        configuration.width = max(1, Int(bounds.width * scale)); configuration.height = max(1, Int(bounds.height * scale))
        guard configuration.width <= 16384, configuration.height <= 16384, configuration.width * configuration.height <= 40_000_000 else { throw AttachmentError("Capture exceeds the 40-megapixel image limit; choose a smaller region") }
        if let rect { configuration.sourceRect = rect }
        configuration.capturesAudio = false; configuration.showsCursor = false
        let sample = try await SCScreenshotManager.captureSampleBuffer(contentFilter: filter, configuration: configuration)
        guard let buffer = sample.imageBuffer else { throw AttachmentError("The selected source returned no image; it may have disappeared") }
        let ci = CIImage(cvPixelBuffer: buffer)
        guard let image = CIContext().createCGImage(ci, from: ci.extent), let png = NSBitmapImageRep(cgImage: image).representation(using: .png, properties: [:]) else { throw AttachmentError("Could not encode screenshot") }
        let file = FileManager.default.temporaryDirectory.appendingPathComponent("SketchTape-screen-\(UUID().uuidString).png")
        try png.write(to: file, options: .atomic)
        return StillScreenshot(file: file, capturedAt: ISO8601DateFormatter().string(from: Date()), application: application, windowTitle: title)
    }
}

@MainActor final class ScreenshotRegionPanel: NSPanel { override var canBecomeKey: Bool { true } }

@MainActor final class ScreenshotRegionPicker: NSView {
    var start: NSPoint?, end: NSPoint?
    var completion: ((CGRect?) -> Void)?
    override var acceptsFirstResponder: Bool { true }
    override func draw(_ dirtyRect: NSRect) {
        NSColor.black.withAlphaComponent(0.25).setFill(); bounds.fill()
        if let start, let end {
            let rect = NSRect(x: min(start.x,end.x), y: min(start.y,end.y), width: abs(start.x-end.x), height: abs(start.y-end.y))
            NSColor.systemOrange.setStroke(); let path = NSBezierPath(rect: rect); path.lineWidth = 2; path.stroke()
        }
        ("Drag to select a region • Escape to cancel" as NSString).draw(at: NSPoint(x: 24,y: bounds.height-40), withAttributes: [.foregroundColor: NSColor.white, .font: NSFont.systemFont(ofSize: 18)])
    }
    override func mouseDown(with event: NSEvent) { start = convert(event.locationInWindow, from: nil); end = start; needsDisplay = true }
    override func mouseDragged(with event: NSEvent) { end = convert(event.locationInWindow, from: nil); needsDisplay = true }
    override func mouseUp(with event: NSEvent) {
        guard let start else { return }; let end = convert(event.locationInWindow, from: nil)
        let rectangle = CGRect(x: min(start.x,end.x), y: bounds.height-max(start.y,end.y), width: abs(start.x-end.x), height: abs(start.y-end.y))
        completion?(rectangle.width >= 2 && rectangle.height >= 2 ? rectangle : nil)
    }
    override func keyDown(with event: NSEvent) { if event.keyCode == 53 { completion?(nil) } }
    static func select(on screen: NSScreen) async -> CGRect? {
        await withCheckedContinuation { continuation in
            let panel = ScreenshotRegionPanel(contentRect: screen.frame, styleMask: [.borderless], backing: .buffered, defer: false)
            panel.isReleasedWhenClosed = false; panel.level = .screenSaver; panel.isOpaque = false; panel.backgroundColor = .clear
            let view = ScreenshotRegionPicker(frame: NSRect(origin: .zero,size: screen.frame.size)); panel.contentView = view
            var finished = false
            view.completion = { [weak view] result in guard !finished else { return }; finished = true; view?.completion = nil; panel.orderOut(nil); panel.contentView = nil; continuation.resume(returning: result) }
            panel.makeKeyAndOrderFront(nil); panel.makeFirstResponder(view); NSApp.activate(ignoringOtherApps: true)
        }
    }
}
