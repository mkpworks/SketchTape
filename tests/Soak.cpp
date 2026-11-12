#include "Recorder.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <unistd.h>
using namespace sketch;
int main(int argc, char **argv) {
    int seconds = argc > 1 ? std::clamp(atoi(argv[1]), 1, 3600) : 60;
    auto root = std::filesystem::temp_directory_path() / ("TapeSoak-" + uuid());
    Settings s;
    s.root = root;
    s.sessionId = uuid();
    s.instanceId = uuid();
    Recorder r;
    if (!r.start(s))
        return 1;
    Timing t;
    t.playing = true;
    t.bpm = 120;
    t.left = 0;
    t.right = 4;
    t.cycle = true;
    std::array<float, 480> l{}, rt{};
    const float *in[] = {l.data(), rt.data()};
    auto start = std::chrono::steady_clock::now();
    for (int block = 0; block < seconds * 100 && r.capturing(); ++block) {
        Frame pos = Frame(block) * 480;
        t.sample = pos % 96000;
        t.beat = double(t.sample) / 24000;
        for (int i = 0; i < 480; ++i) {
            l[i] = (pos + i) % 96000 == 123 ? .25f : 0.f;
            rt[i] = -l[i];
        }
        r.process(in, 2, 480, t, false);
        if (block % 500 == 125)
            r.mark();
        std::this_thread::sleep_until(start + std::chrono::milliseconds(10 * (block + 1)));
    }
    r.stop();
    auto info = inspect(r.folder());
    bool ok = info.frames == seconds * 48000 && r.error().empty();
    std::cout << (ok ? "PASS " : "FAIL ") << seconds << " wall-clock seconds, " << info.frames
              << " stereo frames, " << marks(r.folder()).size() << " flags, error = " << r.error() << "\n";
    std::filesystem::remove_all(root);
    return ok ? 0 : 1;
}
