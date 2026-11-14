#pragma once
#include "Preview.h"
#include "MarkerEdits.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
class Tape final : public juce::AudioProcessor, private juce::Timer {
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
    void trashRecording(const sketch::Path &);
    bool recordingEngaged() const { return recorder.busy() && !recorder.isPaused(); }
    std::optional<sketch::Frame> addMarker();
    std::optional<sketch::MarkResult> addShiftedMarker(int measures);
    bool editHistory(bool redo);
    std::string markerError;
    juce::String videoMode = "desktop", desktopMode = "region", cameraDevice;
    juce::int64 captureDisplay = 0;
    int backwardMeasures = 10, forwardMeasures = 2;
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
        return "Sketch Tape";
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
    std::string hostName;
    sketch::Path selected;
    sketch::Range range;
    sketch::Frame pin = -1;
    bool markerSpace = true;
    juce::KeyPress markerHotkey;
    uint64_t markerRevision = 0;
    double minutes = 60, timecodeOrigin = 3600;
    std::atomic<double> beat{NAN}, bar{NAN};
    std::atomic<int> meterNum{0}, meterDen{0};

  private:
    struct MidiMarkerDispatch;
    void processMidiMarks();
    void timerCallback() override;
    void stopRecorder();
    void settlePending(bool ended);
    bool trackingPending = false;
    std::vector<sketch::Frame> pendingStops;
    std::atomic<bool> hostTransportStopped{false};
    juce::String markerMidiDevice;
    std::shared_ptr<MidiMarkerDispatch> midiDispatch;
};
