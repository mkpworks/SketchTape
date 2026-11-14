#pragma once
#include "Recorder.h"
#include <cstdio>
namespace sketch {
void journalFlag(const Path &, Frame, Timing, int hostOffset);
void trashRecording(const Path &);
class Storage {
  public:
    Storage(const Path &, const Settings &);
    ~Storage();
    void append(const float *, int frames, Timing, bool gap);
    void checkpoint(bool finished, const std::string &reason = {});
    Frame frames = 0;

  private:
    Path folder;
    Settings spec;
    std::string id, created, zone, clockBoot;
    int utcOffsetSeconds = 0;
    FILE *audio = nullptr, *journal = nullptr, *passes = nullptr, *music = nullptr, *clock = nullptr, *lease = nullptr;
    Frame lastClockFrame = -1;
    uint64_t previousClockEnd = 0;
    Timing previous;
    int previousCount = 0;
    Frame passStart = 0;
    bool inPass = false, startPartial = false;
    double locator = NAN;
    std::array<Peak, 48> peakBins{};
    std::array<FILE *, 48> peakFiles{};
    Peak pendingPeak;
    void closePass(Frame, bool);
    void beginPass(Frame, bool, double);
    void addPeak(Peak, int);
};
} // namespace sketch
