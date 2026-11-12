#include "MarkerEdits.h"
#include "Storage.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace sketch;
namespace {
void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
void block(Storage &store, Frame count, double bpm, int numerator, int denominator, bool playing, bool gap = false) {
    std::vector<float> mono(size_t(count), .1f);
    Timing t;
    t.playing = playing; t.bpm = bpm; t.numerator = numerator; t.denominator = denominator;
    store.append(mono.data(), int(count), t, gap);
    store.checkpoint(false);
}
}
int main() {
    const auto folder = std::filesystem::temp_directory_path() / ("SketchTape-edits-" + uuid());
    struct Cleanup { Path folder; ~Cleanup() { std::error_code ec; std::filesystem::remove_all(folder, ec); } } cleanup{folder};
    try {
        const double rate = 1000;
        require(shiftMeasures({}, rate, 60000, -10).frame == 40000, "120 BPM: ten 4/4 measures is 20 seconds");
        require(shiftMeasures({}, rate, 60000, 2).frame == 64000, "120 BPM: two 4/4 measures is four seconds");
        std::vector<MusicalSegment> sixEight{{0, 120, 6, 8, TimingSource::host}};
        require(shiftMeasures(sixEight, rate, 60000, -10).frame == 45000, "120 BPM: ten 6/8 measures is 15 seconds");
        std::vector<MusicalSegment> threeFour{{0, 90, 3, 4, TimingSource::host},
                                              {20000, 180, 4, 4, TimingSource::host}};
        require(shiftMeasures(threeFour, rate, 21000, -1.25).frame == 19000, "walk through tempo and meter boundary");
        auto clamped = shiftMeasures({}, rate, 1000, -10);
        require(clamped.clamped && clamped.frame == 0 && clamped.actual == -.5, "offset before tape start clamps");

        std::filesystem::create_directories(folder);
        Settings settings;
        settings.rate = rate; settings.channels = 1;
        {
            Storage tape(folder, settings);
            block(tape, 2000, 120, 4, 4, true, true);
            auto pending = createMarker(folder, 0, 2, tape.frames, rate, true);
            require(pending && pending->state == MarkState::pending && pending->frame == 4000, "forward target scheduled");
            require(stepMarkerHistory(folder, false) && pendingMarkers(folder).empty(), "undo pending");
            require(stepMarkerHistory(folder, true) && pendingMarkers(folder).size() == 1, "redo pending");
            const auto scheduled = pendingMarkers(folder).front();
            cancelMarker(folder, scheduled.id);
            require(pendingMarkers(folder).front().status == int(MarkState::canceled), "pending marker canceled");
            require(stepMarkerHistory(folder, false), "undo cancellation");
            block(tape, 3999, 60, 4, 4, false, true);
            updatePendingMarks(folder, tape.frames, rate, false);
            require(namedMarkers(folder).empty() && pendingMarkers(folder).front().frame == 6000,
                    "future target adapts to tempo while host transport is stopped");
            block(tape, 2, NAN, 0, 0, false);
            updatePendingMarks(folder, tape.frames, rate, false);
            const auto resolved = namedMarkers(folder).front();
            require(resolved.id == scheduled.id && resolved.uuid == scheduled.uuid && resolved.frame == 6000,
                    "schedule resolves to the original ID");
            require(stepMarkerHistory(folder, false) && namedMarkers(folder).empty(), "undo after scheduled resolution");
            require(stepMarkerHistory(folder, true) && namedMarkers(folder).front().frame == 6000,
                    "redo restores resolved frame");
            auto early = createMarker(folder, 6000, -1, tape.frames, rate, true);
            require(early && early->frame == 2000, "past mark uses earlier time map");
            auto latest = createMarker(folder, tape.frames - 1, 2, tape.frames, rate, true);
            require(latest && latest->state == MarkState::pending, "last mark accepted before stopping");
            recoverPendingMarks(folder);
            require(pendingMarkers(folder).front().status == int(MarkState::pending), "another reader cannot close live pending marks");
            tape.checkpoint(true);
        }
        recoverPendingMarks(folder);
        require(pendingMarkers(folder).front().status == int(MarkState::unresolved), "reopen resolves abandoned schedule as unmet");
        auto resumed = createMarker(folder, 4000, 2, 6001, rate, true);
        auto beforeStop = createMarker(folder, 2000, 2, 6001, rate, true);
        require(resumed && beforeStop, "schedule on either side of pause");
        updatePendingMarks(folder, 4000, rate, true, 4000);
        const auto requests = pendingMarkers(folder);
        require(std::count_if(requests.begin(), requests.end(), [](const auto &m) {
                    return m.status == int(MarkState::pending);
                }) == 1, "a pause settles only requests issued before its boundary");
        require(!createMarker(folder, 6000, 2, 6001, rate, false), "forward disabled in review");
        auto post = createMarker(folder, 6000, -10, 6001, rate, false);
        require(post && post->clamped && post->frame == 0, "retrospective mark after stop");

        const auto item = namedMarkers(folder).front();
        renameMarker(folder, item.id, "Take 3");
        annotateMarker(folder, item.id, "Try the higher chord", "Mint");
        moveMarker(folder, item.id, 10);
        const auto audioSize = std::filesystem::file_size(folder / "audio.caf");
        deleteMarker(folder, item.id);
        require(namedMarkers(folder).front().id != item.id, "delete marker");
        require(stepMarkerHistory(folder, false) && namedMarkers(folder).front().frame == 10 &&
                namedMarkers(folder).front().colour == "Mint", "undo restores all marker properties");
        require(stepMarkerHistory(folder, true) && namedMarkers(folder).front().id != item.id, "redo delete");
        require(stepMarkerHistory(folder, false), "undo delete again");
        saveIdea(folder, {0, 100}, "Keep this", "guitar, chorus", true);
        auto idea = readIdeas(folder).front();
        require(idea.favorite && !idea.markers.empty() && !markerHistory(folder).second, "idea has linked markers and clears redo");
        const auto asset = uuid();
        linkIdeaAsset(folder, idea.id, asset, true);
        require(readIdeas(folder).front().assets == std::vector<std::string>{asset}, "idea media attachment saved");
        require(stepMarkerHistory(folder, false) && readIdeas(folder).front().assets.empty(), "attachment undo");
        require(stepMarkerHistory(folder, true) && readIdeas(folder).front().assets.size() == 1, "attachment redo");
        require(std::filesystem::file_size(folder / "audio.caf") == audioSize, "editing does not rewrite audio");

        require(saveMarker(folder, 5000) && saveMarker(folder, 5001), "legacy index fixture");
        std::ofstream(folder / "marker-names.json") << "{\"1\": \"Old Name\", \"2\": null}";
        const auto markers = namedMarkers(folder, 0, SIZE_MAX);
        auto legacy = std::find_if(markers.begin(), markers.end(), [](const auto &m) { return m.id == 1; });
        require(legacy != markers.end() && legacy->name == "Old Name" &&
                std::none_of(markers.begin(), markers.end(), [](const auto &m) { return m.id == 2; }),
                "legacy names and tombstones remain readable");
        renameMarker(folder, 1, "New Name");
        require(stepMarkerHistory(folder, false), "legacy edit undo");
        require(std::filesystem::file_size(folder / "flags.idx") == 2 * sizeof(Frame), "legacy index preserved");
        std::cout << "Musical map, persistent history, scheduling, Idea links, and legacy marker overlay passed\n";
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
