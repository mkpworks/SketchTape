#pragma once
#include "Recorder.h"

namespace sketch {
enum class TimingSource { fallback, retained, host };
struct MusicalSegment {
    Frame first = 0;
    double bpm = 120;
    int numerator = 4, denominator = 4;
    TimingSource source = TimingSource::fallback;
    double measuresPerFrame(double rate) const {
        return bpm * denominator / (240.0 * numerator * rate);
    }
};
struct MusicalTarget {
    Frame frame;
    double actual;
    bool clamped;
    TimingSource source;
};
MusicalTarget shiftMeasures(const std::vector<MusicalSegment> &, double rate, Frame origin, double measures);
std::vector<MusicalSegment> readMusicalMap(const Path &);
uint64_t hostNanos();
std::string bootIdentifier();
} // namespace sketch
