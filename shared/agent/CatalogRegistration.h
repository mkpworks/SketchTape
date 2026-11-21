#pragma once
#include <string>

namespace sketch::agent {

enum class RegistrationOutcome {
    RegisteredLive = 0, // agent accepted
    Spooled = 1,        // durable spool (+ optional local enroll)
    Skipped = 2,        // nothing to register
    Failed = 3,
};

// After audio is finalized on disk: try the Mac library agent, else durable spool.
// Never call from the real-time audio callback. Safe after Recorder::stop()/finish().
RegistrationOutcome registerFinalizedRecording(const std::string &libraryRoot,
                                               const std::string &tapePath,
                                               const std::string &titleHint = {});

} // namespace sketch::agent

extern "C" {
// C bridge for AU / Swift. Returns 0 live, 1 spooled, 2 skipped, 3 failed.
int sketch_register_finalized_recording(const char *libraryRoot, const char *tapePath,
                                        const char *titleHint);
}
