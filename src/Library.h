#pragma once
#include "Recorder.h"
namespace sketch {
// Control/worker threads only. Throws on malformed metadata and stale revisions.
std::string libraryRequest(const Path &root, const Path &catalog, const std::string &request);
std::string recordingProject(const Path &folder);
struct RecordingAnnotations {
    std::string title, projectName, tags, status;
    bool favorite = false;
};
RecordingAnnotations recordingAnnotations(const Path &);
struct LibraryStorage {
    uint64_t libraryBytes = 0, projectBytes = 0, currentBytes = 0, availableBytes = 0;
};
LibraryStorage measureLibraryStorage(const Path &root, const std::string &projectId, const Path &current);

} // namespace sketch
extern "C" {
char *sketch_library_request(const char *root, const char *catalog, const char *request);
void sketch_library_free(char *);
}
