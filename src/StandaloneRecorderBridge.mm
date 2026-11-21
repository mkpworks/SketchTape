#include "StandaloneRecorderBridge.h"
#include "Recorder.h"
#include "../shared/agent/CatalogRegistration.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct StandaloneRecorderState {
    sketch::Recorder recorder;
    std::recursive_mutex mutex;
    sketch::Settings settings;
    std::string folder;
    std::string error;
    std::vector<float> planar[2];
};

SketchStandaloneRecorder sketch_standalone_recorder_create(void) {
    return new StandaloneRecorderState();
}
void sketch_standalone_recorder_destroy(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    if (!state) return;
    {
        std::lock_guard lock(state->mutex);
        state->recorder.stop();
    }
    delete state;
}
int sketch_standalone_recorder_start(SketchStandaloneRecorder handle, const char *root, const char *label,
                                     const char *projectId, double rate, int channels) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    if (!state || !root) return 0;
    std::lock_guard lock(state->mutex);
    state->error.clear();
    sketch::Settings settings;
    settings.root = root;
    settings.label = label ? label : "Standalone";
    settings.projectId = projectId ? projectId : "";
    settings.rate = rate > 0 ? rate : 48000;
    settings.channels = channels == 1 ? 1 : 2;
    settings.follow = false; // standalone follow is always off
    settings.cap = 0;
    try {
        if (!state->recorder.start(settings)) {
            state->error = state->recorder.error();
            return 0;
        }
        state->settings = settings;
        state->folder = state->recorder.folder().string();
        return 1;
    } catch (const std::exception &e) {
        state->error = e.what();
        return 0;
    }
}
static void publishStandaloneTake(StandaloneRecorderState *state) {
    if (!state || state->folder.empty() || state->settings.root.empty())
        return;
    const auto root = state->settings.root.string();
    const auto path = state->folder;
    const auto title = state->settings.label;
    std::thread([root, path, title] {
        sketch::agent::registerFinalizedRecording(root, path, title);
    }).detach();
}
void sketch_standalone_recorder_stop(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    if (!state) return;
    bool wasBusy = false;
    {
        std::lock_guard lock(state->mutex);
        wasBusy = state->recorder.busy();
        if (wasBusy)
            state->folder = state->recorder.folder().string();
        state->recorder.stop();
    }
    if (wasBusy)
        publishStandaloneTake(state);
}
void sketch_standalone_recorder_finish(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    if (!state) return;
    bool wasBusy = false;
    {
        std::lock_guard lock(state->mutex);
        wasBusy = state->recorder.busy();
        state->recorder.finish();
        state->folder = state->recorder.folder().string();
    }
    if (wasBusy)
        publishStandaloneTake(state);
}
void sketch_standalone_recorder_set_paused(SketchStandaloneRecorder handle, int paused) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    if (!state) return;
    std::lock_guard lock(state->mutex);
    state->recorder.setPaused(paused != 0);
}
int sketch_standalone_recorder_busy(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    return state && state->recorder.busy() ? 1 : 0;
}
int sketch_standalone_recorder_capturing(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    return state && state->recorder.capturing() ? 1 : 0;
}
long long sketch_standalone_recorder_elapsed(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    return state ? (long long)state->recorder.elapsed() : 0;
}
const char *sketch_standalone_recorder_folder(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    return state ? state->folder.c_str() : "";
}
const char *sketch_standalone_recorder_error(SketchStandaloneRecorder handle) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    return state ? state->error.c_str() : "";
}
void sketch_standalone_recorder_process(SketchStandaloneRecorder handle, const float *left, const float *right,
                                        int channels, int frames, double sampleRate) {
    auto *state = static_cast<StandaloneRecorderState *>(handle);
    if (!state || !left || frames <= 0) return;
    sketch::Timing timing;
    timing.clockNs = (uint64_t)(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch())
                                    .count());
    timing.hostClock = true;
    timing.playing = false; // Free Record: no playhead
    const int bounded = std::min(frames, 1024);
    const int ch = std::clamp(channels, 1, 2);
    for (int c = 0; c < ch; ++c) {
        if ((int)state->planar[c].size() < bounded)
            state->planar[c].assign(size_t(bounded), 0.f);
        const float *src = c == 0 ? left : (right ? right : left);
        std::memcpy(state->planar[c].data(), src, sizeof(float) * size_t(bounded));
    }
    const float *planes[2] = {state->planar[0].data(), ch > 1 ? state->planar[1].data() : state->planar[0].data()};
    state->recorder.process(planes, ch, bounded, timing, false);
    (void)sampleRate;
}
