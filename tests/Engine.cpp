#include "Preview.h"
#include "Storage.h"
#include "MarkerEdits.h"
#include "VideoClock.h"
#include <AudioToolbox/AudioToolbox.h>
#include <fstream>
#include <iostream>
#include <mach/mach.h>
#include <numeric>
#include <unistd.h>
using namespace sketch;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
void require(bool x, const char *message) {
    if (!x)
        throw std::runtime_error(message);
}
struct Temp {
    Path root = fs::temp_directory_path() / ("SketchTapeTest-" + uuid());
    Temp() {
        fs::create_directories(root);
    }
    ~Temp() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};
Settings spec(const Temp &temp) {
    Settings s;
    s.root = temp.root;
    s.sessionId = uuid();
    s.instanceId = uuid();
    s.label = "Blue/Bass";
    return s;
}
void appleRead(const Path &p, Frame frames, int channels, Frame offset, float expected) {
    auto path = p.string();
    CFURLRef url =
        CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8 *)path.data(), path.size(), false);
    AudioFileID f{};
    auto status = AudioFileOpenURL(url, kAudioFileReadPermission, 0, &f);
    CFRelease(url);
    require(status == 0, "Core Audio rejected file");
    UInt64 packets = 0;
    UInt32 size = sizeof(packets);
    require(AudioFileGetProperty(f, kAudioFilePropertyAudioDataPacketCount, &size, &packets) == 0 &&
                packets == uint64_t(frames),
            "Core Audio frame count mismatch");
    UInt32 count = 1, bytes = 4 * channels;
    float v[2];
    require(AudioFileReadPacketData(f, false, &bytes, nullptr, offset, &count, v) == 0 && count == 1 &&
                v[0] == expected,
            "Core Audio seek/sample mismatch");
    AudioFileClose(f);
}
struct WaveLayout {
    uint64_t reference = UINT64_MAX, dataOffset = 0;
};
WaveLayout waveLayout(const Path &path) {
    std::ifstream file(path, std::ios::binary);
    char id[4];
    uint32_t size;
    file.read(id, 4);
    const bool rf64 = std::string(id, 4) == "RF64";
    file.read(reinterpret_cast<char *>(&size), 4);
    require(rf64 ? size == UINT32_MAX : size == fs::file_size(path) - 8, "RIFF length");
    file.read(id, 4);
    require(std::string(id, 4) == "WAVE", "WAVE type");
    WaveLayout result;
    while (file.read(id, 4) && file.read(reinterpret_cast<char *>(&size), 4)) {
        auto payload = file.tellg();
        auto chunk = std::string(id, 4);
        if (chunk == "data") {
            result.dataOffset = uint64_t(payload);
            return result;
        }
        if (chunk == "bext") {
            require(size == 602, "BWF fixed payload");
            file.seekg(payload + std::streamoff(338));
            file.read(reinterpret_cast<char *>(&result.reference), 8);
        }
        if (chunk == "ds64") {
            uint64_t riffSize = 0;
            file.read(reinterpret_cast<char *>(&riffSize), 8);
            require(riffSize == fs::file_size(path) - 8, "RF64 64-bit RIFF length");
        }
        file.seekg(payload + std::streamoff(size) + std::streamoff(size & 1));
    }
    throw std::runtime_error("WAV data chunk missing");
}
void capture() {
    Temp tmp;
    Recorder rec;
    auto s = spec(tmp);
    s.follow = true;
    s.rate = 1000;
    s.cap = 2199;
    require(rec.start(s), "arm");
    std::array<float, 128> left, right;
    const float *in[] = {left.data(), right.data()};
    Timing t;
    t.bpm = 60;
    t.left = 4;
    t.right = 5;
    t.cycle = true;
    t.numerator = 4;
    t.denominator = 4;
    t.bar = 4;
    rec.process(in, 2, 0, t, false);
    left.fill(0);
    right.fill(0);
    rec.process(in, 2, 128, t, false);
    require(rec.elapsed() == 0 && rec.status() == Status::waiting, "follow wait");
    t.playing = true;
    rec.process(in, 2, 128, t, true);
    require(rec.elapsed() == 0, "offline exclusion");
    int sent = 0;
    while (sent < 2304) {
        t.sample = 4000 + sent % 1000;
        t.beat = 4 + (sent % 1000) / 1000.;
        for (int i = 0; i < 128; ++i) {
            left[i] = (sent + i) % 1000 == 37 ? .5f : 0.f;
            right[i] = float(sent + i);
        }
        rec.process(in, 2, 128, t, false);
        sent += 128;
        if (sent == 1280) {
            require(rec.mark() && !rec.mark(), "duplicate live marker rejected");
        }
    }
    rec.stop();
    require(rec.status() == Status::stopped && rec.elapsed() == 2199 && !rec.capturing(), "cap disarm");
    rec.process(in, 2, 128, t, false);
    auto p = rec.folder();
    auto info = inspect(p);
    require(info.frames == 2199, "exact cap");
    auto flags = marks(p);
    require(flags.size() == 1 && flags.front() == 1279, "mark offset");
    auto pass = passage(p, 1279, false);
    require(pass.cycle && !pass.partial && pass.range.first == 1000 && pass.range.end == 2000,
            "in-block cycle mapping");
    auto partial = passage(p, 2070, false);
    require(partial.partial && partial.range.end == 2199, "partial pass");
    require(!crossesLoopBoundary(p, {1000, 2000}), "one full loop fits exactly");
    require(!crossesLoopBoundary(p, {1023, 1100}), "portion within one loop fits");
    require(!crossesLoopBoundary(p, {2000, 2199}), "partial final pass fits");
    require(crossesLoopBoundary(p, {999, 1001}), "one-sample overlap crosses loop boundary");
    require(crossesLoopBoundary(p, {1000, 2001}), "selection crossing next loop is blocked");
    require(crossesLoopBoundary(p, {0, 2199}), "multiple complete passes cannot insert as one region");
    require(!crossesLoopBoundary(p, {999, 1000}), "ending exactly at loop boundary fits");
    require(!crossesLoopBoundary(p, {1000, 1001}), "starting exactly at loop boundary fits");

    std::vector<float> data(info.frames * 2);
    readSamples(p, info, 0, int(info.frames), data.data());
    for (int i = 0; i < info.frames; ++i)
        require(data[i * 2] == (i % 1000 == 37 ? .5f : 0.f) && data[i * 2 + 1] == i, "sample preservation");
    auto wav = p / "Pass.wav";
    exportWave(p, pass.range, wav);
    require(waveLayout(wav).reference == 3604000, "cycle pass retains its original Logic position");
    auto partialWave = p / "Partial.wav";
    exportWave(p, {1023, 1100}, partialWave, 0);
    require(waveLayout(partialWave).reference == 4023, "partial selection preserves its sample offset");
    appleRead(partialWave, 77, 2, 14, .5f);
    appleRead(wav, 1000, 2, 0, 0.f);
    appleRead(wav, 1000, 2, 37, .5f);
    appleRead(p / "audio.caf", 2199, 2, 2037, .5f);
    require(lastJournalEvent(p) == "stop", "final journal");
    {
        std::ofstream f(p / "timing.jsonl", std::ios::app);
        f << "{\"event\":\"bad";
    }
    require(lastJournalEvent(p) == "stop", "torn journal");
    require(peaks(p, {0, 2199}, 40).size() == 40, "peak overview");
    std::vector<Frame> offsets{0, 831, 999, 1000, 1023, 1024, 1279, 1999, 2000, 2198};
    auto project = projectFrames(p, info.rate, offsets);
    for (size_t j = 0; j < offsets.size(); ++j)
        require(project[j] == 4000 + offsets[j] % 1000, "Logic timeline lost a cycle boundary");
    auto measure = nearestMeasures(p, info.rate, info.frames, {1050}).front();
    require(measure.frame == 1000 && measure.approximateNumber == 2, "measure snaps within the cycle pass");
    Preview player;
    player.loop = false;
    player.play(p, info, {1000, 2000});
    std::vector<float> heard;
    for (int i = 0; i < 200 && player.playing; ++i) {
        float l[64]{}, r[64]{};
        float *out[] = {l, r};
        player.mix(out, 2, 64);
        for (float v : r)
            if (v)
                heard.push_back(v);
        std::this_thread::sleep_for(1ms);
    }
    require(heard.size() == 1000 && heard.front() == 1000 && heard.back() == 1999, "one-shot preview");
    player.stop();
    player.loop = true;
    player.play(p, info, {1100, 1113}, 1110);
    std::this_thread::sleep_for(10ms);
    Frame expected = 1110;
    int blocks = 0;
    for (int attempt = 0; attempt < 80 && blocks < 40; ++attempt) {
        float l[67]{}, r[67]{};
        float *out[]{l, r};
        player.mix(out, 2, 67);
        if (blocks == 0 && r[0] == 0) {
            std::this_thread::sleep_for(1ms);
            continue;
        }
        ++blocks;
        for (float value : r) {
            require(value == expected, "looped samples after seek");
            if (++expected == 1113)
                expected = 1100;
        }
    }
    require(blocks == 40, "looped audio started");
    player.paused = true;
    float l[64]{}, r[64]{};
    float *out[]{l, r};
    player.mix(out, 2, 64);
    require(player.position == expected && r[0] == 0, "pause holds cursor");
    player.paused = false;
    player.loop = false;
    player.mix(out, 2, 64);
    for (int j = 0; j < 64; ++j)
        require(r[j] == (expected + j < 1113 ? expected + j : 0), "disable loop ends on boundary");
    require(!player.playing, "one pass complete");
    player.stop();

    require(saveMarker(p, 600) && saveMarker(p, 800), "add preview markers");
    renameMarker(p, 1, "First pass");
    renameMarker(p, 3, "Later take");
    deleteMarker(p, 2);
    const auto remaining = namedMarkers(p);
    require(remaining.size() == 2 && remaining[0].id == 3 && remaining[0].name == "Later take" &&
                remaining[1].id == 1 && remaining[1].name == "First pass",
            "deleting a marker preserves the other IDs and names");
    require(marks(p) == std::vector<Frame>{800, 1279} && namedMarkers(p, 1, 1).front().id == 1,
            "deleted marker is excluded from the overview and pagination");
    require(saveMarker(p, 600) && namedMarkers(p, 0, 1).front().id == 4,
            "a deleted position accepts a new marker with its own ID");

    std::cout << "PASS stereo preservation, Follow Play, flags, non-block cycle wraps, partial pass, exact "
                 "cap, leading silence, preview, Core Audio readback, torn journal\n";
}
void snapshot() {
    Temp tmp;
    auto s = spec(tmp);
    s.channels = 1;
    s.follow = true;
    Recorder r;
    require(r.start(s), "start");
    float samples[256]{};
    const float *in[] = {samples};
    Timing t;
    t.playing = true;
    t.sample = 0;
    r.process(in, 1, 256, t, false);
    for (int i = 0; i < 1000 && r.committed() == 0; ++i)
        std::this_thread::sleep_for(1ms);
    require(r.committed() == 256, "live checkpoint");
    exportWave(r.folder(), {0, 256}, r.folder() / "early.wav", 0);
    require(waveLayout(r.folder() / "early.wav").reference == 0, "zero is a valid recorded timestamp");
    appleRead(r.folder() / "early.wav", 256, 1, 255, 0);
    bool rejected = false;
    try {
        exportWave(r.folder(), {0, 257}, r.folder() / "bad.wav");
    } catch (...) {
        rejected = true;
    }
    require(rejected, "unwritten range rejected");
    t.playing = false;
    r.process(in, 1, 256, t, false);
    t.playing = true;
    t.sample = 512;
    r.process(in, 1, 256, t, false);
    r.stop();
    require(inspect(r.folder()).frames == 512, "follow logical continuity");
    std::ifstream f(r.folder() / "timing.jsonl");
    std::string text((std::istreambuf_iterator<char>(f)), {});
    require(text.find("discontinuity", text.find("discontinuity") + 1) != std::string::npos, "gap persisted");
    require(r.start(s), "checkpoint fault test");
    r.process(in, 1, 256, t, false);
    for (int i = 0; i < 1000 && r.committed() != 256; ++i)
        std::this_thread::sleep_for(1ms);
    require(r.committed() == 256, "committed prefix before fault");
    auto checkpoint = r.folder() / "recording.json";
    auto backup = r.folder() / "last-good.json";
    fs::rename(checkpoint, backup);
    fs::create_directory(checkpoint);
    r.process(in, 1, 256, t, false);
    for (int i = 0; i < 1500 && r.busy(); ++i)
        std::this_thread::sleep_for(1ms);
    r.stop();
    require(r.status() == Status::error && !r.capturing(), "mid-capture checkpoint error");
    fs::remove(checkpoint);
    fs::rename(backup, checkpoint);
    require(inspect(r.folder()).frames == 256, "last checkpoint remains readable");
    s.reserve = UINT64_MAX;
    require(!r.start(s) && r.status() == Status::error, "reserve enforced");
    s.reserve = 0;
    s.root = r.folder() / "audio.caf";
    require(!r.start(s) && r.status() == Status::error, "disk failure");
    s.root = tmp.root;
    require(r.start(s), "overrun start");
    for (int i = 0; i < 200000 && r.capturing(); ++i)
        r.process(in, 1, 1, t, false);
    r.stop();
    require(r.error().find("overrun") != std::string::npos && inspect(r.folder()).frames == r.elapsed(),
            "bounded queue overrun preserves prefix");
    std::cout << "PASS committed snapshot, gap, reserve, disk failure, queue overrun\n";
}
uint64_t rss() {
    mach_task_basic_info_data_t i{};
    mach_msg_type_number_t n = MACH_TASK_BASIC_INFO_COUNT;
    task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&i, &n);
    return i.resident_size;
}
void longWrite() {
    Temp tmp;
    auto s = spec(tmp);
    constexpr int n = 8192;
    std::array<float, n * 2> block{};
    block[0] = .375f;
    Frame target = (1ll << 29) + n;
    uint64_t base = rss(), maximum = base;
    {
        Storage disk(tmp.root, s);
        Timing t;
        t.playing = true;
        for (Frame pos = 0; pos < target; pos += n) {
            t.sample = pos;
            disk.append(block.data(), n, t, pos == 0);
            if (pos % (n * 1024) == 0) {
                maximum = std::max(maximum, rss());
                disk.checkpoint(false);
            }
        }
        disk.checkpoint(true);
    }
    auto bytes = fs::file_size(tmp.root / "audio.caf");
    require(bytes > uint64_t(UINT32_MAX), "CAF did not cross 4GiB");
    require(maximum - base < 64ull * 1024 * 1024, "writer memory growth");
    appleRead(tmp.root / "audio.caf", target, 2, 1ll << 29, .375f);
    auto file = tmp.root / "tail.wav";
    exportWave(tmp.root, {1ll << 29, target}, file, 85000);
    require(waveLayout(file).reference == uint64_t(85000 * s.rate) + (1ull << 29),
            "Broadcast Wave timestamp preserves the high 32 bits");
    appleRead(file, n, 2, 0, .375f);
    auto full = tmp.root / "long.wav";
    exportWave(tmp.root, {0, target}, full);
    std::ifstream rf(full, std::ios::binary);
    char magic[4];
    rf.read(magic, 4);
    auto layout = waveLayout(full);
    require(std::string(magic, 4) == "RF64" && fs::file_size(full) == layout.dataOffset + target * 8 &&
                layout.reference == uint64_t(3600 * s.rate),
            "RF64 header/length and timestamp");
    rf.seekg(layout.dataOffset + (1ll << 29) * 8);
    float tail = 0;
    rf.read(reinterpret_cast<char *>(&tail), 4);
    require(tail == .375f, "RF64 tail");
    std::cout << "PASS 64-bit full RF64 export and tail sample\n";
    std::cout << "PASS " << bytes << " physical CAF bytes, " << target
              << " frames, tail seek/export above 4GiB, sampled RSS growth " << (maximum - base) / 1024
              << " KiB\n";
}
void timestampFallback() {
    Temp tmp;
    auto s = spec(tmp);
    std::array<float, 128> samples{};
    {
        Storage disk(tmp.root, s);
        Timing timing;
        timing.playing = true;
        disk.append(samples.data(), 64, timing, false);
        disk.checkpoint(true);
    }
    auto wav = tmp.root / "No host position.wav";
    require(exportWave(tmp.root, {0, 64}, wav) == INT64_MIN && waveLayout(wav).reference == UINT64_MAX,
            "missing host position exports without an invented timestamp");
    appleRead(wav, 64, 2, 0, 0);
}
void measureSelection() {
    Temp tmp;
    {
        std::ofstream journal(tmp.root / "timing.jsonl");
        journal
            << R"({"event":"timing","frame":0,"beat":4,"bar":4,"bpm":120,"meter":[4,4],"playing":true})"
            << '\n'
            << R"({"event":"timing","frame":2000,"beat":8,"bar":8,"bpm":120,"meter":[3,4],"playing":true})"
            << '\n'
            << R"({"event":"timing","frame":3500,"beat":11,"bar":11,"bpm":120,"meter":[3,4],"playing":false})"
            << '\n';
    }
    auto points = nearestMeasures(tmp.root, 1000, 4000, {700, 1700, 2200, 3200, 3800});
    require(points[0].frame == 0 && points[0].approximateNumber == 2, "measure grid from host downbeat");
    require(points[1].frame == 2000 && points[2].frame == 2000 && points[2].approximateNumber == INT64_MIN,
            "meter change preserves the downbeat without inventing a measure number");
    require(points[3].frame == 2000, "do not snap across a transport stop");
    require(points[4].frame == -1, "time fallback when transport is stopped");
    require(nearestMeasures(tmp.root / "missing", 1000, 4000, {700}).front().frame == -1,
            "time fallback for tapes with no journal");
}
void resumeMarks() {
    Temp tmp;
    auto s = spec(tmp);
    s.rate = 1000;
    s.channels = 1;
    float samples[128]{};
    const float *in[] = {samples};
    Timing timing;
    timing.playing = true;
    timing.wallNs = 1700000000000000000ull;
    {
        Recorder rec;
        require(rec.start(s), "arm after pause");
        rec.process(in, 1, 128, timing, false);
        rec.setPaused(true);
        rec.process(in, 1, 128, timing, false);
        rec.setPaused(false);
        timing.wallNs += 600000000000ull;
        rec.process(in, 1, 128, timing, false);
        rec.interrupt();
        timing.wallNs += 1000000000ull;
        rec.process(in, 1, 128, timing, false);
        rec.stop();
        require(namedMarkers(rec.folder()).empty(), "pause and resume do not drop start markers");
        const auto info = inspect(rec.folder());
        const auto origin = wallTimeAt(rec.folder(), 0, info.rate, info.createdUTC);
        const auto resumed = wallTimeAt(rec.folder(), 128, info.rate, info.createdUTC);
        const auto inside = wallTimeAt(rec.folder(), 64, info.rate, info.createdUTC);
        require(origin && resumed && inside && *resumed - *origin > 500 &&
                    std::abs(*inside - *origin - 0.064) < 0.02,
                "time of day follows capture and jumps across a pause");
    }
    {
        s.follow = true;
        Recorder follow;
        require(follow.start(s), "arm follow after stop");
        timing.playing = false;
        follow.process(in, 1, 64, timing, false);
        timing.playing = true;
        follow.process(in, 1, 64, timing, false);
        timing.playing = false;
        follow.process(in, 1, 64, timing, false);
        timing.playing = true;
        follow.process(in, 1, 64, timing, false);
        follow.stop();
        require(namedMarkers(follow.folder()).empty(),
                "follow transport does not drop start markers after the first run");
    }
    std::cout << "PASS pause resume timing without start-recording markers\n";
}
int main(int argc, char **argv) {
    try {
        if (argc > 1)
            longWrite();
        else {
            capture();
            snapshot();
            measureSelection();
            timestampFallback();
            resumeMarks();
        }
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
