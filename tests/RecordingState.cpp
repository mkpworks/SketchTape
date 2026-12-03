#include "HostProject.h"
#include "RecordingState.h"
#include <cstdlib>
#include <cstring>
int main() {
    using namespace sketch;
    for (bool follow : {false, true}) {
        for (auto status : {Status::stopped, Status::armed, Status::recording, Status::waiting, Status::error}) {
            for (bool engaged : {false, true}) {
                const auto view = recordingPresentation(follow, engaged, status);
                const auto expected = status == Status::error ? RecordIndicator::error
                                    : !engaged ? RecordIndicator::idle
                                    : status == Status::recording ? RecordIndicator::recording
                                    : RecordIndicator::waiting;
                if (view.indicator != expected) return EXIT_FAILURE;
                if (status != Status::error && std::strstr(view.label, follow ? "Follow" : "Free") == nullptr)
                    return EXIT_FAILURE;
            }
        }
    }
    const auto enDash = std::string("My Song \xE2\x80\x93 Live Loops");
    const auto emDash = std::string("Draft \xE2\x80\x94 Mixer");
    struct Case { const char *title; const char *expect; };
    const Case titles[] = {
        {"TORUS - Tracks", "TORUS"},
        {"My Song - Mixer", "My Song"},
        {"Untitled - Tracks", "Untitled"},
        {"Song - Draft - Tracks", "Song - Draft"},
        {"My Song*", "My Song"},
        {"SketchTape", ""},
        {"Stereo Out: SketchTape", ""},
        {"Tracks", ""},
        {"Preferences", ""},
        {"Saturday Session", "Saturday Session"},
        {"  Hello  ", "Hello"},
        {"", ""},
    };
    for (auto item : titles)
        if (projectNameFromLogicTitle(item.title) != item.expect)
            return EXIT_FAILURE;
    if (projectNameFromLogicTitle(enDash) != "My Song" || projectNameFromLogicTitle(emDash) != "Draft")
        return EXIT_FAILURE;
    const auto openProject =
        "/Users/me/Music/Logic/2026-12-03 -fretless scary violin waltz solo.logicx/Media/Audio Files/Take.wav";
    const auto libraryProject =
        "/Users/me/Music/Logic Pro Library.bundle/Projects/Templates/01 Hip Hop.logicx/Contents/Info.plist";
    if (projectNameFromLogicPackagePath(openProject) != "2026-12-03 -fretless scary violin waltz solo")
        return EXIT_FAILURE;
    if (!projectNameFromLogicPackagePath(libraryProject).empty())
        return EXIT_FAILURE;
    if (!projectNameFromLogicPackagePath("/tmp/notes.txt").empty())
        return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
