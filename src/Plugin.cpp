#include "Plugin.h"
#include "Storage.h"
#include "../shared/agent/CatalogRegistration.h"
#include <thread>
using namespace juce;
using namespace sketch;
struct Tape::MidiMarkerDispatch : MidiInputCallback, std::enable_shared_from_this<MidiMarkerDispatch> {
    std::mutex lifetime;
    Tape *owner = nullptr;
    std::atomic<bool> posted{false}, refresh{false};
    std::atomic<unsigned> pendingMarks{0};
    std::unique_ptr<MidiInput> input;
    MidiDeviceListConnection devices;
    bool devicesActive = false;

    void handleIncomingMidiMessage(MidiInput *, const MidiMessage &message) override {
        if (message.isNoteOn()) {
            pendingMarks.fetch_add(1);
            schedule(shared_from_this());
        }
    }

    void close() {
        devices.reset();
        input.reset();
    }

    static void schedule(const std::shared_ptr<MidiMarkerDispatch> &state) {
        if (state->posted.exchange(true))
            return;
        if (!MessageManager::callAsync([state] {
                std::lock_guard lock(state->lifetime);
                state->posted = false;
                if (state->owner)
                    state->owner->processMidiMarks();
            }))
            state->posted = false;
    }
};
Tape::Tape()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", AudioChannelSet::stereo(), true)
                         .withOutput("Output", AudioChannelSet::stereo(), true)),
      midiDispatch(std::make_shared<MidiMarkerDispatch>()) {
    midiDispatch->owner = this;
    settings.instanceId = uuid();
    settings.sessionId = uuid();
    settings.projectId = uuid();
    settings.root = File::getSpecialLocation(File::userMusicDirectory)
                        .getChildFile("Sketch Tape")
                        .getFullPathName()
                        .toStdString();
    LicenseManager::shared().reload();
}
Tape::~Tape() {
    {
        std::lock_guard lock(midiDispatch->lifetime);
        midiDispatch->owner = nullptr;
    }
    if (midiDispatch->input || midiDispatch->devicesActive) {
        auto *manager = MessageManager::getInstanceWithoutCreating();
        if (manager == nullptr || manager->isThisTheMessageThread() ||
            !MessageManager::callAsync([state = midiDispatch] { state->close(); }))
            midiDispatch->close();
    }
    releaseResources();
}
bool Tape::isBusesLayoutSupported(const BusesLayout &l) const {
    auto set = l.getMainInputChannelSet();
    return set == l.getMainOutputChannelSet() &&
           (set == AudioChannelSet::mono() || set == AudioChannelSet::stereo());
}
void Tape::prepareToPlay(double rate, int) {
    sketch::Path finalized;
    {
        std::lock_guard lock(controls);
        int channels = getTotalNumInputChannels();
        if (settings.rate != rate || settings.channels != channels) {
            if (recorder.busy())
                finalized = recorder.folder();
            preview.stop();
            recorder.stop();
        }
        recorder.interrupt();
        settings.rate = rate;
        settings.channels = channels;
    }
    if (!finalized.empty())
        publishFinalizedTake(finalized);
}
void Tape::releaseResources() {
    sketch::Path finalized;
    {
        std::lock_guard lock(controls);
        if (recorder.busy())
            finalized = recorder.folder();
        hostTransportStopped = false;
        preview.stop();
        videoCapture.stop();
        recorder.stop();
    }
    if (!finalized.empty())
        publishFinalizedTake(finalized);
}
void Tape::updateTrackProperties(const TrackProperties &props) {
    std::lock_guard lock(controls);
    hostName = props.name.value_or(String()).toStdString();
}
void Tape::syncVideoCapture() {
    videoCapture.setSetup(videoSetup);
}
void Tape::toggleRecording() {
    std::lock_guard lock(controls);
    if (recorder.busy()) {
        const bool resume = recorder.isPaused();
        recorder.setPaused(!resume);
        videoCapture.setPaused(!resume);
        if (resume) {
            preview.stop();
            selected = recorder.folder();
            range = {};
            pin = -1;
        } else {
            preview.stop();
            preview.position = std::max<sketch::Frame>(0, recorder.elapsed() - 1);
        }
    } else {
        toggleCapture();
    }
}
void Tape::publishFinalizedTake(const sketch::Path &tapeFolder) {
    if (tapeFolder.empty())
        return;
    const auto root = settings.root.string();
    const auto path = tapeFolder.string();
    const auto title = settings.label;
    // Worker already joined in stop()/finish(); never call from processBlock.
    std::thread([root, path, title] {
        sketch::agent::registerFinalizedRecording(root, path, title);
    }).detach();
}
void Tape::newRecording() {
    sketch::Path finalized;
    {
        std::lock_guard lock(controls);
        const bool open = recorder.busy();
        if (open)
            finalized = recorder.folder();
        videoCapture.stop();
        recorder.stop();
    }
    if (!finalized.empty())
        publishFinalizedTake(finalized);
    std::lock_guard lock(controls);
    toggleCapture();
}
void Tape::panic() {
    sketch::Path finalized;
    {
        std::lock_guard lock(controls);
        const bool open = recorder.busy();
        const auto head = open && recorder.elapsed() > 0 ? recorder.elapsed() - 1 : sketch::Frame{-1};
        if (open)
            finalized = recorder.folder();
        videoCapture.panicStop();
        recorder.finish();
        if (!open)
            return;
        preview.stop();
        if (head >= 0)
            preview.position = head;
    }
    if (!finalized.empty())
        publishFinalizedTake(finalized);
}
void Tape::trashRecording(const sketch::Path &path) {
    std::lock_guard lock(controls);
    std::error_code ec;
    if (recorder.busy() && std::filesystem::equivalent(path, recorder.folder(), ec)) {
        if (recordingEngaged())
            throw std::runtime_error("Stop this recording before deleting it.");
        videoCapture.stop();
        recorder.stop();
    }
    const bool deletingSelected = path == selected || std::filesystem::equivalent(path, selected, ec);
    sketch::trashRecording(path);
    if (deletingSelected) {
        preview.stop();
        preview.readFailed = false;
        selected.clear();
        range = {};
        pin = -1;
    }
}
void Tape::toggleCapture() {
    sketch::Path finalized;
    {
        std::lock_guard lock(controls);
        if (recorder.busy()) {
            finalized = recorder.folder();
            videoCapture.stop();
            recorder.stop();
        } else {
            auto s = settings;
            if (!sessionLabelOverridden && s.sessionLabel.empty()) {
                // The editor scan ignores the plug-in window. Only look again when it has not run.
                if (hostProject.empty())
                    if (auto found = logicProjectName(nullptr); found.available)
                        hostProject = std::move(found.name);
                if (!hostProject.empty())
                    s.sessionLabel = hostProject;
            }
            if (s.label.empty())
                s.label = hostName.empty() ? "Track" : hostName;
            s.cap = std::llround(minutes * 60 * s.rate);
            if (recorder.start(s)) {
                preview.stop();
                selected = recorder.folder();
                range = {};
                pin = -1;
                syncVideoCapture();
                if (videoSetup.enabled && hasFeature(Feature::VideoCapture)) {
                    try {
                        const auto info = inspect(selected);
                        videoCapture.start(selected, info.id, settings.rate);
                    } catch (...) {
                        videoCapture.start(selected, {}, settings.rate);
                    }
                }
            }
            return;
        }
    }
    if (!finalized.empty())
        publishFinalizedTake(finalized);
}
std::optional<Frame> Tape::addMarker() {
    std::lock_guard lock(controls);
    if (selected.empty()) return {};
    const bool ownTape = selected == recorder.folder();
    const auto available = ownTape && recorder.busy() ? recorder.elapsed() : inspect(selected).frames;
    const auto cue = preview.position.load();
    const auto position = (ownTape && recordingEngaged()) || cue < 0 ? available - 1 : cue;
    auto result = createMarker(selected, position, available);
    if (result) {
        pin = -1;
        ++markerRevision;
    }
    return result;
}
bool Tape::editHistory(bool redo) {
    std::lock_guard lock(controls);
    if (selected.empty() || !stepMarkerHistory(selected, redo)) return false;
    pin = -1;
    ++markerRevision;
    return true;
}
void Tape::setMarkerMidiDevice(String id) {
    std::lock_guard lock(controls);
    if (markerMidiDevice == id)
        return;
    markerMidiDevice = std::move(id);
    midiDispatch->refresh = true;
    MidiMarkerDispatch::schedule(midiDispatch);
}
String Tape::getMarkerMidiDevice() {
    std::lock_guard lock(controls);
    return markerMidiDevice;
}
void Tape::processMidiMarks() {
    std::lock_guard lock(controls);
    if (midiDispatch->refresh.exchange(false)) {
        midiDispatch->input.reset();
        midiDispatch->pendingMarks = 0;
        if (markerMidiDevice.isEmpty()) {
            midiDispatch->devices.reset();
            midiDispatch->devicesActive = false;
        } else {
            if (!midiDispatch->devicesActive) {
                midiDispatch->devices = MidiDeviceListConnection::make(
                    [weak = std::weak_ptr<MidiMarkerDispatch>(midiDispatch)] {
                        if (const auto state = weak.lock()) {
                            state->refresh = true;
                            MidiMarkerDispatch::schedule(state);
                        }
                    });
                midiDispatch->devicesActive = true;
            }
            midiDispatch->input = MidiInput::openDevice(markerMidiDevice, midiDispatch.get());
            if (midiDispatch->input)
                midiDispatch->input->start();
        }
    }
    for (auto count = midiDispatch->pendingMarks.exchange(0); count > 0; --count) {
        try {
            addMarker();
        } catch (const std::exception &e) {
            Logger::writeToLog(String("Sketch Tape MIDI marker: ") + e.what());
        }
    }
}
void Tape::processBlock(AudioBuffer<float> &b, MidiBuffer &) {
    Timing t;
    bool transportStopped = false;
    if (auto *h = getPlayHead())
        if (auto p = h->getPosition()) {
            t.sample = p->getTimeInSamples().orFallback(INT64_MIN);
            t.clockNs = p->getHostTimeNs().orFallback(0);
            t.hostClock = t.clockNs != 0;
            t.beat = p->getPpqPosition().orFallback(NAN);
            t.bar = p->getPpqPositionOfLastBarStart().orFallback(NAN);
            t.timecodeOrigin = p->getEditOriginTime().orFallback(NAN);
            t.bpm = p->getBpm().orFallback(NAN);
            t.playing = p->getIsPlaying();
            transportStopped = !t.playing && !p->getIsRecording();
            t.cycle = p->getIsLooping();
            if (auto points = p->getLoopPoints()) {
                t.left = points->ppqStart;
                t.right = points->ppqEnd;
            }
            if (auto meter = p->getTimeSignature()) {
                t.numerator = meter->numerator;
                t.denominator = meter->denominator;
            }
        }
    const bool offline = isNonRealtime();
    hostTransportStopped = !offline && transportStopped;
    recorder.process(b.getArrayOfReadPointers(), b.getNumChannels(), b.getNumSamples(), t, offline);
    if (!offline)
        preview.mix(b.getArrayOfWritePointers(), b.getNumChannels(), b.getNumSamples());
}
void Tape::getStateInformation(MemoryBlock &out) {
    std::lock_guard lock(controls);
    XmlElement x("SketchTape");
    x.setAttribute("root", String(settings.root.string()));
    x.setAttribute("recording", String(selected.string()));
    std::string recordingId;
    try {
        if (!selected.empty())
            recordingId = inspect(selected).id;
    } catch (...) {
    }
    x.setAttribute("recordingId", String(recordingId));
    x.setAttribute("diskReserve", String(settings.reserve));
    x.setAttribute("lowSpaceWarning", String(settings.lowSpaceWarning));
    x.setAttribute("criticalSpaceWarning", String(settings.criticalSpaceWarning));
    x.setAttribute("projectId", String(settings.projectId));
    x.setAttribute("sessionId", String(settings.sessionId));
    x.setAttribute("session", String(settings.sessionLabel));
    x.setAttribute("sessionOverridden", sessionLabelOverridden);
    x.setAttribute("label", String(settings.label));
    x.setAttribute("follow", settings.follow);
    x.setAttribute("markerSpace", markerSpace);
    x.setAttribute("markerHotkey", markerHotkey.isValid() ? markerHotkey.getTextDescription() : String());
    x.setAttribute("markerMidiDevice", markerMidiDevice);
    x.setAttribute("loopPreview", preview.loop.load());
    x.setAttribute("minutes", minutes);
    x.setAttribute("videoMode", videoMode);
    x.setAttribute("desktopMode", desktopMode);
    x.setAttribute("cameraDevice", cameraDevice.isNotEmpty() ? cameraDevice : String(videoSetup.cameraDeviceId));
    x.setAttribute("captureDisplay", String(videoSetup.displayId ? videoSetup.displayId : captureDisplay));
    x.setAttribute("videoEnabled", videoSetup.enabled);
    x.setAttribute("videoSource", int(videoSetup.source));
    x.setAttribute("videoScreenFps", videoSetup.screenFps);
    x.setAttribute("videoCameraFps", videoSetup.cameraFps);
    x.setAttribute("videoResolution", videoSetup.resolution);
    x.setAttribute("videoRegionX", videoSetup.regionX);
    x.setAttribute("videoRegionY", videoSetup.regionY);
    x.setAttribute("videoRegionW", videoSetup.regionW);
    x.setAttribute("videoRegionH", videoSetup.regionH);
    x.setAttribute("fallbackTempo", settings.fallbackTempo);
    x.setAttribute("fallbackNumerator", settings.fallbackNumerator);
    x.setAttribute("fallbackDenominator", settings.fallbackDenominator);
    x.setAttribute("timecodeOrigin", timecodeOrigin);
    x.setAttribute("first", String(range.first));
    x.setAttribute("end", String(range.end));
    x.setAttribute("pin", String(pin));
    copyXmlToBinary(x, out);
}
void Tape::setStateInformation(const void *data, int size) {
    auto x = getXmlFromBinary(data, size);
    if (!x || !x->hasTagName("SketchTape"))
        return;
    std::lock_guard lock(controls);
    recorder.stop();
    preview.stop();
    settings.root = x->getStringAttribute("root", String(settings.root.string())).toStdString();
    selected = x->getStringAttribute("recording").toStdString();
    auto savedId = x->getStringAttribute("recordingId").toStdString();
    if (!savedId.empty()) {
        bool matches = false;
        try {
            matches = inspect(selected).id == savedId;
        } catch (...) {
        }
        if (!matches) {
            // Search only the user-selected library, including when a session was collected.
            std::error_code ec;
            for (auto it = std::filesystem::directory_iterator(settings.root, ec);
                 !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
                try {
                    if (inspect(it->path()).id == savedId) {
                        selected = it->path();
                        matches = true;
                        break;
                    }
                } catch (...) {
                }
            }
            if (!matches && std::filesystem::exists(selected, ec))
                selected = settings.root / ("Missing recording " + savedId);
        }
    }
    settings.sessionId = x->getStringAttribute("sessionId", String(settings.sessionId)).toStdString();
    settings.reserve = uint64_t(std::clamp<int64_t>(x->getStringAttribute("diskReserve", "536870912").getLargeIntValue(), 64ll<<20, 1024ll<<30));
    settings.criticalSpaceWarning = uint64_t(std::max<int64_t>(settings.reserve, x->getStringAttribute("criticalSpaceWarning", "5368709120").getLargeIntValue()));
    settings.lowSpaceWarning = uint64_t(std::max<int64_t>(settings.criticalSpaceWarning, x->getStringAttribute("lowSpaceWarning", "21474836480").getLargeIntValue()));
    settings.projectId = x->getStringAttribute("projectId").toStdString();
    // Legacy state has no trustworthy project-wide identity. Assign once and persist.
    if (settings.projectId.empty()) settings.projectId = uuid();
    settings.sessionLabel = x->getStringAttribute("session").toStdString();
    sessionLabelOverridden = x->hasAttribute("sessionOverridden")
                                 ? x->getBoolAttribute("sessionOverridden")
                                 : !settings.sessionLabel.empty();
    settings.label = x->getStringAttribute("label").toStdString();
    settings.follow = x->getBoolAttribute("follow");
    markerSpace = x->getBoolAttribute("markerSpace", true);
    markerHotkey = KeyPress::createFromDescription(x->getStringAttribute("markerHotkey"));
    setMarkerMidiDevice(x->getStringAttribute("markerMidiDevice"));
    preview.loop = x->getBoolAttribute("loopPreview", true);
    minutes = jlimit(0., 100000., x->getDoubleAttribute("minutes", 60));
    videoMode = x->getStringAttribute("videoMode", "desktop");
    desktopMode = x->getStringAttribute("desktopMode", "region");
    cameraDevice = x->getStringAttribute("cameraDevice");
    captureDisplay = x->getStringAttribute("captureDisplay").getLargeIntValue();
    videoSetup.enabled = x->getBoolAttribute("videoEnabled", false);
    videoSetup.source = VideoSourceKind(jlimit(0, 2, x->getIntAttribute("videoSource", int(VideoSourceKind::Screen))));
    videoSetup.screenFps = jlimit(1, 30, x->getIntAttribute("videoScreenFps", 5));
    videoSetup.cameraFps = jlimit(1, 60, x->getIntAttribute("videoCameraFps", 30));
    videoSetup.resolution = x->getIntAttribute("videoResolution", 720);
    videoSetup.cameraDeviceId = cameraDevice.toStdString();
    videoSetup.displayId = captureDisplay;
    videoSetup.regionX = jlimit(0.0, 1.0, x->getDoubleAttribute("videoRegionX", 0.1));
    videoSetup.regionY = jlimit(0.0, 1.0, x->getDoubleAttribute("videoRegionY", 0.1));
    videoSetup.regionW = jlimit(0.05, 1.0, x->getDoubleAttribute("videoRegionW", 0.5));
    videoSetup.regionH = jlimit(0.05, 1.0, x->getDoubleAttribute("videoRegionH", 0.5));
    syncVideoCapture();
    const auto fallbackTempo = x->getDoubleAttribute("fallbackTempo", 120);
    settings.fallbackTempo = std::isfinite(fallbackTempo) ? jlimit(20., 400., fallbackTempo) : 120.;
    settings.fallbackNumerator = jlimit(1, 32, x->getIntAttribute("fallbackNumerator", 4));
    settings.fallbackDenominator = jlimit(1, 32, x->getIntAttribute("fallbackDenominator", 4));
    const auto origin = x->getDoubleAttribute("timecodeOrigin", 3600);
    timecodeOrigin = std::isfinite(origin) && origin >= 0 && origin < 86400 ? origin : 3600;
    range = {x->getStringAttribute("first").getLargeIntValue(),
             x->getStringAttribute("end").getLargeIntValue()};
    pin = x->getStringAttribute("pin", "-1").getLargeIntValue();
}
AudioProcessor *JUCE_CALLTYPE createPluginFilter() {
    return new Tape;
}
