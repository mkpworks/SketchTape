#include "Plugin.h"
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
        recorder.stop();
    }
    recorder.interrupt();
    settings.rate = rate;
    settings.channels = channels;
}
void Tape::releaseResources() {
    std::lock_guard lock(controls);
    hostTransportStopped = false;
    hostTransportRunning = false;
    preview.stop();
    recorder.stop();
}
void Tape::updateTrackProperties(const TrackProperties &props) {
    std::lock_guard lock(controls);
    hostName = props.name.value_or(String()).toStdString();
}
void Tape::toggleCapture() {
    std::lock_guard lock(controls);
    if (recorder.busy()) {
        recorder.stop();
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
std::optional<Frame> Tape::addMarker() {
    std::lock_guard lock(controls);
    if (selected.empty())
        return {};
    const auto frame = playhead();
    if (preview.position.load() < 0 && selected == recorder.folder() && recorder.capturing()) {
        if (!recorder.mark())
            return {};
    } else {
        if (inspect(selected).frames <= 0)
            return {};
        if (!saveMarker(selected, frame))
            return {};
    }
    pin = -1;
    ++markerRevision;
    return frame;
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
    bool transportRunning = false;
    if (auto *h = getPlayHead())
        if (auto p = h->getPosition()) {
            t.sample = p->getTimeInSamples().orFallback(INT64_MIN);
            t.beat = p->getPpqPosition().orFallback(NAN);
            t.bar = p->getPpqPositionOfLastBarStart().orFallback(NAN);
            t.timecodeOrigin = p->getEditOriginTime().orFallback(NAN);
            t.bpm = p->getBpm().orFallback(NAN);
            t.playing = p->getIsPlaying();
            transportRunning = t.playing || p->getIsRecording();
            transportStopped = !transportRunning;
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
    hostTransportRunning = !offline && transportRunning;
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
    settings.sessionLabel = x->getStringAttribute("session").toStdString();
    settings.label = x->getStringAttribute("label").toStdString();
    settings.follow = x->getBoolAttribute("follow");
    markerSpace = x->getBoolAttribute("markerSpace", true);
    markerHotkey = KeyPress::createFromDescription(x->getStringAttribute("markerHotkey"));
    setMarkerMidiDevice(x->getStringAttribute("markerMidiDevice"));
    preview.loop = x->getBoolAttribute("loopPreview", true);
    minutes = jlimit(0., 100000., x->getDoubleAttribute("minutes", 60));
    const auto origin = x->getDoubleAttribute("timecodeOrigin", 3600);
    timecodeOrigin = std::isfinite(origin) && origin >= 0 && origin < 86400 ? origin : 3600;
    range = {x->getStringAttribute("first").getLargeIntValue(),
             x->getStringAttribute("end").getLargeIntValue()};
    pin = x->getStringAttribute("pin", "-1").getLargeIntValue();
}
AudioProcessor *JUCE_CALLTYPE createPluginFilter() {
    return new Tape;
}
