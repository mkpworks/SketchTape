#pragma once
#include "Recorder.h"
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace sketch {

struct ClockPoint {
    Frame frame = 0;
    double hostSeconds = 0;
    bool hostClock = false;
    bool discontinuity = false;
    double priorEnd = 0;
    double wallSeconds = NAN; // Unix time when this anchor was captured. NAN on older tapes.
};

struct ClockSpan {
    Frame frame = 0;
    double start = 0;
    double end = 0;
    double rate = 0;
    Frame frameAt(double hostSeconds) const;
    double hostAt(Frame sample) const;
};

std::vector<ClockPoint> readClockMap(const Path &);
std::vector<ClockSpan> clockSpans(const std::vector<ClockPoint> &, double rate, Frame endFrame);
std::optional<Frame> sampleAtHost(const std::vector<ClockSpan> &, double hostSeconds);
std::optional<double> hostAtSample(const std::vector<ClockSpan> &, Frame sample);
// Time of day, in Unix seconds, for a tape frame. Uses stored wall anchors, then createdUTC plus host time.
std::optional<double> wallAtSample(const std::vector<ClockPoint> &, double rate, Frame sample);
std::optional<double> wallTimeAt(const Path &tape, Frame sample, double rate, const std::string &createdUTC);

/// Linear map from a video source presentation time into host-clock seconds.
/// t = a * sourcePTS + b, measured from first/last anchors.
struct VideoTimeMap {
    double firstHost = 0;
    double lastHost = 0;
    double mediaLast = 0;
    bool valid() const { return mediaLast > 0 && lastHost > firstHost; }
    double hostAtMedia(double mediaSeconds) const;
    double mediaAtHost(double hostSeconds) const;
};

std::optional<Frame> sampleForVideoTime(const Path &tape, const VideoTimeMap &, double mediaSeconds);
std::optional<double> videoTimeForSample(const Path &tape, const VideoTimeMap &, Frame sample);

struct VideoManifestSource {
    std::string id, type, path, codec, status;
    int width = 0, height = 0;
    double requestedRate = 0, observedRate = 0;
    VideoTimeMap map;
    bool incomplete = false;
};

struct VideoManifest {
    int version = 1;
    std::string recordingId, clockBoot, status;
    double sampleRate = 0;
    Frame sampleCount = 0;
    std::vector<VideoManifestSource> sources;
};

bool loadVideoManifest(const Path &tape, VideoManifest &);
bool writeVideoManifest(const Path &tape, const VideoManifest &);
Path videoPackage(const Path &tape);
bool reconcileVideoManifest(const Path &tape);

} // namespace sketch
