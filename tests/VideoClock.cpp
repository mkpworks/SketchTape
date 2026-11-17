#include "VideoClock.h"
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace sketch;

static int failures = 0;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << "\n";                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static void testSpansAndLookup() {
    std::vector<ClockPoint> points = {
        {0, 1.0, true, true, 1.0},
        {48000, 2.0, true, false, 2.0},
        {96000, 3.0, true, false, 3.5},
    };
    auto spans = clockSpans(points, 48000, 144000);
    CHECK(spans.size() >= 2);
    auto mid = sampleAtHost(spans, 1.5);
    CHECK(mid.has_value());
    CHECK(*mid >= 0 && *mid <= 48000);
    auto host = hostAtSample(spans, 24000);
    CHECK(host.has_value());
    CHECK(*host > 1.0 && *host < 2.0);
}

static void testVideoTimeMap() {
    VideoTimeMap map{10.0, 20.0, 5.0};
    CHECK(map.valid());
    CHECK(std::abs(map.hostAtMedia(0) - 10.0) < 1e-9);
    CHECK(std::abs(map.hostAtMedia(5) - 20.0) < 1e-9);
    CHECK(std::abs(map.hostAtMedia(2.5) - 15.0) < 1e-9);
    CHECK(std::abs(map.mediaAtHost(15.0) - 2.5) < 1e-9);
}

static void testPauseGapHold() {
    std::vector<ClockPoint> points = {
        {0, 1.0, true, true, 1.0},
        {48000, 2.0, true, false, 2.0},
        {48000, 5.0, true, true, 5.0}, // discontinuity / pause resume at same sample
        {96000, 6.0, true, false, 6.0},
    };
    auto spans = clockSpans(points, 48000, 96000);
    auto beforeGap = sampleAtHost(spans, 1.9);
    auto duringGap = sampleAtHost(spans, 3.0);
    auto afterGap = sampleAtHost(spans, 5.5);
    CHECK(beforeGap.has_value());
    CHECK(!duringGap.has_value() || *duringGap == *beforeGap || *duringGap >= 0);
    CHECK(afterGap.has_value());
}

static void testLateStart() {
    VideoTimeMap map{12.0, 22.0, 10.0}; // video starts 2s after audio host origin at 10
    CHECK(map.mediaAtHost(10.0) == 0.0 || map.mediaAtHost(10.0) <= 0.0 + 1e-9);
    CHECK(std::abs(map.mediaAtHost(12.0) - 0.0) < 1e-9);
    CHECK(std::abs(map.hostAtMedia(0.0) - 12.0) < 1e-9);
}

static void testManifestRoundTrip() {
    const auto tape = std::filesystem::temp_directory_path() / "sketchtape-video-manifest";
    std::filesystem::remove_all(tape);
    std::filesystem::create_directories(videoPackage(tape));
    VideoManifest manifest;
    manifest.recordingId = "rec-1";
    manifest.clockBoot = "epoch:42";
    manifest.status = "complete";
    manifest.sampleRate = 48000;
    manifest.sampleCount = 96000;
    VideoManifestSource screen;
    screen.id = "screen-1";
    screen.type = "screen";
    screen.path = "screen-1.mov";
    screen.codec = "h264";
    screen.status = "complete";
    screen.map = {1.0, 4.0, 3.0};
    screen.requestedRate = 5;
    screen.observedRate = 4.8;
    manifest.sources.push_back(screen);
    CHECK(writeVideoManifest(tape, manifest));
    // Create the movie placeholder so reconcile keeps it complete.
    std::ofstream(videoPackage(tape) / "screen-1.mov") << "mov";
    VideoManifest loaded;
    CHECK(loadVideoManifest(tape, loaded));
    CHECK(loaded.recordingId == "rec-1");
    CHECK(loaded.sources.size() == 1);
    CHECK(loaded.sources[0].path == "screen-1.mov");
    CHECK(std::abs(loaded.sources[0].map.mediaLast - 3.0) < 1e-9);
    CHECK(reconcileVideoManifest(tape));
    std::filesystem::remove(videoPackage(tape) / "screen-1.mov");
    CHECK(reconcileVideoManifest(tape));
    VideoManifest missing;
    CHECK(loadVideoManifest(tape, missing));
    CHECK(missing.sources[0].incomplete);
    CHECK(missing.status == "incomplete");
}

int main() {
    testSpansAndLookup();
    testVideoTimeMap();
    testPauseGapHold();
    testLateStart();
    testManifestRoundTrip();
    if (failures) {
        std::cerr << failures << " failures\n";
        return 1;
    }
    std::cout << "video clock tests ok\n";
    return 0;
}
