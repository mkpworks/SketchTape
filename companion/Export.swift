import AVFoundation
import CoreGraphics

struct VideoExport {
    let session: AVAssetExportSession
    let temporary, destination: URL
}

struct ClockSpan {
    let start, end: Double
    let firstFrame, lastFrame: Double
    func frame(at time: Double) -> Double {
        firstFrame + (time - start) * (lastFrame - firstFrame) / (end - start)
    }
}

func clockSpans(_ points: [ClockPoint], rate: Double, endFrame: Int64) -> [ClockSpan] {
    points.enumerated().compactMap { i, p in
        let next = i + 1 < points.count ? points[i + 1] : nil
        let end = Double(next?.frame ?? endFrame)
        guard end > Double(p.frame) else { return nil }
        let predicted = p.time + (end - Double(p.frame)) / rate
        let clockEnd: Double
        if let next, next.discontinuity {
            clockEnd = next.priorEnd > p.time && next.priorEnd <= next.time ? next.priorEnd : min(predicted, next.time)
        } else if let next, next.time > p.time,
                  abs(next.time - predicted) < 0.15 {
            clockEnd = next.time
        } else { clockEnd = predicted }
        guard clockEnd > p.time else { return nil }
        return ClockSpan(start: p.time, end: clockEnd, firstFrame: Double(p.frame), lastFrame: end)
    }
}

private struct LayerSpan {
    let first, end: CMTime
    let track: AVMutableCompositionTrack
    let transform: CGAffineTransform
}
private func seconds(_ value: Double) -> CMTime { CMTime(seconds: value, preferredTimescale: 600_000) }

@MainActor func makeExport(_ r: Request, session: Session) async throws -> VideoExport {
    let m = try session.manifest()
    guard let first = r.data["first"] as? Int64, let end = r.data["end"] as? Int64,
          let rate = m["rate"] as? Double, rate > 0, first >= 0, end > first,
          end <= (m["frames"] as? Int64 ?? 0),
          let destinationPath = r.data["destination"] as? String, destinationPath.hasPrefix("/")
    else { throw CaptureError("Select a valid audio range and output file.") }
    let destination = URL(fileURLWithPath: destinationPath)
    guard destination.pathExtension.lowercased() == "mp4", !fm.fileExists(atPath: destination.path) else {
        throw CaptureError("Choose a new .mp4 filename.")
    }
    let temporary = destination.deletingLastPathComponent().appendingPathComponent(".\(r.id).partial.mp4")
    let layout = r.data["layout"] as? String ?? "pip"
    let metadata = ((try? fm.contentsOfDirectory(at: session.assets, includingPropertiesForKeys: nil)) ?? [])
        .filter { $0.pathExtension == "json" }
        .compactMap { try? readJSON($0) }
        .filter { $0["session"] as? String == session.id && sameBoot($0["boot"] as? String, m["clockBoot"] as? String) }
        .sorted { ($0["firstHost"] as? Double ?? 0) < ($1["firstHost"] as? Double ?? 0) }
    let clock = clockSpans(session.clock(), rate: rate, endFrame: m["frames"] as? Int64 ?? end)
    let composition = AVMutableComposition()
    let audio = AVURLAsset(url: session.url.appendingPathComponent("audio.caf"))
    guard let source = try await audio.loadTracks(withMediaType: .audio).first,
          let audioTrack = composition.addMutableTrack(withMediaType: .audio, preferredTrackID: kCMPersistentTrackID_Invalid)
    else { throw CaptureError("The original audio could not be opened.") }
    let scale = CMTimeScale(rate.rounded())
    let duration = CMTime(value: end - first, timescale: scale)
    try audioTrack.insertTimeRange(CMTimeRange(start: CMTime(value: first, timescale: scale), duration: duration),
                                   of: source, at: .zero)
    let render = CGSize(width: 1920, height: 1080)
    var spans: [LayerSpan] = []
    // Camera layers come before the screen layer so the camera sits in front in PiP.
    let kinds = layout == "camera" ? ["camera"] : layout == "desktop" ? ["screen"] : ["camera", "screen"]
    let present = Set(metadata.compactMap { $0["kind"] as? String })
    for kind in kinds {
        var lastEnd = CMTime.zero
        guard let target = composition.addMutableTrack(withMediaType: .video,
                                                        preferredTrackID: kCMPersistentTrackID_Invalid) else { continue }
        let bounds: CGRect
        if kinds.count == 1 || present.intersection(kinds).count < 2 { bounds = CGRect(origin: .zero, size: render) }
        else if layout == "side" {
            bounds = CGRect(x: kind == "screen" ? 0 : 960, y: 0, width: 960, height: 1080)
        } else if kind == "camera" { bounds = CGRect(x: 1392, y: 760, width: 480, height: 270) }
        else { bounds = CGRect(origin: .zero, size: render) }
        for item in metadata where item["kind"] as? String == kind {
            guard let file = item["file"] as? String, URL(fileURLWithPath: file).lastPathComponent == file,
                  let t0 = item["firstHost"] as? Double, let t1 = item["lastHost"] as? Double, t1 > t0,
                  let mediaLast = item["mediaLast"] as? Double, mediaLast > 0 else { continue }
            let url = session.assets.appendingPathComponent(file)
            guard fm.fileExists(atPath: url.path) else { continue }
            let asset = AVURLAsset(url: url)
            guard let source = try await asset.loadTracks(withMediaType: .video).first else { continue }
            let size = try await source.load(.naturalSize)
            let base = try await source.load(.preferredTransform)
            let actual = CGRect(origin: .zero, size: size).applying(base)
            guard actual.width > 0, actual.height > 0 else { continue }
            let factor = min(bounds.width / actual.width, bounds.height / actual.height)
            let transform = base.concatenating(CGAffineTransform(translationX: -actual.minX, y: -actual.minY))
                .concatenating(CGAffineTransform(scaleX: factor, y: factor))
                .concatenating(CGAffineTransform(translationX: bounds.midX - actual.width * factor / 2,
                                                 y: bounds.midY - actual.height * factor / 2))
            let sourceRange = try await source.load(.timeRange)
            for span in clock where span.end > t0 && span.start < t1 &&
                    span.lastFrame > Double(first) && span.firstFrame < Double(end) {
                let low = max(span.start, t0)
                let high = min(span.end, t1)
                let frameLow = max(Double(first), span.frame(at: low), Double(first) + lastEnd.seconds * rate)
                let frameHigh = min(Double(end), span.frame(at: high))
                guard frameHigh > frameLow else { continue }
                func host(at frame: Double) -> Double {
                    span.start + (frame - span.firstFrame) / (span.lastFrame - span.firstFrame) * (span.end - span.start)
                }
                func media(_ frame: Double) -> CMTime {
                    sourceRange.start + seconds((host(at: frame) - t0) * mediaLast / (t1 - t0))
                }
                let a = max(lastEnd, seconds((frameLow - Double(first)) / rate))
                let b = min(duration, seconds((frameHigh - Double(first)) / rate))
                let lo = max(sourceRange.start, media(frameLow)), hi = min(sourceRange.end, media(frameHigh))
                guard b > a, hi > lo else { continue }
                let range = CMTimeRange(start: lo, end: hi)
                try target.insertTimeRange(range, of: source, at: a)
                if range.duration != b - a {
                    target.scaleTimeRange(CMTimeRange(start: a, duration: range.duration), toDuration: b - a)
                }
                spans.append(LayerSpan(first: a, end: b, track: target, transform: transform))
                lastEnd = b
            }
        }
        if lastEnd == .zero { composition.removeTrack(target) }
    }
    guard !spans.isEmpty else {
        throw CaptureError("No synchronized video covers the selected audio range.")
    }
    let boundaries = Array(Set(([CMTime.zero, duration] + spans.flatMap { [$0.first, $0.end] })
        .map { CMTimeConvertScale($0, timescale: 600_000, method: .default).value })).sorted()
    let video = AVMutableVideoComposition()
    video.renderSize = render
    video.frameDuration = CMTime(value: 1, timescale: 30)
    video.instructions = zip(boundaries, boundaries.dropFirst()).map { left, right in
        let start = CMTime(value: left, timescale: 600_000)
        let end = CMTime(value: right, timescale: 600_000)
        let instruction = AVMutableVideoCompositionInstruction()
        instruction.timeRange = CMTimeRange(start: start, end: end)
        instruction.backgroundColor = CGColor(gray: 0, alpha: 1)
        instruction.layerInstructions = spans.filter {
            $0.first <= start && $0.end > start
        }.map { item in
            let layer = AVMutableVideoCompositionLayerInstruction(assetTrack: item.track)
            layer.setTransform(item.transform, at: start)
            return layer
        }
        return instruction
    }
    guard let exporter = AVAssetExportSession(asset: composition, presetName: AVAssetExportPreset1920x1080) else {
        throw CaptureError("The system video encoder is unavailable.")
    }
    exporter.videoComposition = video
    exporter.timeRange = CMTimeRange(start: .zero, duration: duration)
    exporter.outputURL = temporary
    exporter.outputFileType = .mp4
    exporter.shouldOptimizeForNetworkUse = true
    return VideoExport(session: exporter, temporary: temporary, destination: destination)
}
