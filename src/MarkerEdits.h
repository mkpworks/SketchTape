#pragma once
#include "Recorder.h"
#include <optional>

namespace sketch {
inline constexpr char startMarkerKind[] = "start";
inline bool isStartMarker(const Marker &marker) { return marker.kind == startMarkerKind; }
// name is optional. The kind argument is ignored; start-recording markers are no longer created.
std::optional<Frame> createMarker(const Path &, Frame position, Frame available,
                                  const std::string &name = {}, const std::string &kind = {});
bool stepMarkerHistory(const Path &, bool redo);
std::pair<bool, bool> markerHistory(const Path &);
void moveMarker(const Path &, size_t id, Frame);
void annotateMarker(const Path &, size_t id, std::string notes, std::string colour);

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
