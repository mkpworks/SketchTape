#pragma once
#include "Recorder.h"
#include "Media.h"
#include <algorithm>
#include <chrono>
namespace sketch {
// The reader buffers circular audio. The render thread decides at the actual
// selection boundary whether to continue, so disabling loop affects even queued audio.
class Preview {
    struct Block {
        std::array<float, 2048> audio;
        unsigned generation;
        int channels;
        Range range;
        Frame start;
    };
    std::array<Block, 16> ring;
    std::atomic<unsigned> head{0}, tail{0}, generation{0};
    int offset = 0;
    std::atomic<bool> mixing{false};
    std::thread reader;

  public:
    std::atomic<float> gain{0.4f};
    std::atomic<Frame> position{-1};
    std::atomic<bool> playing{false}, paused{false}, loop{true}, readFailed{false};
    ~Preview() {
        stop();
    }
    void cancel() {
        ++generation;
        playing = false;
        paused = false;
        position = -1;
    }
    void stop() {
        cancel();
        if (reader.joinable())
            reader.join();
        while (mixing.load())
            std::this_thread::yield();
        position = -1;
    }
    void play(Path path, Info info, Range r, Frame start = -1) {
        stop();
        r.first = std::clamp<Frame>(r.first, 0, info.frames);
        r.end = std::min(r.end, info.frames);
        if (r.end <= r.first)
            return;
        if (start < r.first || start >= r.end)
            start = r.first;
        unsigned token = generation.load();
        playing = true;
        position = start;
        readFailed = false;
        reader = std::thread([this, path, info, r, start, token] {
            try {
                MediaReader media(path, info);
                Frame pos = start;
                while (token == generation && playing) {
                    auto w = head.load();
                    if (w - tail.load() >= ring.size()) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        continue;
                    }
                    auto &b = ring[w % ring.size()];
                    b.generation = token;
                    b.channels = info.channels;
                    b.start = pos;
                    b.range = r;
                    // Read at most one cycle, using a second read if it straddles the end.
                    int cycleFrames = int(std::min<Frame>(1024, r.end - r.first));
                    int first = int(std::min<Frame>(cycleFrames, r.end - pos));
                    media.read(pos, first, b.audio.data());
                    if (first < cycleFrames)
                        media.read(r.first, cycleFrames - first,
                                    b.audio.data() + first * b.channels);
                    for (int filled = cycleFrames; filled < 1024;) {
                        int n = std::min(filled, 1024 - filled);
                        std::copy_n(b.audio.data(), n * b.channels, b.audio.data() + filled * b.channels);
                        filled += n;
                    }
                    pos = r.first + startOfNext(pos, r, 1024);
                    head = w + 1;
                }
            } catch (...) {
                if (token == generation) {
                    readFailed = true;
                    cancel();
                }
            }
        });
    }
    void mix(float *const *out, int channels, int count) {
        mixing = true;
        struct MixExit {
            std::atomic<bool> &active;
            ~MixExit() {
                active = false;
            }
        } exit{mixing};
        for (int i = 0; i < count;) {
            auto index = tail.load();
            if (index == head.load())
                break;
            auto &b = ring[index % ring.size()];
            if (b.generation != generation || !playing) {
                offset = 0;
                tail = index + 1;
                continue;
            }
            if (paused)
                return;
            Frame pos = b.range.first + startOfNext(b.start, b.range, offset);
            int n = int(std::min<Frame>(std::min(count - i, 1024 - offset), b.range.end - pos));
            float g = gain;
            for (int c = 0; c < channels; ++c)
                for (int j = 0; j < n; ++j)
                    out[c][i + j] += g * b.audio[(offset + j) * b.channels + std::min(c, b.channels - 1)];
            i += n;
            offset += n;
            pos += n;
            if (pos == b.range.end && !loop) {
                position = pos;
                playing = false;
                return;
            }
            position = pos == b.range.end ? b.range.first : pos;
            if (offset == 1024) {
                offset = 0;
                tail = index + 1;
            }
        }
    }

  private:
    static Frame startOfNext(Frame start, Range r, int offset) {
        return (start - r.first + offset) % (r.end - r.first);
    }
};
} // namespace sketch
