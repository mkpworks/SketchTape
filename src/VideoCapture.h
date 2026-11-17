#pragma once
#include "VideoClock.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace sketch {

enum class VideoSourceKind : uint8_t { Screen = 0, Camera = 1, ScreenAndCamera = 2 };

enum class VideoCaptureStatus : uint8_t {
    Off = 0,
    Ready = 1,
    Recording = 2,
    Finalizing = 3,
    Attention = 4,
};

struct VideoSetup {
    bool enabled = false;
    VideoSourceKind source = VideoSourceKind::Screen;
    int screenFps = 5;
    int cameraFps = 30;
    int resolution = 720; // 480, 720, 1080, 0 = Original
    std::string cameraDeviceId;
    int64_t displayId = 0;
    double regionX = 0.1, regionY = 0.1, regionW = 0.5, regionH = 0.5; // normalized top-left origin
};

struct CameraInfo {
    std::string id;
    std::string name;
};

struct PreviewFrame {
    std::vector<uint8_t> jpeg;
    int width = 0;
    int height = 0;
    Frame tapeFrame = -1;
    double mediaSeconds = 0;
};

class VideoCapture {
  public:
    VideoCapture();
    ~VideoCapture();

    void setSetup(VideoSetup);
    VideoSetup setup() const;

    VideoCaptureStatus status() const { return status_.load(); }
    std::string statusText() const;
    std::string attention() const;

    /// Opens the region overlay on the selected display. Returns false if cancelled or unavailable.
    bool selectCaptureArea();

    std::vector<CameraInfo> cameras() const;
    bool requestPermissions(bool screen, bool camera);

    /// Start writers for the open take. Safe from the message thread only.
    bool start(const Path &tape, const std::string &recordingId, double sampleRate);
    void setPaused(bool);
    void stop(); // finalize asynchronously
    void panicStop();

    bool hasPackage(const Path &tape) const;
    bool loadPreview(const Path &tape, Frame sample, PreviewFrame &out) const;
    PreviewFrame livePreview() const;

    void setStatusListener(std::function<void()>);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    mutable std::mutex mutex;
    VideoSetup setup_;
    std::atomic<VideoCaptureStatus> status_{VideoCaptureStatus::Off};
    std::string attentionMessage;
    std::function<void()> listener;
    void setStatus(VideoCaptureStatus, std::string message = {});
    void notify();
};

inline const char *videoSourceLabel(VideoSourceKind kind) {
    switch (kind) {
    case VideoSourceKind::Camera:
        return "Camera";
    case VideoSourceKind::ScreenAndCamera:
        return "Screen and camera";
    case VideoSourceKind::Screen:
    default:
        return "Selected screen area";
    }
}

inline bool setupUsesScreen(const VideoSetup &s) {
    return s.enabled && (s.source == VideoSourceKind::Screen || s.source == VideoSourceKind::ScreenAndCamera);
}
inline bool setupUsesCamera(const VideoSetup &s) {
    return s.enabled && (s.source == VideoSourceKind::Camera || s.source == VideoSourceKind::ScreenAndCamera);
}

} // namespace sketch
