#include "../../shared/analyzers/AnalyzerContracts.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    auto reg = sketch::analyzers::registry();
    assert(reg.size() >= 3);
    bool dsp = false;
    for (auto &d : reg)
        if (d.id == "dsp.v1")
            dsp = d.available;
    assert(dsp);

    auto dir = std::filesystem::temp_directory_path() / "sketchtape-dsp";
    std::filesystem::create_directories(dir);
    auto path = dir / "tone.f32";
    {
        std::ofstream out(path, std::ios::binary);
        for (int i = 0; i < 2048; ++i) {
            float s = (i % 64 < 32) ? 0.5f : -0.5f;
            out.write(reinterpret_cast<const char *>(&s), sizeof(s));
        }
    }
    auto result = sketch::analyzers::runDspMetrics("asset-1", path.string());
    assert(result.status == "completed");
    assert(result.observations.size() >= 2);

    auto music = sketch::analyzers::runMusicUnderstandingStub("asset-1", path.string());
    assert(music.status == "unavailable");
    auto sound = sketch::analyzers::runSoundAnalysisStub("asset-1", path.string());
    assert(sound.status == "unavailable");

    std::cout << "analyzers ok\n";
    return 0;
}
