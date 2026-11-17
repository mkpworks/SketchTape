#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace sketch {

enum class Edition : uint8_t { Free = 0, Pro = 1 };

enum class Feature : uint64_t {
    Recording = 1ULL << 0,
    Playback = 1ULL << 1,
    Markers = 1ULL << 2,
    MarkerEditing = 1ULL << 3,
    LibraryBrowser = 1ULL << 4,
    LibrarySearch = 1ULL << 5,
    Metadata = 1ULL << 6,
    Images = 1ULL << 7,
    AudioExport = 1ULL << 8,
    WavPackArchive = 1ULL << 9,
    AacExport = 1ULL << 10,
    MusicPlaylistExport = 1ULL << 11,
    StorageProtection = 1ULL << 12,
    VideoCapture = 1ULL << 13,
};

struct FeatureInfo {
    Feature feature;
    const char *id;
    const char *name;
    const char *description;
};

inline constexpr FeatureInfo kFeatureRegistry[] = {
    {Feature::Recording, "recording", "Recording", "Capture audio into a tape"},
    {Feature::Playback, "playback", "Playback", "Audition recorded audio"},
    {Feature::Markers, "markers", "Markers", "Place markers while recording or reviewing"},
    {Feature::MarkerEditing, "markerEditing", "Marker editing", "Rename, colour, undo, and redo markers"},
    {Feature::LibraryBrowser, "libraryBrowser", "Library browser", "Browse stored recordings"},
    {Feature::LibrarySearch, "librarySearch", "Library search", "Search the recording catalog"},
    {Feature::Metadata, "metadata", "Metadata", "Edit titles, notes, tags, and status"},
    {Feature::Images, "images", "Images", "Attach still images to projects and recordings"},
    {Feature::AudioExport, "audioExport", "Audio export", "Export WAV selections"},
    {Feature::WavPackArchive, "wavPackArchive", "WavPack archive", "Lossless archive replacement"},
    {Feature::AacExport, "aacExport", "AAC export", "Create listening AAC copies"},
    {Feature::MusicPlaylistExport, "musicPlaylistExport", "Music playlist export", "Send copies to Apple Music"},
    {Feature::StorageProtection, "storageProtection", "Storage protection", "Disk space thresholds and reserves"},
    {Feature::VideoCapture, "videoCapture", "Video capture", "Record camera and screen with the audio take"},
};

inline constexpr uint64_t kAllFeatures =
    uint64_t(Feature::Recording) | uint64_t(Feature::Playback) | uint64_t(Feature::Markers) |
    uint64_t(Feature::MarkerEditing) | uint64_t(Feature::LibraryBrowser) | uint64_t(Feature::LibrarySearch) |
    uint64_t(Feature::Metadata) | uint64_t(Feature::Images) | uint64_t(Feature::AudioExport) |
    uint64_t(Feature::WavPackArchive) | uint64_t(Feature::AacExport) | uint64_t(Feature::MusicPlaylistExport) |
    uint64_t(Feature::StorageProtection) | uint64_t(Feature::VideoCapture);

inline constexpr uint64_t kProOnlyFeatures = uint64_t(Feature::VideoCapture);
inline constexpr uint64_t kFreeFeatures = kAllFeatures & ~kProOnlyFeatures;
inline constexpr uint64_t kProFeatures = kFreeFeatures | kProOnlyFeatures;

enum class EditionOverride : uint8_t { None = 0, Free = 1, Pro = 2 };

class FeatureManager {
    std::atomic<Edition> edition{Edition::Free};
    std::atomic<EditionOverride> override_{EditionOverride::None};
    std::atomic<uint64_t> enabled{kFreeFeatures};

    void refresh() {
        const auto o = override_.load(std::memory_order_relaxed);
        Edition e = edition.load(std::memory_order_relaxed);
        if (o == EditionOverride::Free)
            e = Edition::Free;
        else if (o == EditionOverride::Pro)
            e = Edition::Pro;
#if defined(SKETCHTAPE_DEVELOPMENT)
        if (o == EditionOverride::None) {
            enabled.store(kAllFeatures, std::memory_order_relaxed);
            return;
        }
#endif
        enabled.store(e == Edition::Pro ? kProFeatures : kFreeFeatures, std::memory_order_relaxed);
    }

  public:
    static FeatureManager &shared() {
        static FeatureManager manager;
        return manager;
    }

    Edition getEdition() const { return edition.load(std::memory_order_relaxed); }
    void setEdition(Edition value) {
        edition.store(value, std::memory_order_relaxed);
        refresh();
    }
    bool isPro() const { return getEdition() == Edition::Pro || override_.load() == EditionOverride::Pro; }
    uint64_t getEnabledFeatures() const { return enabled.load(std::memory_order_relaxed); }
    bool hasFeature(Feature feature) const {
        return (getEnabledFeatures() & uint64_t(feature)) != 0;
    }
    void setOverride(EditionOverride value) {
#if defined(SKETCHTAPE_DEVELOPMENT)
        override_.store(value, std::memory_order_relaxed);
        refresh();
#else
        (void)value;
#endif
    }
    EditionOverride getOverride() const { return override_.load(std::memory_order_relaxed); }

    std::string productNameForEdition() const {
        return std::string("SketchTape ") + (isPro() ? "Pro" : "Free");
    }

    static std::vector<FeatureInfo> allFeatures() {
        return {std::begin(kFeatureRegistry), std::end(kFeatureRegistry)};
    }

    FeatureManager() { refresh(); }
};

inline bool hasFeature(Feature feature) { return FeatureManager::shared().hasFeature(feature); }

} // namespace sketch
