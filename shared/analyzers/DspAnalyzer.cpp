#include "AnalyzerContracts.h"
#include <cmath>
#include <fstream>
#include <vector>

namespace sketch::analyzers {

AnalysisResult runDspMetrics(const std::string &assetId, const std::string &audioPath) {
    AnalysisResult result;
    result.assetId = assetId;
    result.analyzerId = "dsp.v1";
    // Lightweight file probe: peak/RMS over a bounded prefix of float32 samples if present.
    std::ifstream in(audioPath, std::ios::binary);
    if (!in) {
        result.status = "failed";
        result.error = "Cannot open audio";
        return result;
    }
    std::vector<float> buf(4096);
    in.read(reinterpret_cast<char *>(buf.data()), buf.size() * sizeof(float));
    size_t n = size_t(in.gcount() / sizeof(float));
    if (n == 0) {
        result.status = "completed";
        return result;
    }
    double sumSq = 0;
    float peak = 0;
    for (size_t i = 0; i < n; ++i) {
        float s = buf[i];
        peak = std::max(peak, std::abs(s));
        sumSq += double(s) * double(s);
    }
    double rms = std::sqrt(sumSq / double(n));
    result.observations.push_back(
        {"peak", "dsp_metric", -1, 0, 0, peak, "linear", "dsp.v1", "1", "dsp"});
    result.observations.push_back(
        {"rms", "dsp_metric", -1, 0, 0, rms, "linear", "dsp.v1", "1", "dsp"});
    result.status = "completed";
    return result;
}

AnalysisResult runSoundAnalysisStub(const std::string &assetId, const std::string &) {
    AnalysisResult r;
    r.assetId = assetId;
    r.analyzerId = "soundanalysis.v1";
#if defined(__APPLE__)
    // Full Sound Analysis adapter requires linking SoundAnalysis.framework and availability checks.
    // Report unavailable rather than fabricating labels.
    r.status = "unavailable";
    r.error = "SoundAnalysis adapter pending runtime capability check";
#else
    r.status = "unavailable";
#endif
    return r;
}

AnalysisResult runMusicUnderstandingStub(const std::string &assetId, const std::string &) {
    AnalysisResult r;
    r.assetId = assetId;
    r.analyzerId = "musicunderstanding.v1";
    r.status = "unavailable";
    r.error = "Music Understanding requires a newer SDK/OS; gated behind availability";
    return r;
}

std::vector<AnalyzerDescriptor> registry() {
    return {
        {"dsp.v1", "DSP metrics", "1", true},
        {"soundanalysis.v1", "Apple Sound Analysis", "1", false},
        {"musicunderstanding.v1", "Apple Music Understanding", "1", false},
    };
}

} // namespace sketch::analyzers
