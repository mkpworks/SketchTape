#include "Storage.h"
#include "MarkerEdits.h"
#include "MusicalMap.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace sketch {
using namespace std::chrono;
namespace {
int64_t ticks() {
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
} // namespace
Recorder::Recorder() : queue(std::make_unique<Packet[]>(slots)) { (void)hostNanos(); }
Recorder::~Recorder() {
    stop();
}
void Recorder::fail(std::string msg) {
    {
        std::lock_guard lock(errorMutex);
        failure = std::move(msg);
    }
    enabled = false;
    state = Status::error;
}
std::string Recorder::error() const {
    std::lock_guard lock(errorMutex);
    return failure;
}
std::string filePrefix(std::string project, std::string track) {
    auto clean = [](std::string text, const char *fallback) {
        for (char &c : text)
            if (c == '/' || c == ':' || c == '\\' || static_cast<unsigned char>(c) < 32)
                c = '_';
        auto begin = text.find_first_not_of(" .");
        if (begin == std::string::npos)
            return std::string(fallback);
        text = text.substr(begin, text.find_last_not_of(" .") - begin + 1);
        if (text.size() > 72) {
            size_t n = 72;
            while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xc0) == 0x80)
                --n;
            text.resize(n);
        }
        return text;
    };
    return clean(project, "Untitled Project") + "_" + clean(track, "Track");
}
bool Recorder::start(Settings s) {
    stop();
    try {
        if (s.rate <= 0 || !std::isfinite(s.rate) || s.channels < 1 || s.channels > 2)
            throw std::runtime_error("Host audio is unavailable");
        std::filesystem::create_directories(s.root);
        if (std::filesystem::space(s.root).available <= s.reserve)
            throw std::runtime_error("Disk reserve reached");
        auto now = time(nullptr);
        tm local{};
        localtime_r(&now, &local);
        std::ostringstream name;
        name << filePrefix(s.sessionLabel, s.label) << "_" << std::put_time(&local, "%Y-%m-%d_%H-%M-%S")
             << "_" << uuid().substr(0, 8);
        auto path = s.root / name.str();
        if (!std::filesystem::create_directory(path))
            throw std::runtime_error("Recording folder collision");
        settings = std::move(s);
        directory = path;
        accepted = written = 0;
        head = tail = 0;
        gap = true;
        overflow = false;
        for (auto &level : levels)
            level = 0;
        markFrame = -1;
        {
            std::lock_guard lock(errorMutex);
            failure.clear();
        }
        state = Status::armed;
        running = true;
        suspended = false;
        enabled = true;
        worker = std::thread(&Recorder::run, this);
        return true;
    } catch (const std::exception &e) {
        running = false;
        fail(e.what());
        return false;
    }
}
void Recorder::stop() {
    enabled = false;
    if (worker.joinable())
        worker.join();
}
void Recorder::finish() {
    stop();
    suspended = false;
    {
        std::lock_guard lock(errorMutex);
        failure.clear();
    }
    state = Status::stopped;
}
void Recorder::setPaused(bool value) {
    suspended = value;
    gap = true;
}
void Recorder::interrupt() {
    gap = true;
}
Status Recorder::status() const {
    auto value = state.load();
    if (value != Status::error && suspended && running)
        return Status::stopped;
    if (value == Status::recording && ticks() - lastCallback.load() > 500)
        return Status::waiting;
    return value;
}
bool Recorder::mark() {
    if (!enabled || suspended)
        return false;
    Timing t;
    Frame pin = -1;
    int hostOffset = 0;
    for (;;) {
        auto seq = markSequence.load();
        if (seq % 2)
            continue;
        pin = markFrame;
        hostOffset = markHostOffset;
        t.sample = markSample;
        t.beat = markBeat;
        t.bpm = markTempo;
        t.left = markLeft;
        t.right = markRight;
        t.playing = markPlaying;
        t.cycle = markCycle;
        t.numerator = markNum;
        t.denominator = markDen;
        if (markSequence.load() == seq)
            break;
    }
    if (pin < 0)
        return false;
    try {
        if (hasMarker(directory, pin))
            return false;
        journalFlag(directory, pin, t, hostOffset);
    } catch (const std::exception &e) {
        fail(e.what());
        return false;
    }
    std::ofstream f(directory / "flags.idx", std::ios::binary | std::ios::app);
    f.write(reinterpret_cast<const char *>(&pin), sizeof(pin));
    f.close();
    if (!f) {
        fail("Flag could not be saved");
        return false;
    }
    return true;
}
void Recorder::publishMark(Frame frame, Timing t, int offset) {
    ++markSequence;
    markFrame = frame;
    markSample = t.sample;
    markHostOffset = offset;
    double beat = t.beat;
    if (t.playing && std::isfinite(t.bpm))
        beat += offset * t.bpm / (60 * settings.rate);
    if (t.cycle && t.right > t.left && beat >= t.right)
        beat = t.left + std::fmod(beat - t.left, t.right - t.left);
    markBeat = beat;
    markTempo = t.bpm;
    markLeft = t.left;
    markRight = t.right;
    markPlaying = t.playing;
    markCycle = t.cycle;
    markNum = t.numerator;
    markDen = t.denominator;
    ++markSequence;
}
void Recorder::process(const float *const *in, int channels, int count, Timing t, bool offline) {
    inside = true;
    struct Exit {
        std::atomic<bool> &b;
        ~Exit() {
            b = false;
        }
    } exit{inside};
    for (int ch = 0; ch < std::min(2, channels); ++ch) {
        float peak = 0;
        for (int i = 0; i < count; ++i)
            peak = std::max(peak, std::abs(in[ch][i]));
        if (peak > levels[ch].load(std::memory_order_relaxed))
            levels[ch].store(peak, std::memory_order_relaxed);
    }
    if (!enabled || count <= 0)
        return;
    if (suspended || offline || (settings.follow && !t.playing) || channels != settings.channels) {
        if (!gap.exchange(true)) {
            auto write = head.load();
            if (write - tail.load() >= slots) {
                overflow = true;
                enabled = false;
                return;
            }
            auto &p = queue[write % slots];
            p.count = 0;
            p.offset = 0;
            p.gap = true;
            p.timing = t;
            p.timing.cycle = false;
            head.store(write + 1, std::memory_order_release);
        }
        state = Status::waiting;
        return;
    }
    if (!t.clockNs) t.clockNs = hostNanos();
    if (!t.wallNs) t.wallNs = wallClockNs();
    const auto now = ticks();
    const auto prior = lastCallback.exchange(now);
    if (prior && now - prior > std::max(500., 3000. * count / settings.rate))
        gap = true;
    state = Status::recording;
    for (int offset = 0; offset < count && enabled;) {
        const unsigned write = head.load(std::memory_order_relaxed);
        if (write - tail.load(std::memory_order_acquire) >= slots) {
            overflow = true;
            enabled = false;
            return;
        }
        int n = std::min(count - offset, 1024);
        if (settings.cap)
            n = int(std::min<Frame>(n, settings.cap - accepted.load()));
        if (n <= 0) {
            enabled = false;
            return;
        }
        auto &p = queue[write % slots];
        p.timing = t;
        p.count = n;
        p.offset = offset;
        p.gap = gap.exchange(false);
        for (int i = 0; i < n; ++i)
            for (int ch = 0; ch < channels; ++ch)
                p.audio[i * channels + ch] = in[ch][offset + i];
        head.store(write + 1, std::memory_order_release);
        offset += n;
        accepted += n;
        publishMark(accepted.load() - 1, t, offset - 1);
        if (settings.cap && accepted >= settings.cap)
            enabled = false;
    }
}
void Recorder::run() {
    std::unique_ptr<Storage> store;
    try {
        store = std::make_unique<Storage>(directory, settings);
        auto next = ticks() + 250;
        auto budget = [&] {
            auto available = std::filesystem::space(directory).available;
            if (available <= settings.reserve + 65536)
                throw std::runtime_error("Disk reserve reached");
            return available - settings.reserve - 65536;
        };
        auto writable = budget();
        while (true) {
            const auto read = tail.load(std::memory_order_relaxed);
            if (read != head.load(std::memory_order_acquire)) {
                auto &p = queue[read % slots];
                auto t = p.timing;
                if (t.clockNs) t.clockNs += uint64_t(std::llround(p.offset * 1e9 / settings.rate));
                if (t.wallNs) t.wallNs += uint64_t(std::llround(p.offset * 1e9 / settings.rate));
                if (t.sample != INT64_MIN)
                    t.sample += p.offset;
                if (p.offset && t.playing && std::isfinite(t.beat)) {
                    t.beat += p.offset * t.bpm / (60 * settings.rate);
                    if (t.cycle && t.right > t.left && t.beat >= t.right)
                        t.beat = t.left + fmod(t.beat - t.left, t.right - t.left);
                }
                // Include conservative allowance for timing and peak records between space probes.
                uint64_t cost = uint64_t(p.count) * 4 * settings.channels + 1024;
                if (cost > writable)
                    writable = budget();
                if (cost > writable)
                    throw std::runtime_error("Disk reserve reached");
                writable -= cost;
                store->append(p.audio.data(), p.count, t, p.gap);
                tail.store(read + 1, std::memory_order_release);
            } else if (!enabled && !inside && read == head.load())
                break;
            else
                std::this_thread::sleep_for(milliseconds(2));
            if (ticks() >= next) {
                store->checkpoint(false);
                written = store->frames;
                next = ticks() + 250;
                writable = budget();
            }
        }
        if (overflow)
            fail("Capture queue overrun; recording ended at last contiguous frame");
        store->checkpoint(true, error());
        written = store->frames;
        if (error().empty())
            state = Status::stopped;
    } catch (const std::exception &e) {
        fail(e.what());
        if (store)
            try {
                store->checkpoint(true, error());
                written = store->frames;
            } catch (...) {
            }
    }
    if (!error().empty()) {
        while (inside.load())
            std::this_thread::yield();
        state = Status::error;
    }
    running = false;
}
} // namespace sketch
