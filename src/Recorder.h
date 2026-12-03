#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sketch {
using Frame = int64_t;
using Path = std::filesystem::path;
struct Timing {
    Frame sample = INT64_MIN;
    uint64_t clockNs = 0, wallNs = 0;
    bool hostClock = false;
    double beat = NAN, bpm = NAN, left = NAN, right = NAN, bar = NAN, timecodeOrigin = NAN;
    int numerator = 0, denominator = 0;
    bool playing = false, cycle = false;
};
struct Settings {
    Path root;
    std::string label, sessionLabel, sessionId, instanceId, projectId;
    double rate = 48000;
    int channels = 2;
    Frame cap = 0;
    bool follow = false;
    uint64_t reserve = 512ull << 20;
    uint64_t lowSpaceWarning = 20ull << 30, criticalSpaceWarning = 5ull << 30;
    double fallbackTempo = 120;
    int fallbackNumerator = 4, fallbackDenominator = 4;
};
enum class Status { stopped, armed, recording, waiting, error };
struct Range {
    Frame first = 0, end = 0;
};
struct Passage {
    Range range;
    double locator = NAN;
    bool cycle = false, pending = false, partial = false;
};
struct Info {
    Frame frames = 0;
    double rate = 0;
    int channels = 0;
    std::string id, project, track, createdUTC, clockBoot;
    double fallbackTempo = 120;
    int fallbackNumerator = 4, fallbackDenominator = 4;
};
struct Peak {
    float low = 0, high = 0;
};
std::string filePrefix(std::string project, std::string track);
std::string uuid();
Info inspect(const Path &);
// timecodeOrigin is the project's SMPTE time at timeline sample zero, in seconds.
Frame exportWave(const Path &folder, Range selection, const Path &destination, double timecodeOrigin = 3600);
std::vector<Peak> peaks(const Path &, Range, int pixels);
// Save an exact tape-frame marker outside the live recorder (preview or stopped).
bool saveMarker(const Path &, Frame);
bool hasMarker(const Path &, Frame);
std::vector<Frame> marks(const Path &, size_t skip = 0, size_t count = 64);
struct Marker {
    size_t id = 0; // One-based append ordinal; repeated frame positions remain distinct.
    Frame frame = 0;
    std::string name, uuid, notes, colour, kind;
};
std::vector<Marker> namedMarkers(const Path &, size_t skip = 0, size_t count = 64);
void renameMarker(const Path &, size_t id, const std::string &name);
void deleteMarker(const Path &, size_t id);
Passage passage(const Path &, Frame mark, bool active);
// A boundary strictly inside the selection would combine separate loop passes.
bool crossesLoopBoundary(const Path &, Range);
int readSamples(const Path &, const Info &, Frame first, int frames, float *interleaved);
std::vector<Frame> projectFrames(const Path &folder, double rate, const std::vector<Frame> &positions);
struct MeasurePoint {
    Frame frame = -1;
    int64_t approximateNumber = INT64_MIN;
};
std::vector<MeasurePoint> nearestMeasures(const Path &folder, double rate, Frame end,
                                          const std::vector<Frame> &positions);
double recordedTimecodeOrigin(const Path &, Frame position);
std::string lastJournalEvent(const Path &);

class Recorder {
  public:
    Recorder();
    ~Recorder();
    // Control methods are serialized by the owner. stop() drains without needing another render.
    bool start(Settings);
    void stop();
    // Close the open take, keep audio already accepted, and return to idle.
    void finish();
    void setPaused(bool value);
    bool isPaused() const { return suspended.load(); }
    void interrupt(); // render-safe discontinuity
    void process(const float *const *input, int channels, int count, Timing timing, bool offline);
    bool mark();
    Status status() const;
    std::string error() const;
    Path folder() const {
        return directory;
    }
    Frame elapsed() const {
        return accepted.load();
    }
    Frame committed() const {
        return written.load();
    }
    float takePeak(int channel) {
        return levels[channel].exchange(0.f);
    }
    bool capturing() const {
        return enabled.load() && !suspended.load();
    }
    bool busy() const {
        return running.load();
    }

  private:
    struct Packet {
        Timing timing;
        int count = 0, offset = 0;
        bool gap = false;
        std::array<float, 2048> audio;
    };
    static constexpr unsigned slots = 256;
    Settings settings;
    Path directory;
    std::unique_ptr<Packet[]> queue;
    std::atomic<unsigned> head{0}, tail{0};
    std::atomic<bool> suspended{false};
    std::atomic<bool> enabled{false}, inside{false}, running{false}, gap{true}, overflow{false};
    std::atomic<Frame> accepted{0}, written{0};
    std::atomic<Status> state{Status::stopped};
    std::atomic<int64_t> lastCallback{0};
    std::array<std::atomic<float>, 2> levels{};
    std::string failure;
    mutable std::mutex errorMutex;
    std::thread worker;
    void run();
    void fail(std::string);
    // Sequence-protected click snapshot. Only the render thread publishes.
    std::atomic<unsigned> markSequence{0};
    std::atomic<Frame> markFrame{-1}, markSample{INT64_MIN};
    std::atomic<double> markBeat{NAN}, markTempo{NAN}, markLeft{NAN}, markRight{NAN};
    std::atomic<bool> markPlaying{false}, markCycle{false};
    std::atomic<int> markNum{0}, markDen{0}, markHostOffset{0};
    void publishMark(Frame frame, Timing, int hostOffset);
};
} // namespace sketch
