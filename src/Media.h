#pragma once
#include "Recorder.h"
#include <functional>
namespace sketch {
// Every decoder operates in original tape-frame coordinates. Never called by the render thread.
class MediaReader {
  public:
    MediaReader(const Path &, const Info &, bool acquireLease = true);
    ~MediaReader();
    int read(Frame first, int count, float *interleaved);
    Frame frames() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
Path currentMedia(const Path &);
// A finalized, exclusive lease is held through verification and durable publication.
// cancelled is checked between bounded encoding/verification blocks.
void archiveLossless(const Path &, bool removeOriginal, const std::function<bool()> &cancelled = {},
                     const std::function<void(double)> &progress = {});
} // namespace sketch
namespace sketch {
// Non-destructive listening export. AAC never replaces the source master here.
void exportAAC(const Path &folder, const Path &destination, int bitrate = 256000);
} // namespace sketch
