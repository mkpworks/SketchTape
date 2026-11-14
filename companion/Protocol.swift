import Foundation
import CoreMedia

let fm = FileManager.default
let hostClock = CMClockGetHostTimeClock()
func hostSeconds() -> Double { hostClock.time.seconds }

struct CaptureError: LocalizedError {
    let errorDescription: String?
    init(_ message: String) { errorDescription = message }
}
func readJSON(_ url: URL) throws -> [String: Any] {
    guard let value = try JSONSerialization.jsonObject(with: Data(contentsOf: url)) as? [String: Any] else {
        throw CaptureError("Invalid Sketch Tape metadata.")
    }
    return value
}
func writeJSON(_ value: [String: Any], _ url: URL) throws {
    try JSONSerialization.data(withJSONObject: value).write(to: url, options: .atomic)
}
func bootIdentity() -> String {
    var base = mach_timebase_info_data_t()
    mach_timebase_info(&base)
    let seconds = Double(mach_continuous_time()) * Double(base.numer) / Double(base.denom) / 1e9
    return "epoch:" + String(Int64((Date().timeIntervalSince1970 - seconds).rounded()))
}
let boot = bootIdentity()
func sameBoot(_ a: String?, _ b: String?) -> Bool {
    guard let a, let b, a.hasPrefix("epoch:"), b.hasPrefix("epoch:"),
          let left = Double(a.dropFirst(6)), let right = Double(b.dropFirst(6)) else { return false }
    return abs(left - right) <= 2
}

struct Request {
    let id, owner, command: String
    let data: [String: Any]
    init(_ data: [String: Any], file: URL) throws {
        guard data["version"] as? Int == 1,
              let id = data["id"] as? String, UUID(uuidString: id) != nil,
              file.deletingPathExtension().lastPathComponent == id,
              let owner = data["owner"] as? String, UUID(uuidString: owner) != nil,
              let command = data["command"] as? String,
              let time = data["hostTime"] as? Double, abs(hostSeconds() - time) < 30,
              sameBoot(data["boot"] as? String, boot)
        else { throw CaptureError("Expired or invalid capture request.") }
        self.id = id
        self.owner = owner
        self.command = command
        self.data = data
    }
    func session() throws -> Session {
        guard let path = data["path"] as? String, path.hasPrefix("/"),
              let id = data["session"] as? String else { throw CaptureError("Select a tape first.") }
        return try Session(url: URL(fileURLWithPath: path, isDirectory: true), id: id)
    }
}

struct ClockPoint {
    let frame: Int64
    let time: Double
    let host: Bool
    let discontinuity: Bool
    let priorEnd: Double
}
struct Session {
    let url: URL
    let id: String
    private let lease: FileHandle
    var assets: URL { url.appendingPathComponent("Media", isDirectory: true) }
    init(url: URL, id: String) throws {
        self.url = url
        self.id = id
        let fd = open(url.path, O_RDONLY | O_DIRECTORY | O_CLOEXEC)
        guard fd >= 0 else { throw CaptureError("This tape is no longer available.") }
        lease = FileHandle(fileDescriptor: fd, closeOnDealloc: true)
        guard flock(fd, LOCK_SH | LOCK_NB) == 0 else { throw CaptureError("This tape is being deleted.") }
        guard UUID(uuidString: id) != nil, try manifest()["recording"] as? String == id else {
            throw CaptureError("This tape could not be identified.")
        }
    }
    func manifest() throws -> [String: Any] { try readJSON(url.appendingPathComponent("recording.json")) }
    func clock() -> [ClockPoint] {
        guard let text = try? String(contentsOf: url.appendingPathComponent("clock.map"), encoding: .utf8) else { return [] }
        return text.split(separator: "\n").compactMap { row in
            let v = row.split(separator: " ")
            guard v.count == 5, let frame = Int64(v[0]), let ns = Double(v[1]), let prior = Double(v[4]) else { return nil }
            return ClockPoint(frame: frame, time: ns / 1e9, host: v[2] == "1",
                              discontinuity: v[3] == "1", priorEnd: prior / 1e9)
        }
    }
    func position(at time: Double) -> Int64? {
        guard let m = try? manifest(), sameBoot(m["clockBoot"] as? String, boot),
              let rate = m["rate"] as? Double, rate > 0 else { return nil }
        guard let end = m["frames"] as? Int64,
              let span = clockSpans(clock(), rate: rate, endFrame: end).last(where: {
                  $0.start <= time && $0.end > time
              }) else { return nil }
        return Int64(span.frame(at: time).rounded())
    }
    func prepareAssets() throws {
        try fm.createDirectory(at: assets, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        let info = try assets.resourceValues(forKeys: [.volumeAvailableCapacityKey])
        if let free = info.volumeAvailableCapacity, free < 1_073_741_824 {
            throw CaptureError("Video needs at least 1 GB of free disk space.")
        }
    }
    func saveAsset(_ meta: [String: Any], id: String) throws {
        var data = meta
        data["version"] = 1
        data["id"] = id
        data["session"] = self.id
        data["created"] = ISO8601DateFormatter().string(from: Date())
        try writeJSON(data, assets.appendingPathComponent(id + ".json"))
    }
}
