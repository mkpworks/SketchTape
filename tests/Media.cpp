#include "Media.h"
#include "Storage.h"
#include <bit>
#include <cstring>
#include <fstream>
#include <iostream>
using namespace sketch;
namespace fs = std::filesystem;
void check(bool ok, const char *m) {
    if (!ok)
        throw std::runtime_error(m);
}
int main() {
    auto root = fs::temp_directory_path() / ("sketch-media-test-" + uuid());
    fs::create_directories(root);
    try {
        for (int channels : {1, 2}) {
            auto tape = root / std::to_string(channels);
            fs::create_directory(tape);
            Settings s;
            s.channels = channels;
            s.rate = 44100;
            s.projectId = uuid();
            std::vector<float> samples(4096 * channels);
            const uint32_t bits[] = {0,          0x80000000, 0x7f800000, 0xff800000, 0x7fc00001,
                                     0x7f800001, 0x00000001, 0x3f800000, 0xc0200000, 0x7f7fffff};
            for (size_t i = 0; i < samples.size(); ++i)
                samples[i] = std::bit_cast<float>(bits[i % 10]);
            {
                Storage writer(tape, s);
                writer.append(samples.data(), 4096, {}, false);
                writer.checkpoint(true);
                bool refused = false;
                try {
                    archiveLossless(tape, true);
                } catch (...) {
                    refused = true;
                }
                check(refused, "Live writer archive was not refused");
            }
            auto id = inspect(tape).id;
            saveMarker(tape, 50);
            bool cancelled = false;
            try {
                archiveLossless(tape, true, [] { return true; });
            } catch (...) {
                cancelled = true;
            }
            check(cancelled && fs::exists(tape / "audio.caf") && !fs::exists(tape / "media-v1.json"),
                  "Cancellation changed master");
            {
                MediaReader reader(tape, inspect(tape));
                bool refused = false;
                try {
                    archiveLossless(tape, true);
                } catch (...) {
                    refused = true;
                }
                check(refused, "Reader lease ignored");
            }
            archiveLossless(tape, true);
            check(!fs::exists(tape / "audio.caf") && fs::exists(tape / "media-v1.json"),
                  "Archive replacement failed");
            auto info = inspect(tape);
            check(info.id == id && info.frames == 4096 && info.channels == channels && hasMarker(tape, 50),
                  "Archive lost identity or markers");
            std::vector<float> decoded(samples.size());
            check(readSamples(tape, info, 0, 4096, decoded.data()) == 4096, "Decode length");
            check(std::memcmp(samples.data(), decoded.data(), samples.size() * 4) == 0, "Float bits changed");
            std::array<float, 16> seek{};
            readSamples(tape, info, 4013, 8, seek.data());
            check(std::memcmp(samples.data() + 4013 * channels, seek.data(), 8 * channels * 4) == 0,
                  "Archive seek inaccurate");
            auto wav = tape / "Exports" / "test.wav";
            exportWave(tape, {0, 4096}, wav);
            std::ifstream f(wav, std::ios::binary);
            std::vector<char> bytes((std::istreambuf_iterator<char>(f)), {});
            check(bytes.size() >= samples.size() * 4, "Missing exported data");
            check(std::memcmp(bytes.data() + bytes.size() - samples.size() * 4, samples.data(),
                              samples.size() * 4) == 0,
                  "WAV export not bit exact");
        }
        auto listening = root / "listening";
        fs::create_directory(listening);
        Settings s;
        s.rate = 48000;
        s.channels = 2;
        {
            Storage storage(listening, s);
            std::vector<float> audio(96000);
            for (size_t i = 0; i < audio.size(); ++i)
                audio[i] = .2f * std::sin(double(i) * .05);
            storage.append(audio.data(), 48000, {}, false);
            storage.checkpoint(true);
        }
        exportAAC(listening, listening / "Exports" / "listening.m4a", 256000);
        check(fs::file_size(listening / "Exports" / "listening.m4a") > 0 &&
                  fs::exists(listening / "audio.caf"),
              "AAC export damaged source");
        fs::remove_all(root);
        std::cout << "Float32 lossless archive, cancellation, active/reader leases, seek, markers and WAV "
                     "round trip passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        fs::remove_all(root);
        return 1;
    }
}
