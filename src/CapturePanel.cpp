#include "CapturePanel.h"
#include "Theme.h"
#include <fstream>
#include <sys/stat.h>

using namespace juce;
using namespace sketch;
using namespace sketch::ui;
namespace {
double now() { return hostNanos() / 1e9; }
bool sameBoot(const String &a, const String &b) {
    return a.startsWith("epoch:") && b.startsWith("epoch:") &&
           std::abs(a.fromFirstOccurrenceOf(":", false, false).getLargeIntValue() -
                    b.fromFirstOccurrenceOf(":", false, false).getLargeIntValue()) <= 2;
}
String bootId() { return String(bootIdentifier()); }
String asText(const var &obj, const char *key) { return obj.getProperty(Identifier(key), {}).toString(); }
var jsonFile(const File &file) { return JSON::parse(file); }
File captureRoot() {
    return File::getSpecialLocation(File::userApplicationDataDirectory)
        .getChildFile("Application Support").getChildFile("Sketch Tape").getChildFile("Capture-v1");
}
}
CapturePanel::CapturePanel(Tape &tape) : t(tape), root(captureRoot()) {
    for (auto *c : std::initializer_list<Component *>{&source, &desktop, &display, &camera, &configure, &preview,
                                                       &start, &review, &exportButton, &status, &image,
                                                       &screenVideo, &cameraVideo})
        addAndMakeVisible(c);
    image.setVisible(false);
    screenVideo.setVisible(false);
    cameraVideo.setVisible(false);
    status.setColour(Label::textColourId, muted);
    status.setFont(FontOptions(13.f));
    auto menu = [this](TextButton &button, std::initializer_list<String> options,
                       std::function<void(int)> select) {
        PopupMenu m;
        int i = 0;
        for (auto &label : options) m.addItem(++i, label);
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(button).withParentComponent(getParentComponent()),
            [safe = Component::SafePointer<CapturePanel>(this), select = std::move(select)](int id) {
                if (safe && id) select(id);
            });
    };
    source.onClick = [this, menu] {
        menu(source, {"Desktop", "Camera", "Camera + Desktop"}, [this](int id) {
            t.videoMode = id == 1 ? "desktop" : id == 2 ? "camera" : "both";
        });
    };
    desktop.onClick = [this, menu] {
        menu(desktop, {"Region", "Display", "Window"}, [this](int id) {
            t.desktopMode = id == 1 ? "region" : id == 2 ? "display" : "window";
            if (id == 3) send("windows");
        });
    };
    display.onClick = [this] { chooseSource(display, t.desktopMode == "window" ? "windows" : "displays",
                                            t.desktopMode == "window" ? windows : displays); };
    camera.onClick = [this] { chooseSource(camera, "cameras", cameras); };
    configure.onClick = [this] { send("region"); };
    preview.onClick = [this] { send(cameraPreviewing ? "closePreview" : "preview"); };
    start.onClick = [this] { send(isRecording ? "stop" : "start", !isRecording); };
    review.onClick = [this] { browseMedia(); };
    exportButton.onClick = [this] { if (isExporting) send("cancelExport"); else exportMenu(); };
}
CapturePanel::~CapturePanel() {
    if (cameraPreviewing) send("closePreview");
}
void CapturePanel::expanded(bool open) {
    setVisible(open);
    if (!open) {
        if (cameraPreviewing) send("closePreview");
        clearMedia();
    } else if (!wasAvailable) {
        message = "Select a capture target, or use Review Media to see saved files.";
    }
}
String CapturePanel::compactStatus() const {
    if (isRecording) return String::fromUTF8("● Video ") + String(int(elapsed) / 60) + ":" +
                            String(int(elapsed) % 60).paddedLeft('0', 2) + "  " + message;
    if (isExporting && exportProgress >= 0)
        return message + "  " + String(int(exportProgress * 100)) + "%";
    return message;
}
void CapturePanel::snapshot() { send("snapshot", true); }
void CapturePanel::send(const String &command, bool withTape,
                        std::initializer_list<std::pair<Identifier, var>> extra) {
    const auto time = now();
    if (requestId.isNotEmpty() && command != "stop" && command != "closePreview" && command != "cancelExport") {
        message = "Wait for the current capture request to finish.";
        return;
    }
    try {
        DynamicObject::Ptr d = new DynamicObject;
        const auto id = uuid();
        const auto owner = t.settings.instanceId;
        d->setProperty("version", 1);
        d->setProperty("id", String(id));
        d->setProperty("owner", String(owner));
        d->setProperty("hostTime", time);
        d->setProperty("boot", bootId());
        d->setProperty("command", command);
        d->setProperty("mode", t.videoMode);
        d->setProperty("desktop", t.desktopMode);
        d->setProperty("camera", t.cameraDevice);
        if (t.captureDisplay) d->setProperty("display", t.captureDisplay);
        d->setProperty("window", window);
        d->setProperty("windowPID", windowPID);
        if (withTape) {
            if (t.selected.empty()) throw std::runtime_error("Record or select a tape first.");
            const auto info = inspect(t.selected);
            const bool live = t.selected == t.recorder.folder() && t.recordingEngaged();
            const auto frame = live || t.preview.position < 0 ? std::max<Frame>(0, (live ? t.recorder.elapsed() : info.frames) - 1)
                                                                : std::clamp<Frame>(t.preview.position.load(), 0, info.frames);
            d->setProperty("path", String(t.selected.string()));
            d->setProperty("session", String(info.id));
            d->setProperty("frame", juce::int64(frame));
            d->setProperty("live", live);
            d->setProperty("project", String(info.project));
            d->setProperty("track", String(info.track));
            if (command == "snapshot") {
                const auto markers = namedMarkers(t.selected, 0, SIZE_MAX);
                const auto nearest = std::min_element(markers.begin(), markers.end(), [frame](const Marker &a, const Marker &b) {
                    return std::abs(a.frame - frame) < std::abs(b.frame - frame);
                });
                if (nearest != markers.end() && std::abs(nearest->frame - frame) <= info.rate * 30) {
                    d->setProperty("nearbyMarker", String(nearest->uuid));
                    d->setProperty("nearbyMarkerFrame", int64(nearest->frame));
                }
                const auto map = readMusicalMap(t.selected);
                const auto it = std::upper_bound(map.begin(), map.end(), frame,
                    [](Frame f, const MusicalSegment &m) { return f < m.first; });
                if (it != map.begin()) {
                    const auto &m = *std::prev(it);
                    d->setProperty("tempo", m.bpm);
                    d->setProperty("meter", String(m.numerator) + "/" + String(m.denominator));
                    d->setProperty("timingSource", m.source == TimingSource::host ? "host" :
                        m.source == TimingSource::retained ? "retained" : "fallback");
                }
            }
        }
        for (auto &[key, value] : extra) d->setProperty(key, value);
        if (!launchSketchCaptureAgent())
            throw std::runtime_error("Install Sketch Tape Capture in Applications to use video or snapshots.");
        auto requests = root.getChildFile("Requests");
        const auto created = requests.createDirectory();
        if (created.failed()) throw std::runtime_error("The capture service folder is unavailable.");
        chmod(root.getFullPathName().toRawUTF8(), 0700);
        chmod(requests.getFullPathName().toRawUTF8(), 0700);
        auto file = requests.getChildFile(String(id) + ".json");
        if (!file.replaceWithText(JSON::toString(var(d.get()), true)))
            throw std::runtime_error("The capture request could not be queued.");
        requestTime = time;
        requestId = id;
        lastCommand = command;
        message = command == "snapshot" ? String::fromUTF8("Taking snapshot…") : String::fromUTF8("Waiting for capture service…");
    } catch (const std::exception &e) { message = e.what(); }
}
void CapturePanel::readSources(const var &response) {
    if (response.hasProperty("cameras")) cameras = response["cameras"];
    if (response.hasProperty("displays")) displays = response["displays"];
    if (response.hasProperty("windows")) windows = response["windows"];
}
void CapturePanel::chooseSource(TextButton &button, const String &kind, var options) {
    PopupMenu m;
    if (auto *values = options.getArray()) {
        for (int i = 0; i < values->size(); ++i) {
            const auto item = (*values)[i];
            m.addItem(asText(item, "name"), [safe = Component::SafePointer<CapturePanel>(this), item, kind] {
                if (!safe) return;
                if (kind == "cameras") safe->t.cameraDevice = asText(item, "id");
                else if (kind == "displays") safe->t.captureDisplay = int64(item["id"]);
                else {
                    safe->window = int64(item["id"]);
                    safe->windowPID = int64(item["pid"]);
                    safe->selectedWindow = asText(item, "name");
                }
            });
        }
    }
    if (kind == "cameras")
        m.addItem("Default camera", [safe = Component::SafePointer<CapturePanel>(this)] {
            if (safe) safe->t.cameraDevice.clear();
        });
    m.addSeparator();
    m.addItem("Refresh sources", [safe = Component::SafePointer<CapturePanel>(this), kind] {
        if (safe) safe->send(kind == "windows" ? "windows" : "sources");
    });
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(button).withParentComponent(getParentComponent()),
                    [](int) {});
}
void CapturePanel::tick() {
    const auto time = now();
    if (isVisible() || isRecording || requestId.isNotEmpty() || isExporting || cameraPreviewing ||
        time - lastProbe > 1) {
        lastProbe = time;
        if (time - lastMediaProbe > 1 || indexedTape != t.selected) {
            lastMediaProbe = time;
            refreshMediaIndex();
        }
        auto state = jsonFile(root.getChildFile("status.json"));
        const auto at = double(state["hostTime"]);
        const auto available = at > 0 && time - at < 4 && time >= at && sameBoot(asText(state, "boot"), bootId());
        const String owner(t.settings.instanceId);
        const bool recording = available && asText(state, "recordingOwner") == owner;
        if (!available && (isRecording || cameraPreviewing || isExporting ||
                           (at > 0 && asText(state, "recordingOwner") == owner))) {
            message = "Capture service disconnected. Audio is independent.";
            isExporting = false;
        }
        const auto progress = state["exportProgress"];
        exportProgress = progress.hasProperty(Identifier(owner)) ? double(progress.getProperty(Identifier(owner), -1)) : -1.;
        isRecording = recording;
        wasAvailable = available;
        elapsed = isRecording ? std::max(0., time - double(state["started"])) : 0;
        cameraPreviewing = available && asText(state, "previewOwner") == owner;
        auto response = jsonFile(root.getChildFile(owner + ".json"));
        auto id = asText(response, "id");
        const auto event = asText(response, "event");
        if (event.isNotEmpty() && event != responseId && (requestId.isNotEmpty() || available)) {
            responseId = event;
            message = asText(response, "message");
            if (id == requestId) requestId.clear();
            if (response.hasProperty("exporting")) isExporting = bool(response["exporting"]);
            readSources(response);
        }
        if (requestId.isNotEmpty() && time - requestTime > 30) {
            requestId.clear();
            message = "Capture service did not respond. Check permissions or relaunch Sketch Tape Capture.";
        }
        if (isVisible() && (cameraPreviewing || lastCommand == "preview") && time - lastLease > 1) {
            lastLease = time;
            root.getChildFile(owner + ".preview").replaceWithText(String(time, 3));
        }
        if (isVisible() && !displayMedia && (cameraPreviewing || isRecording)) {
            const auto file = root.getChildFile(owner + ".jpg");
            const auto modified = file.getLastModificationTime();
            if (file.existsAsFile() && modified != lastPreviewWrite) {
                image.setImage(ImageFileFormat::loadFrom(file));
                lastPreviewWrite = modified;
            }
            image.setVisible(file.existsAsFile());
        } else if (!displayMedia) image.setVisible(false);
    }
    if (displayMedia && t.selected != mediaTape) clearMedia();
    if (!isVisible()) return;
    if (videoMode) { syncVideo(); repaint(); }
    start.setButtonText(isRecording ? "Stop Video" : "Start Video");
    start.setEnabled(isRecording || (requestId.isEmpty() && t.recordingEngaged() && t.recorder.committed() > 0 &&
                                     t.selected == t.recorder.folder()));
    source.setButtonText(t.videoMode == "camera" ? "Camera" : t.videoMode == "both" ? "Camera + Desktop" : "Desktop");
    desktop.setButtonText(t.desktopMode == "window" ? "Window" : t.desktopMode == "display" ? "Display" : "Region");
    display.setButtonText(t.desktopMode == "window" ? (window ? selectedWindow : "Choose Window") : "Choose Display");
    if (t.desktopMode != "window")
        if (auto *values = displays.getArray())
            for (const auto &v : *values)
                if (int64(v["id"]) == t.captureDisplay) display.setButtonText(asText(v, "name"));
    display.setEnabled(!isRecording);
    configure.setEnabled(!isRecording && t.desktopMode == "region");
    camera.setButtonText(t.cameraDevice.isEmpty() ? "Default Camera" : "Selected Camera");
    if (auto *values = cameras.getArray()) for (const auto &v : *values)
        if (asText(v, "id") == t.cameraDevice) camera.setButtonText(asText(v, "name"));
    preview.setEnabled(!isRecording && requestId.isEmpty());
    preview.setButtonText(cameraPreviewing ? "Close Preview" : "Camera Preview");
    exportButton.setEnabled(isExporting || (!t.selected.empty() && requestId.isEmpty()));
    exportButton.setButtonText(isExporting ? "Cancel Export" : "Export Video");
    status.setText(compactStatus(), dontSendNotification);
    status.setTooltip(message);
}
std::vector<CapturePanel::Media> CapturePanel::scan() const {
    std::vector<Media> result;
    if (t.selected.empty()) return result;
    const auto info = inspect(t.selected);
    auto root = File(String(t.selected.string())).getChildFile("Media");
    for (const auto &file : root.findChildFiles(File::findFiles, false, "*.json")) {
        auto data = jsonFile(file);
        if (asText(data, "session") != String(info.id)) continue;
        auto name = asText(data, "file");
        if (name.isEmpty() || name.containsAnyOf("/\\:")) continue;
        auto media = root.getChildFile(name);

        if (asText(data, "kind") != "snapshot" && !sameBoot(asText(data, "boot"), String(info.clockBoot)))
            continue;
        result.push_back({media, asText(data, "kind"), asText(data, "source"), asText(data, "id"),
                          Frame(data.getProperty("frame", data.getProperty("requestFrame", -1))),
                          double(data["firstHost"]), double(data["lastHost"]), double(data["mediaLast"])});
    }
    std::sort(result.begin(), result.end(), [](const Media &a, const Media &b) { return a.frame < b.frame; });
    return result;
}
void CapturePanel::refreshMediaIndex() {
    const auto directory = File(String(t.selected.string())).getChildFile("Media");
    const auto stamp = t.selected.empty() ? Time() : directory.getLastModificationTime();
    if (stamp == indexedMediaStamp && indexedTape == t.selected) return;
    indexedTape = t.selected;
    indexedMediaStamp = stamp;
    mediaIndex.clear();
    if (stamp == Time()) return;
    try { mediaIndex = scan(); } catch (const std::exception &) {}
}
std::vector<std::pair<Frame, String>> CapturePanel::snapshotPositions() const {
    std::vector<std::pair<Frame, String>> positions;
    for (const auto &item : mediaIndex)
        if (item.kind == "snapshot" && item.frame >= 0)
            positions.emplace_back(item.frame, item.id);
    return positions;
}
void CapturePanel::showSnapshot(const String &id) {
    for (const auto &item : mediaIndex)
        if (item.id == id && item.kind == "snapshot") {
            try { openMedia(item); } catch (const std::exception &e) { message = e.what(); }
            return;
        }
}
void CapturePanel::browseMedia() {
    try {
        PopupMenu m;
        const auto items = scan();
        if (displayMedia) m.addItem("Close Media", [safe = Component::SafePointer<CapturePanel>(this)] {
            if (safe) safe->clearMedia();
        });
        if (items.empty()) m.addItem("No saved media for this tape", false, false, nullptr);
        std::vector<std::string> linkedAssets;
        if (selectedIdea)
            for (const auto &idea : readIdeas(t.selected))
                if (idea.id == selectedIdea->id) linkedAssets = idea.assets;
        const auto rate = t.selected.empty() ? 0 : inspect(t.selected).rate;
        for (const auto &asset : items) {
            const auto position = asset.frame < 0 ? String() :
                String::fromUTF8(" · ") + String(double(asset.frame) / rate, 2) + " s";
            const bool linked = std::find(linkedAssets.begin(), linkedAssets.end(), asset.id.toStdString()) != linkedAssets.end();
            const auto label = (asset.kind == "snapshot" ? "Snapshot" : asset.kind == "camera" ? "Camera" : "Desktop") +
                               position + String::fromUTF8(" · ") + asset.source + (linked ? String::fromUTF8(" · In Idea") : "") +
                               (asset.file.existsAsFile() ? "" : " (Missing)");
            auto show = [safe = Component::SafePointer<CapturePanel>(this), tape = t.selected, asset] {
                if (!safe || tape != safe->t.selected) return;
                try { safe->openMedia(asset); }
                catch (const std::exception &e) { safe->message = e.what(); }
            };
            if (selectedIdea) {
                PopupMenu actions;
                actions.addItem("View", show);
                actions.addItem(linked ? "Remove from Idea" : "Attach to Idea",
                    [safe = Component::SafePointer<CapturePanel>(this), tape = t.selected,
                     id = selectedIdea->id, asset, linked] {
                        if (!safe || tape != safe->t.selected) return;
                        try {
                            linkIdeaAsset(tape, id, asset.id.toStdString(), !linked);
                            safe->message = linked ? "Attachment removed from Idea" : "Media attached to Idea";
                        } catch (const std::exception &e) { safe->message = e.what(); }
                    });
                m.addSubMenu(label, actions);
            } else m.addItem(label, show);
        }
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(review).withParentComponent(getParentComponent()),
                        [](int) {});
    } catch (const std::exception &e) { message = e.what(); }
}
void CapturePanel::clearMedia() {
    screenVideo.closeVideo();
    cameraVideo.closeVideo();
    screenVideo.setVisible(false);
    cameraVideo.setVisible(false);
    image.setImage({});
    image.setVisible(false);
    screen.reset();
    cam.reset();
    displayMedia = videoMode = false;
}
void CapturePanel::openMedia(const Media &item) {
    clearMedia();
    if (!item.file.existsAsFile()) throw std::runtime_error("This media file is missing from the tape.");
    mediaTape = t.selected;
    displayMedia = true;
    if (item.kind == "snapshot") {
        const auto loaded = ImageFileFormat::loadFrom(item.file);
        image.setImage(loaded);
        image.setVisible(true);
        message = loaded.isValid() ? String::fromUTF8("Snapshot · ") + item.source : "Snapshot could not be opened";
        return;
    }
    const auto info = inspect(t.selected);
    reviewRate = info.rate;
    reviewEnd = info.frames;
    anchors.clear();
    std::ifstream map(t.selected / "clock.map");
    Frame frame;
    double ns, previous;
    int host, gap;
    while (map >> frame >> ns >> host >> gap >> previous) anchors.push_back({frame, ns / 1e9, previous / 1e9, gap != 0});
    (item.kind == "camera" ? cam : screen) = item;
    for (const auto &other : scan()) {
        if (other.kind == "snapshot" || other.kind == item.kind || other.firstHost >= item.lastHost ||
            other.lastHost <= item.firstHost) continue;
        (other.kind == "camera" ? cam : screen) = other;
        break;
    }
    auto load = [this](VideoComponent &video, std::optional<Media> &media) {
        if (!media) return;
        auto result = video.load(media->file);
        if (result.failed()) {
            message = result.getErrorMessage();
            media.reset();
        } else video.setAudioVolume(0);
    };
    message = "Video follows the audio preview cursor";
    load(screenVideo, screen);
    load(cameraVideo, cam);
    videoMode = screen.has_value() || cam.has_value();
    if (!t.recordingEngaged() && !t.preview.playing && item.frame >= 0)
        t.preview.position = std::min(item.frame, info.frames);
    resized();
    syncVideo();
}
double CapturePanel::mediaTime(const Media &m, Frame frame) const {
    if (frame < 0 || frame >= reviewEnd || anchors.empty() || m.lastHost <= m.firstHost || reviewRate <= 0)
        return -1;
    const auto next = std::upper_bound(anchors.begin(), anchors.end(), frame,
                                      [](Frame f, const Anchor &a) { return f < a.frame; });
    if (next == anchors.begin()) return -1;
    const auto &a = *std::prev(next);
    const double scale = 1 / reviewRate;
    double time = a.host + (frame - a.frame) * scale;
    if (next != anchors.end() && next->frame > a.frame) {
        const double expected = a.host + (next->frame - a.frame) * scale;
        const double end = next->discontinuity && next->prior > a.host ? next->prior :
                           std::abs(next->host - expected) < .15 ? next->host : expected;
        if (end > a.host) time = a.host + (frame - a.frame) * (end - a.host) / (next->frame - a.frame);
    }
    return time < m.firstHost || time > m.lastHost ? -1 : (time - m.firstHost) * m.mediaLast / (m.lastHost - m.firstHost);
}
void CapturePanel::syncVideo() {
    const auto frame = t.playhead();
    const bool playing = t.preview.playing && !t.preview.paused && !t.recordingEngaged();
    auto sync = [this, frame, playing](VideoComponent &video, const std::optional<Media> &media) {
        const double position = media ? mediaTime(*media, frame) : -1;
        if (position < 0) {
            if (video.isPlaying()) video.stop();
            video.setVisible(false);
            return;
        }
        video.setVisible(true);
        const auto delta = std::abs(video.getPlayPosition() - position);
        if (!playing && video.isPlaying()) video.stop();
        if (delta > (playing && video.isPlaying() ? .065 : .022)) video.setPlayPosition(position);
        if (playing && !video.isPlaying()) video.play();
    };
    sync(screenVideo, screen);
    sync(cameraVideo, cam);
}
void CapturePanel::exportMenu() {
    PopupMenu m;
    for (auto [label, layout] : {std::pair{"Picture in Picture", "pip"}, {"Side by Side", "side"},
                                  {"Desktop Only", "desktop"}, {"Camera Only", "camera"}})
        m.addItem(label, [safe = Component::SafePointer<CapturePanel>(this), layout] {
            if (safe) safe->exportToFile(layout);
        });
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(exportButton).withParentComponent(getParentComponent()),
                    [](int) {});
}
void CapturePanel::exportToFile(String layout) {
    if (t.selected.empty()) return;
    try {
        auto info = inspect(t.selected);
        auto range = t.range.end > t.range.first ? t.range : sketch::Range{t.range.first, info.frames};
        if (range.end <= range.first) throw std::runtime_error("Select a recorded audio interval first.");
        chooser = std::make_unique<FileChooser>("Export Sketch Tape Video",
            File::getSpecialLocation(File::userMoviesDirectory).getNonexistentChildFile("Sketch Tape", ".mp4"), "*.mp4");
        chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles,
            [safe = Component::SafePointer<CapturePanel>(this), range, layout, path = t.selected](const FileChooser &dialog) {
                if (!safe || path != safe->t.selected || dialog.getResult() == File()) return;
                const auto destination = dialog.getResult().withFileExtension("mp4");
                safe->send("export", true, {{"first", int64(range.first)}, {"end", int64(range.end)},
                    {"layout", layout}, {"destination", destination.getFullPathName()}});
            });
    } catch (const std::exception &e) { message = e.what(); }
}
void CapturePanel::paint(Graphics &g) {
    g.setColour(panel);
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 5);
    if (videoMode && !screenVideo.isVisible() && !cameraVideo.isVisible()) {
        g.setColour(muted);
        g.drawText("No video coverage at this audio position", getLocalBounds().withTrimmedTop(82),
                   Justification::centred, true);
    }
}
void CapturePanel::resized() {
    auto area = getLocalBounds().reduced(7);
    auto row = area.removeFromTop(28);
    auto place = [](auto &r, Component &c, int width) { c.setBounds(r.removeFromLeft(width).reduced(3, 1)); };
    place(row, source, 140);
    place(row, desktop, 92);
    place(row, display, 144);
    place(row, configure, 104);
    camera.setBounds(row.reduced(3, 1));
    row = area.removeFromTop(28);
    place(row, preview, 132);
    place(row, start, 110);
    place(row, review, 118);
    place(row, exportButton, 125);
    status.setBounds(area.removeFromTop(25));
    image.setBounds(area);
    auto left = screen && cam ? area.removeFromLeft(area.getWidth() / 2) : area;
    screenVideo.setBounds(left.reduced(3));
    cameraVideo.setBounds(area.reduced(3));
}
