#pragma once
#include "Recorder.h"
#include <algorithm>

namespace sketch {

// A host rate of 0 means the processor has not been prepared yet. Seeking must
// still work; audible preview waits until a known rate actually disagrees.
inline bool previewRatesMatch(double hostRate, double tapeRate) {
    if (!(tapeRate > 0.0))
        return false;
    if (!(hostRate > 0.0))
        return true;
    const double delta = hostRate > tapeRate ? hostRate - tapeRate : tapeRate - hostRate;
    return delta < 1.0;
}

struct PlaybackCue {
    Range range{};
    Frame start = 0;
};

// Return-to-start uses a real selection only. A point or empty range is not one,
// so the control lands on the first sample of the recording.
inline Frame returnToStartFrame(Range selection, Frame tapeFrames) {
    tapeFrames = std::max<Frame>(0, tapeFrames);
    if (tapeFrames <= 0)
        return 0;
    const Frame last = tapeFrames - 1;
    if (selection.end > selection.first)
        return std::clamp(selection.first, Frame{0}, last);
    return 0;
}

// One rule for Play, seek, and the loop checkbox.
// A selected loop is only a real range (end > first). A click point is not a loop.
// From stopped (resume = false): loop on starts at the region start; loop off starts
// under the playhead and stops at the end of the tape. Play at the end of the tape
// wraps to the loop start, or the first sample when there is no loop.
// While playing (resume = true): stay inside the same region; a seek outside a
// checked loop jumps to that loop's start.
inline PlaybackCue playbackCue(Frame playhead, Range selection, Frame tapeFrames, bool loop,
                               bool resume = false) {
    tapeFrames = std::max<Frame>(0, tapeFrames);
    if (tapeFrames <= 0)
        return {};
    const bool selected = selection.end > selection.first;
    auto contains = [](Range region, Frame frame) {
        return frame >= region.first && frame < region.end;
    };
    if (loop) {
        Range bounds = selected ? selection : Range{0, tapeFrames};
        bounds.first = std::clamp(bounds.first, Frame{0}, tapeFrames);
        bounds.end = std::clamp(bounds.end, bounds.first, tapeFrames);
        if (bounds.end <= bounds.first)
            return {};
        if (resume && contains(bounds, playhead))
            return {bounds, playhead};
        return {bounds, bounds.first};
    }
    if (contains(Range{0, tapeFrames}, playhead))
        return {Range{0, tapeFrames}, playhead};
    if (resume || playhead < tapeFrames)
        return {};
    const Frame wrap = selected ? std::clamp(selection.first, Frame{0}, tapeFrames - 1) : 0;
    return {Range{0, tapeFrames}, wrap};
}

} // namespace sketch
