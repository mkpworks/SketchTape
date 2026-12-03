#include "MusicalMap.h"
#import <Foundation/Foundation.h>
#include <mach/mach_time.h>
#include <sys/sysctl.h>
#include <ctime>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace sketch {
namespace {
uint64_t nanos(uint64_t ticks) {
    static const auto timebase = [] { mach_timebase_info_data_t info{}; mach_timebase_info(&info); return info; }();
    return uint64_t(__uint128_t(ticks) * timebase.numer / timebase.denom);
}
}
uint64_t hostNanos() { return nanos(mach_absolute_time()); }
uint64_t wallClockNs() {
    timespec wall{};
    if (clock_gettime(CLOCK_REALTIME, &wall) != 0)
        return 0;
    return uint64_t(wall.tv_sec) * 1000000000ull + uint64_t(wall.tv_nsec);
}
std::string bootIdentifier() {
    // Some hosting sandboxes deny kern.bootsessionuuid. Continuous Mach time includes sleep.
    timespec wall{};
    clock_gettime(CLOCK_REALTIME, &wall);
    const auto epoch = std::llround(wall.tv_sec + wall.tv_nsec / 1e9 - nanos(mach_continuous_time()) / 1e9);
    return "epoch:" + std::to_string(epoch);
}

std::vector<MusicalSegment> readMusicalMap(const Path &path) {
    std::vector<MusicalSegment> result;
    MusicalSegment last;
    try {
        const auto i = inspect(path);
        last.bpm = i.fallbackTempo; last.numerator = i.fallbackNumerator; last.denominator = i.fallbackDenominator;
    } catch (...) {}
    auto add = [&](Frame frame, double bpm, int num, int den, bool playing) {
        if (frame < 0 || (!result.empty() && frame < last.first))
            return;
        auto m = last;
        m.first = frame;
        const bool tempo = std::isfinite(bpm) && bpm >= 1 && bpm <= 1000;
        const bool meter = num > 0 && num <= 128 && den > 0 && den <= 128;
        if (tempo) m.bpm = bpm;
        if (meter) { m.numerator = num; m.denominator = den; }
        m.source = tempo && meter && playing ? TimingSource::host
                   : tempo || meter || last.source != TimingSource::fallback ? TimingSource::retained
                                                                              : TimingSource::fallback;
        if (result.empty() || m.bpm != last.bpm || m.numerator != last.numerator ||
            m.denominator != last.denominator || m.source != last.source) {
            if (!result.empty() && result.back().first == frame)
                result.back() = m;
            else
                result.push_back(m);
            last = m;
        }
    };
    std::ifstream compact(path / "music.map");
    if (compact) {
        std::string line;
        while (std::getline(compact, line) && !compact.eof()) {
            std::istringstream row(line);
            Frame frame; double bpm; int n, d, playing;
            if (row >> frame >> bpm >> n >> d >> playing)
                add(frame, bpm, n, d, playing != 0);
        }
    } else {
        std::ifstream legacy(path / "timing.jsonl");
        std::string line;
        while (std::getline(legacy, line) && !legacy.eof()) {
            @autoreleasepool {
                NSData *data = [NSData dataWithBytes:line.data() length:line.size()];
                id obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                if (![obj isKindOfClass:NSDictionary.class]) continue;
                NSDictionary *d = obj;
                if (![@[@"timing", @"discontinuity"] containsObject:d[@"event"] ?: @""]) continue;
                NSArray *meter = [d[@"meter"] isKindOfClass:NSArray.class] ? d[@"meter"] : nil;
                auto numeric = [](id x) { return [x isKindOfClass:NSNumber.class] ? [x doubleValue] : 0.; };
                add(numeric(d[@"frame"]), numeric(d[@"bpm"]), meter.count == 2 ? numeric(meter[0]) : 0,
                    meter.count == 2 ? numeric(meter[1]) : 0, numeric(d[@"playing"]));
            }
        }
    }
    return result;
}
} // namespace sketch
