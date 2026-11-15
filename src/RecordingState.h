#pragma once
#include "Recorder.h"
namespace sketch {
enum class RecordIndicator { idle, waiting, recording, error };
struct RecordingPresentation {
    const char *label;
    RecordIndicator indicator;
};
inline RecordingPresentation recordingPresentation(bool follow, bool engaged, Status status) {
    if (status == Status::error) return {"Recording error", RecordIndicator::error};
    if (!engaged) return {follow ? "Follow · Disarmed" : "Free · Paused", RecordIndicator::idle};
    if (status == Status::recording)
        return {follow ? "Follow · Recording" : "Free · Recording", RecordIndicator::recording};
    return {follow ? "Follow · Armed / Waiting" : "Free · Waiting for audio", RecordIndicator::waiting};
}
}
