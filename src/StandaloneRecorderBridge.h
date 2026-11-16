#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef void *SketchStandaloneRecorder;
SketchStandaloneRecorder sketch_standalone_recorder_create(void);
void sketch_standalone_recorder_destroy(SketchStandaloneRecorder);
/// follow is forced off for standalone regardless of saved state.
int sketch_standalone_recorder_start(SketchStandaloneRecorder, const char *root, const char *label,
                                     const char *projectId, double rate, int channels);
void sketch_standalone_recorder_stop(SketchStandaloneRecorder);
void sketch_standalone_recorder_finish(SketchStandaloneRecorder);
void sketch_standalone_recorder_set_paused(SketchStandaloneRecorder, int paused);
int sketch_standalone_recorder_busy(SketchStandaloneRecorder);
int sketch_standalone_recorder_capturing(SketchStandaloneRecorder);
long long sketch_standalone_recorder_elapsed(SketchStandaloneRecorder);
const char *sketch_standalone_recorder_folder(SketchStandaloneRecorder);
const char *sketch_standalone_recorder_error(SketchStandaloneRecorder);
/// Push one planar float block (channel pointers). channels must match the open take.
void sketch_standalone_recorder_process(SketchStandaloneRecorder, const float *left, const float *right,
                                        int channels, int frames, double sampleRate);

#ifdef __cplusplus
}
#endif
