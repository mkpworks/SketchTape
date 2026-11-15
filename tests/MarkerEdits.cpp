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
        std::filesystem::create_directories(folder);
        Settings settings;
        settings.rate = rate; settings.channels = 1;
        {
            Storage tape(folder, settings);
            block(tape, 6001, 120, 4, 4, true, true);
            require(createMarker(folder, 6002, tape.frames) == 6001, "review marker clamps to tape end");
            require(!createMarker(folder, 6001, tape.frames), "duplicate exact marker suppressed");
            require(createMarker(folder, 0, tape.frames) == 0, "mark tape start");
            require(stepMarkerHistory(folder, false) && namedMarkers(folder).size() == 1, "undo exact marker");
            require(stepMarkerHistory(folder, true) && namedMarkers(folder).front().frame == 0, "redo exact marker");
            tape.checkpoint(true);
        }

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
        std::cout << "Exact markers, persistent history, Idea links, and legacy marker overlay passed\n";
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
