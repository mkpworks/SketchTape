#pragma once
#include "../domain/Types.h"
#include <functional>
#include <string>
#include <vector>

namespace sketch::analyzers {

struct AnalyzerDescriptor {
    std::string id;
    std::string displayName;
    std::string version;
    bool available = false;
};

struct Observation {
    std::string label;
    std::string kind; // key, tempo, instrument, sound_class, dsp_metric
    double confidence = -1; // <0 if unavailable
    domain::Frame startFrame = 0;
    domain::Frame endFrame = 0;
    double value = 0;
    std::string units;
    std::string analyzerId;
    std::string modelVersion;
    std::string sourceKind; // music_understanding | sound_analysis | dsp | user
};

struct AnalysisResult {
    std::string assetId;
    std::string analyzerId;
    std::string status; // completed | failed | cancelled | unavailable
    std::string error;
    std::vector<Observation> observations;
};

using ProgressFn = std::function<void(double)>;

struct Analyzer {
    virtual ~Analyzer() = default;
    virtual AnalyzerDescriptor descriptor() const = 0;
    virtual AnalysisResult analyze(const std::string &assetId, const std::string &audioPath,
                                   ProgressFn progress, bool *cancelled) = 0;
};

std::vector<AnalyzerDescriptor> registry();
AnalysisResult runDspMetrics(const std::string &assetId, const std::string &audioPath);
AnalysisResult runSoundAnalysisStub(const std::string &assetId, const std::string &audioPath);
AnalysisResult runMusicUnderstandingStub(const std::string &assetId, const std::string &audioPath);

} // namespace sketch::analyzers
