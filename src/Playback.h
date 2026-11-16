#pragma once
#include "Recorder.h"
#include <algorithm>

namespace sketch {

// Pure helper for Play when the head sits on the last frame of a range.
inline Frame playStartFrame(Frame playhead, Frame rangeFirst, Frame rangeEnd, double rate,
                            double rewindSeconds = 30.0) {
    if (rangeEnd <= rangeFirst)
        return rangeFirst;
    const Frame end = rangeEnd;
    if (playhead < end)
        return std::clamp(playhead, rangeFirst, end - 1);
    const Frame rewind = std::max<Frame>(0, Frame(std::llround(rewindSeconds * rate)));
    if (rewind == 0 || end - rangeFirst <= rewind)
        return rangeFirst;
    return end - rewind;
}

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

// Loop playback stays inside the selection. A playhead outside that selection
// starts at its first frame. With looping off, a playhead inside the selection
// plays the selection, and a playhead outside plays the rest of the tape.
inline PlaybackCue playbackCue(Frame playhead, Range selection, Frame tapeFrames, bool loop, double rate) {
    tapeFrames = std::max<Frame>(0, tapeFrames);
    const bool selected = selection.end > selection.first;
    Range bounds = selected ? selection : Range{0, tapeFrames};
    bounds.first = std::clamp(bounds.first, Frame{0}, tapeFrames);
    bounds.end = std::clamp(bounds.end, bounds.first, tapeFrames);
    auto contains = [](Range region, Frame frame) {
        return frame >= region.first && frame < region.end;
    };
    if (loop && bounds.end > bounds.first)
        return {bounds, contains(bounds, playhead) ? playhead : bounds.first};
    if (selected && contains(bounds, playhead))
        return {bounds, playhead};
    if (tapeFrames <= 0)
        return {};
    Frame start = playhead;
    if (!contains(Range{0, tapeFrames}, start))
        start = playStartFrame(std::max(playhead, tapeFrames), 0, tapeFrames, rate);
    return {Range{0, tapeFrames}, start};
}

// The play button starts on the sample under the playhead and continues through
// the recording. The leader and any other frame outside the recording have no
// audio, so playback starts at the first sample instead.
inline PlaybackCue playTransportCue(Frame playhead, Frame tapeFrames) {
    tapeFrames = std::max<Frame>(0, tapeFrames);
    if (tapeFrames <= 0)
        return {};
    const Frame start = playhead >= 0 && playhead < tapeFrames ? playhead : 0;
    return {Range{0, tapeFrames}, start};
}

} // namespace sketch
