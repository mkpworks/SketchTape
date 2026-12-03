#include "Storage.h"
#include "Media.h"
#include "MusicalMap.h"
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#import <Foundation/Foundation.h>
#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <stdexcept>
#include <unistd.h>

namespace sketch {
namespace fs = std::filesystem;
namespace {
NSString *str(const std::string &s) {
    return [NSString stringWithUTF8String:s.c_str()] ?: @"";
}
std::string utf(NSString *s) {
    return s.UTF8String ?: "";
}
void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}
void put(FILE *f, const void *data, size_t bytes) {
    check(f && fwrite(data, 1, bytes, f) == bytes, "Recording write failed");
}
template <class T> void val(FILE *f, T x) {
    put(f, &x, sizeof(x));
}
void flush(FILE *f) {
    if (f)
        check(fflush(f) == 0, "Disk flush failed");
}
using File = std::unique_ptr<FILE, decltype(&fclose)>;
File file(const Path &p, const char *mode) {
    File f(fopen(p.c_str(), mode), fclose);
    check(bool(f), "Cannot open audio or metadata file");
    return f;
}
NSData *json(NSDictionary *d) {
    NSData *data = [NSJSONSerialization dataWithJSONObject:d options:0 error:nil];
    check(data != nil, "Invalid metadata");
    return data;
}
void event(FILE *f, NSDictionary *d) {
    NSData *b = json(d);
    put(f, b.bytes, b.length);
    put(f, "\n", 1);
}
id number(double n) {
    return std::isfinite(n) ? (id) @(n) : NSNull.null;
}
NSDictionary *manifest(const Path &p) {
    NSData *data = [NSData dataWithContentsOfFile:str((p / "recording.json").string())];
    id obj = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    check([obj isKindOfClass:NSDictionary.class], "Recording manifest missing or invalid");
    return obj;
}
struct DiskPass {
    Frame first, end;
    double locator;
    int64_t partial;
};
void header(FILE *f, const Settings &s) {
    put(f, "caff\0\1\0\0desc", 12);
    val(f, CFSwapInt64HostToBig(32));
    val(f, CFSwapInt64HostToBig(std::bit_cast<uint64_t>(s.rate)));
    put(f, "lpcm", 4);
    for (uint32_t n : {3u, 4u * (unsigned)s.channels, 1u, (unsigned)s.channels, 32u})
        val(f, CFSwapInt32HostToBig(n));
    put(f, "data", 4);
    val(f, UINT64_MAX);
    val(f, uint32_t(0));
    flush(f);
}
bool same(double a, double b) {
    return a == b || (std::isnan(a) && std::isnan(b));
}
} // namespace
void trashRecording(const Path &path) {
    // Match the capture agent's shared directory lock, including for older tapes.
    struct Handle {
        int fd;
        ~Handle() { if (fd >= 0) close(fd); }
    };
    const Handle folder{open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)};
    check(folder.fd >= 0, "Recording folder is unavailable.");
    check(flock(folder.fd, LOCK_EX | LOCK_NB) == 0, "This recording is in use by Sketch Tape Capture.");
    const Handle writer{openat(folder.fd, "active-v1.lock", O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
    if (writer.fd >= 0)
        check(flock(writer.fd, LOCK_EX | LOCK_NB) == 0, "Stop this recording in its Sketch Tape instance first.");
    else
        check(errno == ENOENT, "The recording lock is unavailable.");
    struct stat metadata{}, opened{}, current{};
    check(fstatat(folder.fd, "recording.json", &metadata, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(metadata.st_mode)
              && fstat(folder.fd, &opened) == 0 && lstat(path.c_str(), &current) == 0
              && opened.st_dev == current.st_dev && opened.st_ino == current.st_ino,
          "The recording folder has changed or is missing.");
    @autoreleasepool {
        NSError *error = nil;
        if (![[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:str(path.string())]
                                           resultingItemURL:nil error:&error])
            throw std::runtime_error("Could not move recording to Trash. " + utf(error.localizedDescription));
    }
}
void journalFlag(const Path &path, Frame frame, Timing t, int hostOffset) {
    @autoreleasepool {
        auto f = file(path / "flags.jsonl", "ab");
        event(
            f.get(), @{
                @"event" : @"flag",
                @"frame" : @(frame),
                @"blockOffset" : @(hostOffset),
                @"blockSample" : t.sample == INT64_MIN ? (id)NSNull.null : @(t.sample),
                @"beat" : number(t.beat),
                @"bpm" : number(t.bpm),
                @"cycle" : @(t.cycle),
                @"playing" : @(t.playing),
                @"meter" : @[ @(t.numerator), @(t.denominator) ],
                @"locators" : @[ number(t.left), number(t.right) ]
            });
        flush(f.get());
    }
}
std::string uuid() {
    @autoreleasepool {
        return utf(NSUUID.UUID.UUIDString);
    }
}
Storage::Storage(const Path &path, const Settings &s) : folder(path), spec(s), id(uuid()) {
    @autoreleasepool {
        created = utf([NSISO8601DateFormatter stringFromDate:NSDate.date
                                                    timeZone:[NSTimeZone timeZoneForSecondsFromGMT:0]
                                               formatOptions:NSISO8601DateFormatWithInternetDateTime]);
        zone = utf(NSTimeZone.localTimeZone.name);
        clockBoot = bootIdentifier();
        utcOffsetSeconds = int(NSTimeZone.localTimeZone.secondsFromGMT);
        auto active = file(path / "active-v1.lock", "a+b");
        check(flock(fileno(active.get()), LOCK_EX | LOCK_NB) == 0, "Recording lock unavailable");
        auto a = file(path / "audio.caf", "wb"), j = file(path / "timing.jsonl", "wb"),
             p = file(path / "passes.idx", "wb"), m = file(path / "music.map", "wb"),
             c = file(path / "clock.map", "wb");
        header(a.get(), s);
        audio = a.get();
        journal = j.get();
        passes = p.get();
        music = m.get();
        clock = c.get();
        checkpoint(false);
        a.release();
        j.release();
        p.release();
        m.release();
        c.release();
        lease = active.release();
    }
}
Storage::~Storage() {
    for (FILE *f : peakFiles)
        if (f)
            fclose(f);
    for (FILE *f : {audio, journal, passes, music, clock, lease})
        if (f)
            fclose(f);
}
void Storage::beginPass(Frame pos, bool partial, double left) {
    inPass = true;
    passStart = pos;
    startPartial = partial;
    locator = left;
    event(
        journal,
        @{@"event" : @"pass-start",
          @"frame" : @(pos),
          @"locator" : number(left),
          @"partial" : @(partial)});
}
void Storage::closePass(Frame pos, bool partial) {
    if (inPass && pos > passStart) {
        DiskPass p{passStart, pos, locator, partial || startPartial};
        val(passes, p);
        event(
            journal, @{
                @"event" : @"pass-end",
                @"frame" : @(pos),
                @"first" : @(passStart),
                @"partial" : @(bool(p.partial))
            });
    }
    inPass = false;
}
void Storage::addPeak(Peak peak, int level) {
    if (!peakFiles[level])
        peakFiles[level] = file(folder / ("waveform." + std::to_string(level)), "wb").release();
    val(peakFiles[level], peak);
    if (((frames / 256) >> level) % 2 == 1) {
        peakBins[level] = peak;
        return;
    }
    auto prev = peakBins[level];
    addPeak({std::min(prev.low, peak.low), std::max(prev.high, peak.high)}, level + 1);
}
void Storage::append(const float *input, int count, Timing t, bool gap) {
    @autoreleasepool {
        const auto step = t.bpm / (60 * spec.rate);
        const bool cycleContext = t.playing && t.cycle && t.right > t.left && std::isfinite(t.beat);
        const bool cycling = cycleContext && step > 0 && std::isfinite(step);
        double expected = previous.beat;
        if (previous.playing) expected += previousCount * previous.bpm / (60 * spec.rate);
        bool jumped = previousCount && t.sample != INT64_MIN && previous.sample != INT64_MIN &&
                      t.sample != previous.sample + previousCount;
        // The AU may cross a locator inside the previous buffer. Preserve the pass
        // already opened there when the next position agrees with the wrapped beat.
        bool predictedWrap = cycling && previous.cycle && expected >= t.right - step * 0.5 &&
                             std::abs(t.left + std::fmod(std::max(0., expected - t.right), t.right - t.left) -
                                      t.beat) <= step * 1.1;
        bool wrapped =
            cycling && previous.cycle && previous.beat > t.beat && std::abs(t.beat - t.left) <= step * 0.6;
        bool changed =
            ((t.sample == INT64_MIN) != (previous.sample == INT64_MIN)) || gap || !previousCount || jumped ||
            t.playing != previous.playing || t.cycle != previous.cycle || !same(t.left, previous.left) ||
            !same(t.right, previous.right) || !same(t.timecodeOrigin, previous.timecodeOrigin) ||
            !same(t.bpm, previous.bpm) || !same(t.bar, previous.bar) || t.numerator != previous.numerator ||
            t.denominator != previous.denominator || (std::isfinite(expected) != std::isfinite(t.beat)) ||
            (std::abs(expected - t.beat) > std::abs(step) * 1.1);
        if (count > 0 && (!previousCount || !same(t.bpm, previous.bpm) || t.numerator != previous.numerator ||
                          t.denominator != previous.denominator || t.playing != previous.playing)) {
            check(fprintf(music, "%lld %.17g %d %d %d\n", (long long)frames,
                          std::isfinite(t.bpm) ? t.bpm : 0., t.numerator, t.denominator, t.playing) > 0,
                  "Musical map write failed");
            flush(music);
        }
        const bool clockJump = t.hostClock && previousClockEnd &&
                               std::abs(double(t.clockNs) - double(previousClockEnd)) > 20e6;
        if (count > 0 && t.clockNs && (lastClockFrame < 0 || gap || t.hostClock != previous.hostClock ||
                                      frames - lastClockFrame >= spec.rate || clockJump)) {
            // The prior block end bounds the unmapped pause. Host timestamps are Mach uptime nanoseconds.
            check(fprintf(clock, "%lld %llu %d %d %llu %llu\n", (long long)frames,
                          (unsigned long long)t.clockNs, t.hostClock,
                          gap || clockJump || t.hostClock != previous.hostClock || lastClockFrame < 0,
                          (unsigned long long)previousClockEnd, (unsigned long long)t.wallNs) > 0,
                  "Clock map write failed");
            flush(clock);
            lastClockFrame = frames;
        }
        if (count > 0 && t.clockNs)
            previousClockEnd = t.clockNs + uint64_t(std::llround(count * 1e9 / spec.rate));
        if (changed) {
            event(
                journal, @{
                    @"event" : gap ? @"discontinuity" : @"timing",
                    @"frame" : @(frames),
                    @"sample" : t.sample == INT64_MIN ? NSNull.null : @(t.sample),
                    @"beat" : number(t.beat),
                    @"bpm" : number(t.bpm),
                    @"bar" : number(t.bar),
                    @"timecodeOrigin" : number(t.timecodeOrigin),
                    @"meter" : @[ @(t.numerator), @(t.denominator) ],
                    @"playing" : @(t.playing),
                    @"cycle" : @(t.cycle),
                    @"locators" : @[ number(t.left), number(t.right) ]
                });
        }
        bool observedWrap = cycleContext && !cycling && previous.cycle && t.beat < previous.beat;
        bool beatJump = cycling && previous.playing && std::isfinite(expected) &&
                        std::abs(t.beat - expected) > step * 1.1 && !predictedWrap && !wrapped;
        if (inPass &&
            (!cycleContext || gap || beatJump || (jumped && !wrapped && !predictedWrap && !observedWrap) ||
             !same(t.left, previous.left) || !same(t.right, previous.right)))
            closePass(frames, true);
        if (inPass && wrapped && !predictedWrap && passStart != frames)
            closePass(frames, false);
        if (cycleContext && !cycling && count > 0) {
            if (inPass && observedWrap)
                closePass(frames, false);
            if (!inPass && t.beat >= t.left && t.beat < t.right)
                beginPass(frames, std::abs(t.beat - t.left) > 1e-8, t.left);
        }
        if (cycling && count > 0) {
            int cursor = 0;
            double beat = t.beat;
            if (beat < t.left) {
                cursor = (int)std::min<double>(count, std::round((t.left - beat) / step));
                beat = t.left;
            }
            while (cursor < count && beat <= t.right + step) {
                if (!inPass)
                    beginPass(frames + cursor, std::abs(beat - t.left) > step * 0.6, t.left);
                int distance = (int)std::clamp(std::round((t.right - beat) / step), 1., double(INT32_MAX));
                if (distance > count - cursor)
                    break;
                cursor += distance;
                closePass(frames + cursor, false);
                beat = t.left;
            }
        }
        put(audio, input, size_t(count) * spec.channels * sizeof(float));
        for (int i = 0; i < count; ++i) {
            for (int c = 0; c < spec.channels; ++c) {
                float v = input[i * spec.channels + c];
                pendingPeak.low = std::min(pendingPeak.low, v);
                pendingPeak.high = std::max(pendingPeak.high, v);
            }
            if (++frames % 256 == 0) {
                addPeak(pendingPeak, 0);
                pendingPeak = {};
            }
        }
        previous = t;
        previousCount = count;
    }
}
void Storage::checkpoint(bool finished, const std::string &reason) {
    @autoreleasepool {
        if (finished) {
            closePass(frames, true);
            event(
                journal, @{
                    @"event" : reason.empty() ? @"stop" : @"error",
                    @"detail" : str(reason),
                    @"frame" : @(frames)
                });
        }
        flush(audio);
        flush(journal);
        flush(passes);
        flush(music);
        flush(clock);
        for (auto *f : peakFiles)
            flush(f);
        NSDictionary *d = @{
            @"version" : @1,
            @"recording" : str(id),
            @"instance" : str(spec.instanceId),
            @"session" : str(spec.sessionId),
            @"projectId" : str(spec.projectId),
            @"sampleFormat" : @"float32",
            @"sourceApplication" : @"Audio Unit host",
            @"label" : str(spec.label),
            @"sessionLabel" : str(spec.sessionLabel),
            @"createdUTC" : str(created),
            @"updatedUTC" : [NSISO8601DateFormatter stringFromDate:NSDate.date timeZone:[NSTimeZone timeZoneForSecondsFromGMT:0] formatOptions:NSISO8601DateFormatWithInternetDateTime],
            @"finalizedUTC" : finished ? [NSISO8601DateFormatter stringFromDate:NSDate.date timeZone:[NSTimeZone timeZoneForSecondsFromGMT:0] formatOptions:NSISO8601DateFormatWithInternetDateTime] : @"",
            @"originalMediaPath" : @"audio.caf",
            @"timezone" : str(zone),
            @"utcOffsetSeconds" : @(utcOffsetSeconds),
            @"rate" : @(spec.rate),
            @"clockBoot" : str(clockBoot),
            @"fallbackTempo" : @(spec.fallbackTempo),
            @"fallbackNumerator" : @(spec.fallbackNumerator),
            @"fallbackDenominator" : @(spec.fallbackDenominator),
            @"channels" : @(spec.channels),
            @"frames" : @(frames),
            @"final" : @(finished),
            @"openPass" : @(inPass ? passStart : -1),
            @"locator" : number(locator),
            @"partial" : @(startPartial),
            @"error" : str(reason)
        };
        check([json(d) writeToFile:str((folder / "recording.json").string()) atomically:YES],
              "Recording checkpoint failed");
    }
}
Info inspect(const Path &p) {
    @autoreleasepool {
        auto d = manifest(p);
        Info i{[d[@"frames"] longLongValue], [d[@"rate"] doubleValue], [d[@"channels"] intValue],
               utf(d[@"recording"]), utf(d[@"sessionLabel"]), utf(d[@"label"]), utf(d[@"createdUTC"]),
               utf(d[@"clockBoot"])};
        const auto tempo = [d[@"fallbackTempo"] doubleValue];
        const auto n = [d[@"fallbackNumerator"] intValue], den = [d[@"fallbackDenominator"] intValue];
        if (tempo >= 1 && tempo <= 1000) i.fallbackTempo = tempo;
        if (n >= 1 && n <= 128) i.fallbackNumerator = n;
        if (den >= 1 && den <= 128) i.fallbackDenominator = den;
        check(i.channels >= 1 && i.channels <= 2 && i.rate > 0 && i.frames >= 0, "Invalid recording format");
        MediaReader reader(p, i);
        i.frames = reader.frames();
        return i;
    }
}
int readSamples(const Path &p, const Info &i, Frame first, int n, float *out) {
    MediaReader reader(p, i);
    return reader.read(first, n, out);
}
Passage passage(const Path &p, Frame pin, bool active) {
    @autoreleasepool {
        auto d = manifest(p);
        const Frame limit = inspect(p).frames;
        auto f = file(p / "passes.idx", "rb");
        fseeko(f.get(), 0, SEEK_END);
        Frame lo = 0, hi = ftello(f.get()) / sizeof(DiskPass);
        while (lo < hi) {
            auto mid = (lo + hi) / 2;
            DiskPass item{};
            fseeko(f.get(), mid * sizeof(item), SEEK_SET);
            check(fread(&item, sizeof(item), 1, f.get()) == 1, "Pass index read failed");
            if (pin < item.first)
                hi = mid;
            else if (pin >= item.end)
                lo = mid + 1;
            else if (item.end <= limit)
                return {{item.first, item.end}, item.locator, true, false, bool(item.partial)};
            else
                break;
        }
        Frame start = [d[@"openPass"] longLongValue];
        if (start >= 0 && pin >= start && pin < limit)
            return {{start, limit}, [d[@"locator"] doubleValue], true, active, true};
        return {{pin, pin}, NAN, false, active && pin >= limit, false};
    }
}
bool crossesLoopBoundary(const Path &path, Range selection) {
    if (selection.end <= selection.first)
        return false;
    @autoreleasepool {
        const auto d = manifest(path);
        const auto limit = inspect(path).frames;
        auto f = file(path / "passes.idx", "rb");
        check(fseeko(f.get(), 0, SEEK_END) == 0, "Cannot seek loop pass index");
        Frame low = 0, high = ftello(f.get()) / sizeof(DiskPass);
        // Find the first pass that overlaps the selection. One pass suffices: if
        // the selection continues beyond it, it necessarily crosses its boundary.
        while (low < high) {
            const auto middle = low + (high - low) / 2;
            DiskPass pass{};
            check(fseeko(f.get(), middle * sizeof(pass), SEEK_SET) == 0 &&
                      fread(&pass, sizeof(pass), 1, f.get()) == 1, "Cannot read loop pass index");
            if (pass.end <= selection.first) {
                low = middle + 1;
            } else if (pass.first >= selection.end) {
                high = middle;
            } else {
                if (pass.end <= limit)
                    return (pass.first > selection.first && pass.first < selection.end) ||
                           (pass.end > selection.first && pass.end < selection.end);
                break;
            }
        }
        const auto openStart = [d[@"openPass"] longLongValue];
        return openStart >= 0 && openStart <= limit && openStart > selection.first && openStart < selection.end;
    }
}
namespace {
Path markerMetadata(const Path &path) {
    return path / "marker-names.json";
}
NSMutableDictionary *markerNames(const Path &path) {
    auto filename = str(markerMetadata(path).string());
    if (![[NSFileManager defaultManager] fileExistsAtPath:filename])
        return [NSMutableDictionary dictionary];
    auto data = [NSData dataWithContentsOfFile:filename];
    id names = data ? [NSJSONSerialization JSONObjectWithData:data options:NSJSONReadingMutableContainers error:nil] : nil;
    check([names isKindOfClass:NSDictionary.class], "Marker names could not be read");
    return names;
}
template <class Visit> void visitMarkers(const Path &path, Visit visit) {
    std::ifstream index(path / "flags.idx", std::ios::binary | std::ios::ate);
    if (!index)
        return;
    auto names = markerNames(path);
    const bool hasMetadata = names.count > 0;
    std::array<Frame, 256> frames;
    for (size_t end = size_t(index.tellg()) / sizeof(Frame); end > 0;) {
        const auto count = std::min(end, frames.size());
        const auto first = end - count;
        index.seekg(first * sizeof(Frame));
        if (!index.read(reinterpret_cast<char *>(frames.data()), count * sizeof(Frame)))
            return;
        for (; end > first; --end) {
            // A null entry hides the original ordinal without renumbering or rewriting the live index.
            id name = hasMetadata ? names[str(std::to_string(end))] : nil;
            if (name != NSNull.null && !visit(end, frames[end - first - 1], name))
                return;
        }
    }
}
}
bool hasMarker(const Path &path, Frame frame) {
    const auto all = namedMarkers(path, 0, SIZE_MAX);
    return std::any_of(all.begin(), all.end(), [=](const Marker &m) { return m.frame == frame; });
}
bool saveMarker(const Path &path, Frame frame) {
    const auto info = inspect(path);
    if (frame < 0 || frame > info.frames)
        throw std::runtime_error("Marker is outside the recorded tape");
    if (hasMarker(path, frame))
        return false;
    // Preview markers are exact tape positions, without inventing live host timing.
    journalFlag(path, frame, Timing{}, 0);
    auto index = file(path / "flags.idx", "ab");
    val(index.get(), frame);
    flush(index.get());
    return true;
}
std::vector<Frame> marks(const Path &path, size_t skip, size_t count) {
    std::vector<Frame> result;
    for (auto &marker : namedMarkers(path, skip, count)) result.push_back(marker.frame);
    return result;
}
std::vector<Marker> legacyMarkers(const Path &path, size_t skip, size_t count) {
    @autoreleasepool {
        std::vector<Marker> result;
        if (count > 0)
            visitMarkers(path, [&](size_t ordinal, Frame frame, id name) {
                if (skip > 0)
                    --skip;
                else
                    result.push_back({ordinal, frame, [name isKindOfClass:NSString.class] ? utf(name)
                                                                                        : std::to_string(ordinal)});
                return result.size() < count;
            });
        return result;
    }
}
std::vector<Peak> peaks(const Path &p, Range r, int pixels) {
    if (pixels <= 0 || r.end <= r.first)
        return {};
    const Frame stride = std::max<Frame>(1, (r.end - r.first) / pixels);
    if (stride < 128) {
        // At fine zoom the 256-frame overview bins would leave gaps between samples.
        auto info = inspect(p);
        MediaReader reader(p, info);
        std::vector<Peak> result(pixels);
        std::array<float, 4096> buffer;
        for (Frame pos = r.first; pos < r.end;) {
            int n = reader.read(pos, int(std::min<Frame>(2048, r.end - pos)), buffer.data());
            if (n == 0)
                break;
            for (int i = 0; i < n; ++i) {
                auto &peak = result[(pos + i - r.first) * pixels / (r.end - r.first)];
                for (int c = 0; c < info.channels; ++c) {
                    float v = buffer[i * info.channels + c];
                    peak.low = std::min(peak.low, v);
                    peak.high = std::max(peak.high, v);
                }
            }
            pos += n;
        }
        return result;
    }
    int level = 0;
    Frame unit = 256;
    while (unit <= stride / 2) {
        ++level;
        unit *= 2;
    }
    std::vector<Peak> result(pixels);
    std::ifstream f(p / ("waveform." + std::to_string(level)), std::ios::binary);
    f.seekg((r.first / unit) * sizeof(Peak));
    Peak v;
    for (Frame j = r.first / unit; j * unit < r.end && f.read((char *)&v, sizeof(v)); ++j) {
        int x = std::clamp<int>((j * unit - r.first) * pixels / (r.end - r.first), 0, pixels - 1);
        result[x].low = std::min(result[x].low, v.low);
        result[x].high = std::max(result[x].high, v.high);
    }
    return result;
}
std::string lastJournalEvent(const Path &p) {
    std::ifstream f(p / "timing.jsonl");
    std::string line, last;
    while (std::getline(f, line) && !f.eof()) {
        @autoreleasepool {
            id o = [NSJSONSerialization JSONObjectWithData:[str(line) dataUsingEncoding:NSUTF8StringEncoding]
                                                   options:0
                                                     error:nil];
            if ([o isKindOfClass:NSDictionary.class])
                last = utf(o[@"event"]);
        }
    }
    return last;
}
Frame exportWave(const Path &p, Range r, const Path &dest, double timecodeOrigin) {
    auto info = inspect(p);
    check(r.first >= 0 && r.end > r.first && r.end <= info.frames, "Select a committed audio range");
    check(std::isfinite(timecodeOrigin) && timecodeOrigin >= 0 && timecodeOrigin < 86400,
          "Set the Logic timeline start timecode between 00:00:00 and 23:59:59.999");
    const auto recordedOrigin = recordedTimecodeOrigin(p, r.first);
    if (std::isfinite(recordedOrigin) && recordedOrigin >= 0 && recordedOrigin < 86400)
        timecodeOrigin = recordedOrigin;
    const auto position = projectFrames(p, info.rate, {r.first}).front();
    Frame reference = INT64_MIN;
    if (position != INT64_MIN) {
        long double samples = position + std::round(static_cast<long double>(timecodeOrigin) * info.rate);
        if (samples >= 0 && samples < static_cast<long double>(INT64_MAX))
            reference = static_cast<Frame>(samples);
    }
    const uint64_t metadataBytes = reference == INT64_MIN ? 0 : 610; // bext header and 602-byte payload
    const uint64_t bytes = (r.end - r.first) * 4 * info.channels;
    fs::create_directories(dest.parent_path());
    check(fs::space(dest.parent_path()).available > bytes + metadataBytes + (512ull << 20),
          "Insufficient export space");
    Path temp = dest.string() + "." + uuid() + ".part";
    try {
        auto f = file(temp, "wb");
        bool large = bytes + 36 + metadataBytes > UINT32_MAX;
        put(f.get(), large ? "RF64" : "RIFF", 4);
        val(f.get(), large ? UINT32_MAX : uint32_t(bytes + 36 + metadataBytes));
        put(f.get(), "WAVE", 4);
        if (large) {
            put(f.get(), "ds64", 4);
            val(f.get(), uint32_t(28));
            val(f.get(), bytes + 72 + metadataBytes);
            val(f.get(), bytes);
            val(f.get(), uint64_t(r.end - r.first));
            val(f.get(), uint32_t(0));
        }
        put(f.get(), "fmt ", 4);
        val(f.get(), uint32_t(16));
        val(f.get(), uint16_t(3));
        val(f.get(), uint16_t(info.channels));
        val(f.get(), uint32_t(info.rate));
        val(f.get(), uint32_t(info.rate) * 4 * info.channels);
        val(f.get(), uint16_t(4 * info.channels));
        val(f.get(), uint16_t(32));
        if (reference != INT64_MIN) {
            std::array<char, 602> bext{};
            const std::string description = "Sketch Tape - original Logic timeline position";
            const std::string originator = "MKP Works / Sketch Tape";
            std::copy(description.begin(), description.end(), bext.begin());
            std::copy(originator.begin(), originator.end(), bext.begin() + 256);
            auto referenceId = uuid();
            referenceId.erase(std::remove(referenceId.begin(), referenceId.end(), '-'), referenceId.end());
            std::copy_n(referenceId.data(), std::min<size_t>(32, referenceId.size()), bext.data() + 288);
            // BWF version 0 leaves the UMID/loudness/reserved area zero-filled.
            std::memcpy(bext.data() + 338, &reference, sizeof(reference));
            @autoreleasepool {
                auto d = manifest(p);
                auto created = utf(d[@"createdUTC"]);
                if (created.size() >= 19) {
                    std::copy_n(created.data(), 10, bext.data() + 320);
                    std::copy_n(created.data() + 11, 8, bext.data() + 330);
                }
            }
            put(f.get(), "bext", 4);
            val(f.get(), uint32_t(bext.size()));
            put(f.get(), bext.data(), bext.size());
        }
        put(f.get(), "data", 4);
        val(f.get(), large ? UINT32_MAX : uint32_t(bytes));
        MediaReader reader(p, info);
        std::array<float, 16384> buffer;
        for (Frame pos = r.first; pos < r.end;) {
            auto n = reader.read(pos, int(std::min<Frame>(8192, r.end - pos)), buffer.data());
            check(n > 0, "Export read failed");
            put(f.get(), buffer.data(), size_t(n) * 4 * info.channels);
            pos += n;
        }
        flush(f.get());
        f.reset();
        fs::rename(temp, dest);
        return reference;
    } catch (...) {
        std::error_code ec;
        fs::remove(temp, ec);
        throw;
    }
}
} // namespace sketch
