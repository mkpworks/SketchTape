#pragma once
#include "Brand.h"
#include "Features.h"
#include "HostProject.h"
#include "License.h"
#include "MarkerEdits.h"
#include "Preview.h"
#include "VideoCapture.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
class Tape final : public juce::AudioProcessor {
  public:
    Tape();
    ~Tape() override;
    bool isBusesLayoutSupported(const BusesLayout &) const override;
    void prepareToPlay(double, int) override;
    void releaseResources() override;
    void reset() override {
        hostTransportStopped = false;
        recorder.interrupt();
        preview.cancel();
    }
    void processBlock(juce::AudioBuffer<float> &, juce::MidiBuffer &) override;
    void processBlockBypassed(juce::AudioBuffer<float> &, juce::MidiBuffer &) override {
        reset();
    }
    void updateTrackProperties(const TrackProperties &) override;
    void toggleCapture();
    void toggleRecording();
    void newRecording();
    void panic();
    void trashRecording(const sketch::Path &);
    bool recordingEngaged() const { return recorder.busy() && !recorder.isPaused(); }
    std::optional<sketch::Frame> addMarker();
    bool editHistory(bool redo);
    // Kept only so older project state that stored videoMode still loads.
    juce::String videoMode = "desktop", desktopMode = "region", cameraDevice;
    juce::int64 captureDisplay = 0;
    sketch::VideoSetup videoSetup;
    sketch::VideoCapture videoCapture;
    void syncVideoCapture();
    void setMarkerMidiDevice(juce::String id);
    juce::String getMarkerMidiDevice();
    bool isPreviewOnlyPlaying() const {
        return hostTransportStopped.load() && preview.playing.load() && !preview.paused.load();
    }
    sketch::Frame playhead() const {
        const auto previewFrame = preview.position.load();
        if (previewFrame >= 0)
            return previewFrame;
        if (selected == recorder.folder() && recorder.elapsed() > 0)
            return recorder.elapsed() - 1;
        return std::max<sketch::Frame>(0, range.first);
    }
    const juce::String getName() const override {
        return sketch::brand::productName;
    }
    bool acceptsMidi() const override {
        return false;
    }
    bool producesMidi() const override {
        return false;
    }
    double getTailLengthSeconds() const override {
        return 0;
    }
    int getNumPrograms() override {
        return 1;
    }
    int getCurrentProgram() override {
        return 0;
    }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override {
        return {};
    }
    void changeProgramName(int, const juce::String &) override {}
    bool hasEditor() const override {
        return true;
    }
    juce::AudioProcessorEditor *createEditor() override;
    void getStateInformation(juce::MemoryBlock &) override;
    void setStateInformation(const void *, int) override;
    sketch::Recorder recorder;
    sketch::Preview preview;
    std::recursive_mutex controls;
    sketch::Settings settings;
    std::string hostName, hostProject;
    // Set when the user edits the project field. An empty label then stays empty
    // instead of following the Logic project again. Legacy state with a saved label
    // is treated as an override.
    bool sessionLabelOverridden = false;
    std::string activeProjectName() const {
        if (sessionLabelOverridden || !settings.sessionLabel.empty())
            return settings.sessionLabel;
        return hostProject;
    }
    sketch::Path selected;
    sketch::Range range;
    sketch::Frame pin = -1;
    bool markerSpace = true;
    juce::KeyPress markerHotkey;
    uint64_t markerRevision = 0;
    double minutes = 60, timecodeOrigin = 3600;

  private:
    struct MidiMarkerDispatch;
    void processMidiMarks();
    // Off the audio thread only: agent register or durable spool after finalize.
    void publishFinalizedTake(const sketch::Path &tapeFolder);
    std::atomic<bool> hostTransportStopped{false};
    juce::String markerMidiDevice;
    std::shared_ptr<MidiMarkerDispatch> midiDispatch;
};
