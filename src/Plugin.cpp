#include "Plugin.h"
#include "Storage.h"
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
    settings.root = File::getSpecialLocation(File::userMusicDirectory)
                        .getChildFile("Sketch Tape")
                        .getFullPathName()
                        .toStdString();
}
Tape::~Tape() {
    stopTimer();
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
    std::lock_guard lock(controls);
    int channels = getTotalNumInputChannels();
    if (settings.rate != rate || settings.channels != channels) {
        preview.stop();
        stopRecorder();
    }
    recorder.interrupt();
    settings.rate = rate;
    settings.channels = channels;
}
void Tape::releaseResources() {
    std::lock_guard lock(controls);
    hostTransportStopped = false;
    preview.stop();
    stopRecorder();
}
void Tape::updateTrackProperties(const TrackProperties &props) {
    std::lock_guard lock(controls);
    hostName = props.name.value_or(String()).toStdString();
}
void Tape::toggleRecording() {
    std::lock_guard lock(controls);
    if (recorder.busy()) {
        const bool resume = recorder.isPaused();
        recorder.setPaused(!resume);
        if (resume) {
            preview.stop();
            selected = recorder.folder();
            range = {};
            pin = -1;
        } else {
            preview.stop();
            preview.position = std::max<sketch::Frame>(0, recorder.elapsed() - 1);
            if (trackingPending) pendingStops.push_back(recorder.elapsed());
            settlePending(true);
        }
    } else {
        toggleCapture();
    }
}
void Tape::newRecording() {
    std::lock_guard lock(controls);
    stopRecorder();
    toggleCapture();
}
void Tape::trashRecording(const sketch::Path &path) {
    std::lock_guard lock(controls);
    std::error_code ec;
    if (recorder.busy() && std::filesystem::equivalent(path, recorder.folder(), ec)) {
        if (recordingEngaged())
            throw std::runtime_error("Stop this recording before deleting it.");
        stopRecorder();
    }
    const bool deletingSelected = path == selected || std::filesystem::equivalent(path, selected, ec);
    sketch::trashRecording(path);
    if (deletingSelected) {
        preview.stop();
        preview.readFailed = false;
        selected.clear();
        range = {};
        pin = -1;
        markerError.clear();
    }
}
void Tape::toggleCapture() {
    std::lock_guard lock(controls);
    if (recorder.busy()) {
        stopRecorder();
        return;
    }
    auto s = settings;
    if (s.label.empty())
        s.label = hostName.empty() ? "Track" : hostName;
    s.cap = std::llround(minutes * 60 * s.rate);
    if (recorder.start(s)) {
        preview.stop();
        selected = recorder.folder();
        range = {};
        pin = -1;
    }
}
void Tape::settlePending(bool ended) {
    if (!trackingPending) return;
    try {
        const auto path = recorder.folder();
        const auto committed = recorder.committed();
        while (!pendingStops.empty() && (committed >= pendingStops.front() || !recorder.busy())) {
            const auto boundary = pendingStops.front();
            updatePendingMarks(path, std::min(boundary, committed), settings.rate, true, boundary);
            pendingStops.erase(pendingStops.begin());
        }
        // Wait for the audio writer before settling either side of a recorded pause.
        if (!pendingStops.empty()) return;
        updatePendingMarks(path, committed, settings.rate, ended);
        const auto pending = pendingMarkers(path);
        trackingPending = std::any_of(pending.begin(), pending.end(), [](const auto &m) {
            return m.status == int(MarkState::pending);
        });
        if (!trackingPending) stopTimer();
        markerError.clear();
    } catch (const std::exception &e) {
        markerError = e.what();
        if (ended) { trackingPending = false; pendingStops.clear(); stopTimer(); }
    }
}
void Tape::stopRecorder() {
    recorder.stop();
    settlePending(true);
}
void Tape::timerCallback() {
    std::unique_lock lock(controls, std::try_to_lock);
    if (lock) settlePending(!recordingEngaged());
}
std::optional<MarkResult> Tape::addShiftedMarker(int measures) {
    std::lock_guard lock(controls);
    if (selected.empty()) return {};
    const bool ownTape = selected == recorder.folder();
    const bool live = ownTape && recordingEngaged();
    const auto info = ownTape && recorder.busy() ? Info{recorder.elapsed(), settings.rate} : inspect(selected);
    const auto cue = preview.position.load();
    const auto frame = live || cue < 0 ? info.frames - 1 : cue;
    auto result = createMarker(selected, frame, measures, info.frames, info.rate, live);
    if (result) {
        pin = -1;
        ++markerRevision;
        if (result->state == MarkState::pending) {
            trackingPending = true;
            startTimer(250);
        }
    }
    return result;
}
std::optional<Frame> Tape::addMarker() {
    if (auto mark = addShiftedMarker(0)) return mark->frame;
    return {};
}
bool Tape::editHistory(bool redo) {
    std::lock_guard lock(controls);
    if (selected.empty() || !stepMarkerHistory(selected, redo)) return false;
    const auto info = inspect(selected);
    const bool live = selected == recorder.folder() && recordingEngaged();
    if (selected == recorder.folder() && recorder.busy()) {
        trackingPending = true;
        startTimer(250);
        settlePending(!live);
    } else if (selected == recorder.folder()) {
        updatePendingMarks(selected, info.frames, info.rate, true);
    } else {
        recoverPendingMarks(selected);
    }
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
    beat = t.beat;
    bar = t.bar;
    meterNum = t.numerator;
    meterDen = t.denominator;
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
    x.setAttribute("sessionId", String(settings.sessionId));
    x.setAttribute("session", String(settings.sessionLabel));
    x.setAttribute("label", String(settings.label));
    x.setAttribute("follow", settings.follow);
    x.setAttribute("markerSpace", markerSpace);
    x.setAttribute("markerHotkey", markerHotkey.isValid() ? markerHotkey.getTextDescription() : String());
    x.setAttribute("markerMidiDevice", markerMidiDevice);
    x.setAttribute("loopPreview", preview.loop.load());
    x.setAttribute("minutes", minutes);
    x.setAttribute("videoMode", videoMode);
    x.setAttribute("desktopMode", desktopMode);
    x.setAttribute("cameraDevice", cameraDevice);
    x.setAttribute("captureDisplay", String(captureDisplay));
    x.setAttribute("fallbackTempo", settings.fallbackTempo);
    x.setAttribute("fallbackNumerator", settings.fallbackNumerator);
    x.setAttribute("fallbackDenominator", settings.fallbackDenominator);
    x.setAttribute("backwardMeasures", backwardMeasures);
    x.setAttribute("forwardMeasures", forwardMeasures);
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
    stopRecorder();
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
    settings.sessionLabel = x->getStringAttribute("session").toStdString();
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
    const auto fallbackTempo = x->getDoubleAttribute("fallbackTempo", 120);
    settings.fallbackTempo = std::isfinite(fallbackTempo) ? jlimit(20., 400., fallbackTempo) : 120.;
    settings.fallbackNumerator = jlimit(1, 32, x->getIntAttribute("fallbackNumerator", 4));
    settings.fallbackDenominator = jlimit(1, 32, x->getIntAttribute("fallbackDenominator", 4));
    backwardMeasures = jlimit(1, 64, x->getIntAttribute("backwardMeasures", 10));
    forwardMeasures = jlimit(1, 64, x->getIntAttribute("forwardMeasures", 2));
    const auto origin = x->getDoubleAttribute("timecodeOrigin", 3600);
    timecodeOrigin = std::isfinite(origin) && origin >= 0 && origin < 86400 ? origin : 3600;
    range = {x->getStringAttribute("first").getLargeIntValue(),
             x->getStringAttribute("end").getLargeIntValue()};
    pin = x->getStringAttribute("pin", "-1").getLargeIntValue();
}
AudioProcessor *JUCE_CALLTYPE createPluginFilter() {
    return new Tape;
}
