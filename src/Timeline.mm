// Read the existing ordered timing journal in place, including tapes from 0.1.
// Binary search by byte offset avoids keeping an hour's observations in memory.
#include "Recorder.h"
#import <Foundation/Foundation.h>
#include <algorithm>
#include <fstream>
namespace sketch {
namespace {
NSDictionary *entry(const std::string &line) {
    auto *data = [NSData dataWithBytes:line.data() length:line.size()];
    id value = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    return [value isKindOfClass:NSDictionary.class] ? value : nil;
}
Frame previousLine(std::ifstream &file, Frame start) {
    char bytes[1024];
    Frame end = start - 1;
    while (end > 0) {
        Frame first = std::max<Frame>(0, end - Frame(sizeof(bytes)));
        file.clear();
        file.seekg(first);
        file.read(bytes, end - first);
        for (Frame i = end - first; i > 0; --i)
            if (bytes[i - 1] == '\n')
                return first + i;
        end = first;
    }
    return 0;
}
NSDictionary *timingAt(std::ifstream &file, Frame size, Frame target) {
    Frame low = 0, high = size, match = -1;
    std::string line;
    while (low < high) {
        Frame mid = low + (high - low) / 2;
        file.clear();
        file.seekg(mid);
        if (mid > low)
            std::getline(file, line);
        Frame start = file.tellg();
        if (start < 0 || start >= high || !std::getline(file, line) || file.eof()) {
            high = mid;
            continue;
        }
        auto d = entry(line);
        if (!d || [d[@"frame"] longLongValue] > target) {
            high = mid;
            continue;
        }
        match = start;
        low = file.tellg();
    }
    while (match >= 0) {
        file.clear();
        file.seekg(match);
        std::getline(file, line);
        auto d = entry(line);
        if ([d[@"event"] isEqual:@"timing"] || [d[@"event"] isEqual:@"discontinuity"])
            return d;
        if (match == 0)
            break;
        match = previousLine(file, match);
    }
    return nil;
}
double numeric(id value) {
    return [value isKindOfClass:NSNumber.class] ? [value doubleValue] : NAN;
}
Frame sampleAt(NSDictionary *d, Frame target, double rate) {
    if (![d[@"sample"] isKindOfClass:NSNumber.class])
        return INT64_MIN;
    Frame sample = [d[@"sample"] longLongValue], delta = target - [d[@"frame"] longLongValue];
    if (![d[@"playing"] boolValue])
        return sample;
    NSArray *loc = d[@"locators"];
    if ([d[@"cycle"] boolValue] && [loc count] == 2 && [d[@"bpm"] isKindOfClass:NSNumber.class] &&
        [d[@"beat"] isKindOfClass:NSNumber.class] && [loc[0] isKindOfClass:NSNumber.class] &&
        [loc[1] isKindOfClass:NSNumber.class]) {
        double bpm = [d[@"bpm"] doubleValue], left = [loc[0] doubleValue], right = [loc[1] doubleValue];
        if (bpm > 0 && right > left) {
            double framesPerBeat = 60 * rate / bpm;
            Frame wrap = std::llround((right - [d[@"beat"] doubleValue]) * framesPerBeat);
            Frame length = std::llround((right - left) * framesPerBeat);
            if (wrap >= 0 && delta >= wrap && length > 0)
                return sample + wrap - length + (delta - wrap) % length;
        }
    }
    return sample + delta;
}

struct MeasureGrid {
    double beat, downbeat, length, step;
};
MeasureGrid measureGrid(NSDictionary *d, Frame target, double rate) {
    NSArray *meter = d[@"meter"];
    double numerator = [meter isKindOfClass:NSArray.class] && meter.count == 2 ? numeric(meter[0]) : 0;
    double denominator = numerator > 0 ? numeric(meter[1]) : 0;
    double step = numeric(d[@"bpm"]) / (60 * rate);
    double beat = numeric(d[@"beat"]);
    double downbeat = numeric(d[@"bar"]);
    if (![d[@"playing"] boolValue] || !std::isfinite(beat) || !std::isfinite(downbeat) ||
        !(step > 0 && std::isfinite(step) && numerator > 0 && denominator > 0))
        return {};
    beat += (target - [d[@"frame"] longLongValue]) * step;
    NSArray *locators = d[@"locators"];
    if ([d[@"cycle"] boolValue] && [locators isKindOfClass:NSArray.class] && locators.count == 2) {
        double left = numeric(locators[0]), right = numeric(locators[1]);
        if (right > left && beat >= right)
            beat = left + std::fmod(beat - right, right - left);
    }
    return {beat, downbeat, 4 * numerator / denominator, step};
}

} // namespace
std::vector<Frame> projectFrames(const Path &folder, double rate, const std::vector<Frame> &positions) {
    std::vector<Frame> result(positions.size(), INT64_MIN);
    std::ifstream file(folder / "timing.jsonl", std::ios::binary | std::ios::ate);
    if (!file)
        return result;
    Frame size = file.tellg();
    for (size_t i = 0; i < positions.size(); ++i) {
        @autoreleasepool {
            result[i] = sampleAt(timingAt(file, size, positions[i]), positions[i], rate);
        }
    }
    return result;
}
double recordedTimecodeOrigin(const Path &folder, Frame position) {
    std::ifstream file(folder / "timing.jsonl", std::ios::binary | std::ios::ate);
    if (!file)
        return NAN;
    Frame size = file.tellg();
    @autoreleasepool {
        return numeric(timingAt(file, size, position)[@"timecodeOrigin"]);
    }
}
std::vector<MeasurePoint> nearestMeasures(const Path &folder, double rate, Frame end,
                                          const std::vector<Frame> &positions) {
    std::vector<MeasurePoint> result(positions.size());
    std::ifstream file(folder / "timing.jsonl", std::ios::binary | std::ios::ate);
    if (!file || rate <= 0)
        return result;
    Frame size = file.tellg();
    for (size_t i = 0; i < positions.size(); ++i) {
        @autoreleasepool {
            Frame target = positions[i];
            auto grid = measureGrid(timingAt(file, size, target), target, rate);
            if (!(grid.length > 0))
                continue;
            double index = (grid.beat - grid.downbeat) / grid.length;
            double nearest = std::round(index);
            for (double bar :
                 {nearest, nearest == std::floor(index) ? std::ceil(index) : std::floor(index)}) {
                double beat = grid.downbeat + bar * grid.length;
                double offset = (beat - grid.beat) / grid.step;
                if (!(offset >= -target - .5 && offset <= end - target + .5))
                    continue;
                Frame frame = std::clamp(target + std::llround(offset), Frame(0), end);
                auto actual = measureGrid(timingAt(file, size, frame), frame, rate);
                // A seek, tempo change or loop may cut off the projected boundary.
                if (!(actual.length > 0) || std::abs(actual.beat - beat) > actual.step * 1.1 ||
                    std::abs(std::remainder(beat - actual.downbeat, actual.length)) > actual.step * 1.1)
                    continue;
                // AU supplies the downbeat in PPQ, but not the absolute measure number.
                double number = beat / actual.length;
                result[i] = {frame, std::abs(number - std::round(number)) < 1e-7 ? std::llround(number) + 1
                                                                                 : INT64_MIN};
                break;
            }
        }
    }
    return result;
}
} // namespace sketch
