#pragma once
#include "MusicalMap.h"
#include <optional>

namespace sketch {
enum class MarkState { resolved, pending, unresolved, canceled };
struct MarkResult {
    Frame frame = 0;
    MarkState state = MarkState::resolved;
    bool clamped = false;
    TimingSource source = TimingSource::host;
};
std::optional<MarkResult> createMarker(const Path &, Frame origin, int measures, Frame available,
                                       double rate, bool live);
void updatePendingMarks(const Path &, Frame committed, double rate, bool ended,
                        std::optional<Frame> originsBefore = {});
void recoverPendingMarks(const Path &);
std::vector<Marker> pendingMarkers(const Path &);
bool stepMarkerHistory(const Path &, bool redo);
std::pair<bool, bool> markerHistory(const Path &);
void moveMarker(const Path &, size_t id, Frame);
void annotateMarker(const Path &, size_t id, std::string notes, std::string colour);
void cancelMarker(const Path &, size_t id);

struct Idea {
    std::string id, title, tags;
    Range range;
    bool favorite = false;
    std::vector<std::string> assets, markers;
};
void saveIdea(const Path &, Range, const std::string &title, const std::string &tags,
              bool favorite, const std::string &id = {});
std::vector<Idea> readIdeas(const Path &);
void linkIdeaAsset(const Path &, const std::string &ideaId, const std::string &assetId, bool link);
} // namespace sketch
