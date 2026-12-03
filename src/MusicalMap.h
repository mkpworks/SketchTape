#pragma once
#include "Recorder.h"

namespace sketch {
enum class TimingSource { fallback, retained, host };
struct MusicalSegment {
    Frame first = 0;
    double bpm = 120;
    int numerator = 4, denominator = 4;
    TimingSource source = TimingSource::fallback;
};
std::vector<MusicalSegment> readMusicalMap(const Path &);
uint64_t hostNanos();
uint64_t wallClockNs();
std::string bootIdentifier();
} // namespace sketch
