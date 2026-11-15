#include "RecordingState.h"
#include <cstdlib>
#include <cstring>
int main() {
    using namespace sketch;
    for (bool follow : {false, true}) {
        for (auto status : {Status::stopped, Status::armed, Status::recording, Status::waiting, Status::error}) {
            for (bool engaged : {false, true}) {
                const auto view = recordingPresentation(follow, engaged, status);
                const auto expected = status == Status::error ? RecordIndicator::error
                                    : !engaged ? RecordIndicator::idle
                                    : status == Status::recording ? RecordIndicator::recording
                                    : RecordIndicator::waiting;
                if (view.indicator != expected) return EXIT_FAILURE;
                if (status != Status::error && std::strstr(view.label, follow ? "Follow" : "Free") == nullptr)
                    return EXIT_FAILURE;
            }
        }
    }
    return EXIT_SUCCESS;
}
