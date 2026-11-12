#pragma once
#include "Plugin.h"
#include <juce_video/juce_video.h>

class CapturePanel final : public juce::Component {
  public:
    explicit CapturePanel(Tape &);
    ~CapturePanel() override;
    void snapshot();
    void tick();
    void selectIdea(const std::optional<sketch::Idea> &idea) { selectedIdea = idea; }
    void expanded(bool);
    std::vector<std::pair<sketch::Frame, juce::String>> snapshotPositions() const;
    void showSnapshot(const juce::String &id);
    bool recording() const { return isRecording; }
    juce::String compactStatus() const;
    void resized() override;
    void paint(juce::Graphics &) override;

  private:
    struct Media {
        juce::File file;
        juce::String kind, source, id;
        sketch::Frame frame = -1;
        double firstHost = 0, lastHost = 0, mediaLast = 0;
    };
    struct Anchor {
        sketch::Frame frame;
        double host, prior;
        bool discontinuity;
    };
    void send(const juce::String &, bool withTape = false,
              std::initializer_list<std::pair<juce::Identifier, juce::var>> extra = {});
    void chooseSource(juce::TextButton &, const juce::String &, juce::var);
    void browseMedia();
    void openMedia(const Media &);
    void clearMedia();
    void syncVideo();
    double mediaTime(const Media &, sketch::Frame) const;
    void exportMenu();
    void exportToFile(juce::String);
    std::vector<Media> scan() const;
    void refreshMediaIndex();
    void readSources(const juce::var &);
    Tape &t;
    juce::File root;
    juce::TextButton source{"Desktop"}, desktop{"Region"}, display{"Display"}, camera{"Camera"};
    juce::TextButton configure{"Set Region"}, preview{"Camera Preview"}, start{"Start Video"};
    juce::TextButton review{"Review Media"}, exportButton{"Export Video"};
    juce::Label status;
    juce::ImageComponent image;
    juce::VideoComponent screenVideo{false}, cameraVideo{false};
    std::unique_ptr<juce::FileChooser> chooser;
    juce::var displays, cameras, windows;
    juce::String requestId, responseId, lastCommand, message;
    juce::String selectedWindow;
    std::optional<sketch::Idea> selectedIdea;
    juce::Time lastPreviewWrite;
    juce::int64 window = 0, windowPID = 0;
    bool isRecording = false, wasAvailable = false, isExporting = false, cameraPreviewing = false;
    bool displayMedia = false, videoMode = false;
    double requestTime = 0, elapsed = 0, lastProbe = 0, lastLease = 0, lastMediaProbe = 0, exportProgress = -1;
    std::vector<Media> mediaIndex;
    juce::Time indexedMediaStamp;
    sketch::Path indexedTape;
    sketch::Path mediaTape;
    std::vector<Anchor> anchors;
    std::optional<Media> screen, cam;
    double reviewRate = 0;
    sketch::Frame reviewEnd = 0;
};

bool launchSketchCaptureAgent();
