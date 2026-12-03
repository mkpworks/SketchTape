#include "Plugin.h"
#include "Theme.h"
#include <CoreFoundation/CFRunLoop.h>
#include <CoreMIDI/MIDIServices.h>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>
using namespace sketch;
using namespace juce;
namespace fs = std::filesystem;
void check(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
template <typename Match> bool findVisible(Component &root, Match match) {
    for (auto *child : root.getChildren()) {
        if (child == nullptr || !child->isVisible())
            continue;
        if (match(*child) || findVisible(*child, match))
            return true;
    }
    return false;
}
struct Clock final : AudioPlayHead {
    PositionInfo p;
    Optional<PositionInfo> getPosition() const override {
        return p;
    }
};
// A causal 37-frame insert. The test host can explicitly schedule the source early.
struct DelayInsert {
    std::array<float, 37> memory{};
    unsigned head = 0;
    float render(float sample) {
        float out = memory[head];
        memory[head] = sample;
        head = (head + 1) % memory.size();
        return out;
    }
};
int main(int argc, char **argv) {
    auto root = fs::temp_directory_path() / ("TapeProcessor-" + uuid());
    try {
        ScopedJuceInitialiser_GUI gui;
        const bool testMidi = SystemStats::getEnvironmentVariable("SKETCH_TAPE_TEST_MIDI", "") == "1";
        MIDIClientRef midiClient = 0;
        MIDIEndpointRef source = 0;
        auto dispatch = [] { CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.10, false); };
        if (testMidi) {
            check(MIDIClientCreate(CFSTR("Sketch Tape test"), nullptr, nullptr, &midiClient) == noErr &&
                      MIDISourceCreateWithProtocol(midiClient, CFSTR("Sketch Tape marker test"),
                                                   kMIDIProtocol_1_0, &source) == noErr,
                  "create a virtual MIDI source");
            dispatch();
        }
        {
            Tape tape;
            Clock host;
            MidiBuffer events;
            AudioBuffer<float> samples(1, 64);
            samples.clear();
            tape.setPlayConfigDetails(1, 1, 48000, 64);
            tape.prepareToPlay(48000, 64);
            tape.settings.root = root / "resume";
            tape.settings.follow = false;
            tape.setPlayHead(&host);
            tape.toggleRecording();
            tape.processBlock(samples, events);
            const auto original = tape.selected;
            check(tape.recorder.elapsed() == 64, "free capture starts");
            tape.toggleRecording();
            const auto head = tape.playhead();
            tape.processBlock(samples, events);
            check(!tape.recordingEngaged() && tape.recorder.elapsed() == 64 && tape.playhead() == head,
                  "Stop freezes free capture and its playhead");
            tape.toggleRecording();
            tape.processBlock(samples, events);
            check(tape.selected == original && tape.recorder.elapsed() == 128,
                  "Record resumes the same tape without silence");
            tape.newRecording();
            check(tape.selected != original && inspect(original).frames == 128,
                  "New Recording finalizes the old tape and creates a new one");
            tape.recorder.stop();
            tape.settings.follow = true;
            tape.newRecording();
            const auto following = tape.selected;
            host.p.setIsPlaying(true);
            tape.processBlock(samples, events);
            tape.toggleRecording();
            tape.processBlock(samples, events);
            check(tape.recorder.elapsed() == 64 && !tape.recordingEngaged(),
                  "disarmed follow capture ignores running host");
            tape.toggleRecording();
            tape.processBlock(samples, events);
            check(tape.selected == following && tape.recorder.elapsed() == 128,
                  "rearming appends to the same follow tape");
            {
                std::unique_ptr<AudioProcessorEditor> ui(tape.createEditor());
                TextButton *record = nullptr, *play = nullptr, *trash = nullptr;
                for (auto *child : ui->getChildren()) {
                    if (auto *button = dynamic_cast<TextButton *>(child)) {
                        if (button->getTitle() == "Record") record = button;
                        if (button->getTitle() == "Play selection") play = button;
                        if (button->getTitle() == "Delete recording") trash = button;
                    }
                }
                TextButton *panic = nullptr, *settings = nullptr;
                for (auto *child : ui->getChildren())
                    if (auto *button = dynamic_cast<TextButton *>(child)) {
                        if (button->getTitle() == "Panic") panic = button;
                        if (button->getButtonText() == "Settings") settings = button;
                    }
                check(panic && panic->isVisible() &&
                          panic->getTooltip() == String::fromUTF8("Panic — Stop & Reset"),
                      "panic button is available");
                check(settings && panic->getRight() <= settings->getX() &&
                          std::abs(panic->getBounds().getCentreY() - settings->getBounds().getCentreY()) <= 1,
                      "panic sits immediately left of settings");
                check(record && record->isVisible() && record->getTooltip() == "Disarm" &&
                          record->getButtonText() == "DISARM",
                      "record button disarms Follow Transport");
                check(play && !play->isVisible() && !play->isEnabled(), "playback transport hides while armed");
                check(trash && !trash->isVisible(), "trash is hidden while armed");
                if (argc == 2) {
                    FileOutputStream out{File{String(argv[1]) + ".armed.png"}};
                    PNGImageFormat().writeImageToStream(ui->createComponentSnapshot(ui->getLocalBounds()), out);
                }
                record->onClick();
                check(record->isVisible() && record->getTooltip() == "Arm" && record->getButtonText() == "ARM" &&
                          !tape.recordingEngaged(),
                      "record stays visible and offers Arm when disarmed");
                check(play->isVisible() && trash->isVisible() && trash->isEnabled(),
                      "disarming automatically shows playback and deletion");
                if (argc == 2) {
                    FileOutputStream out{File{String(argv[1]) + ".disarmed.png"}};
                    PNGImageFormat().writeImageToStream(ui->createComponentSnapshot(ui->getLocalBounds()), out);
                }
                const auto safetyCheck = [&](const char *error) {
                    try {
                        tape.trashRecording(following);
                    } catch (const std::exception &e) {
                        check(String(e.what()).contains(error) && fs::exists(following) && tape.selected == following,
                              "blocked deletion keeps the recording and selection");
                        return;
                    }
                    throw std::runtime_error("Deletion should have been blocked");
                };
                tape.toggleRecording();
                safetyCheck("Stop this recording");
                tape.toggleRecording();
                const int lease = open(following.c_str(), O_RDONLY | O_DIRECTORY);
                check(lease >= 0 && flock(lease, LOCK_SH | LOCK_NB) == 0, "simulate a capture agent using the tape");
                safetyCheck("in use by Sketch Tape Capture");
                close(lease);
                check(!tape.recorder.busy() && inspect(following).frames == 128, "deleting a paused tape finalizes its writer");
            }
            tape.settings.follow = false;
            host.p.setIsPlaying(true);
            tape.toggleRecording();
            tape.processBlock(samples, events);
            const auto panicked = tape.selected;
            check(tape.recorder.busy() && tape.recorder.elapsed() == 64, "panic setup is recording");
            tape.panic();
            tape.processBlock(samples, events);
            check(!tape.recorder.busy() && !tape.recordingEngaged() && tape.recorder.status() == Status::stopped,
                  "panic stops recording and returns to idle");
            check(tape.selected == panicked && inspect(panicked).frames == 64,
                  "panic saves audio already recorded");
            check(host.p.getIsPlaying(), "panic leaves Logic transport playing");
            tape.settings.follow = true;
            tape.toggleRecording();
            check(tape.recorder.busy(), "follow can arm after panic");
            tape.panic();
            tape.processBlock(samples, events);
            check(!tape.recorder.busy() && host.p.getIsPlaying(), "panic cancels armed follow without stopping Logic");
            tape.releaseResources();
            tape.setPlayHead(nullptr);
        }
        {
            Tape named;
            named.settings.root = root / "names";
            std::unique_ptr<AudioProcessorEditor> ui(named.createEditor());
            TextEditor *project = nullptr;
            for (auto *child : ui->getChildren())
                if (auto *field = dynamic_cast<TextEditor *>(child); field && field->getTitle() == "Project name")
                    project = field;
            check(project && project->getText() == "Untitled Project",
                  "project name follows Logic, otherwise Untitled Project");
            check(named.settings.sessionLabel.empty() && !named.sessionLabelOverridden,
                  "default project name is not an override");
            auto commit = [&](const String &text) {
                project->grabKeyboardFocus();
                project->setText(text, sendNotification);
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
            };
            commit("Session A");
            check(named.settings.sessionLabel == "Session A" && named.sessionLabelOverridden,
                  "typed project name becomes the override");
            commit("");
            check(named.settings.sessionLabel.empty() && named.sessionLabelOverridden,
                  "clearing the project name stays cleared");
            MemoryBlock state;
            named.getStateInformation(state);
            Tape restored;
            restored.setStateInformation(state.getData(), int(state.getSize()));
            check(restored.sessionLabelOverridden && restored.settings.sessionLabel.empty(),
                  "cleared project name is remembered");
        }
        Tape a, b;
        Clock clock;
        MidiBuffer midi;
        constexpr int block = 64, rate = 48000, cycle = 640;
        a.setPlayConfigDetails(1, 1, rate, block);
        a.prepareToPlay(rate, block);
        a.setPlayHead(&clock);
        a.settings.root = root;
        a.settings.sessionLabel = "Test/Project";
        a.updateTrackProperties({String("Test bass"), {}});
        a.settings.follow = true;
        std::unique_ptr<AudioProcessorEditor> editor(a.createEditor());
        check(editor->getWidth() >= 740, "editor layout");
        TextButton *transportRecord = nullptr;
        for (auto *child : editor->getChildren())
            if (auto *button = dynamic_cast<TextButton *>(child); button && button->getTitle() == "Record")
                transportRecord = button;
        check(transportRecord && transportRecord->isVisible(), "record is available on open");
        bool playbackVisible = false;
        for (auto *child : editor->getChildren())
            if (child->getTitle() == "Play selection")
                playbackVisible = child->isVisible();
        check(playbackVisible, "playback controls are visible on open");
        Label *projectLabel = nullptr, *trackLabel = nullptr;
        TextEditor *projectField = nullptr, *trackField = nullptr;
        for (auto *child : editor->getChildren()) {
            if (auto *caption = dynamic_cast<Label *>(child)) {
                if (caption->getText() == "Project name") projectLabel = caption;
                if (caption->getText() == "Track name") trackLabel = caption;
            }
            if (auto *field = dynamic_cast<TextEditor *>(child)) {
                if (field->getTitle() == "Project name") projectField = field;
                if (field->getTitle() == "Track name") trackField = field;
            }
        }
        check(projectLabel && trackLabel && projectField && trackField, "project and track fields are labeled");
        check(projectLabel->getBottom() <= projectField->getY() + 1 &&
                  std::abs(projectLabel->getX() - projectField->getX()) <= 4 &&
                  trackLabel->getBottom() <= trackField->getY() + 1 &&
                  trackLabel->getX() > projectLabel->getRight(),
              "project name and track name sit above their fields");
        check(projectField->getText() == "Test/Project", "saved project name fills the field");
        check(trackField->getText() == "Test bass", "track field defaults to the Logic track");
        auto commitProject = [&](const String &text) {
            projectField->grabKeyboardFocus();
            projectField->setText(text, sendNotification);
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
        };
        commitProject("Live Name");
        check(a.settings.sessionLabel == "Live Name" && a.sessionLabelOverridden,
              "editing the project field overrides Logic");
        commitProject("Test/Project");
        check(a.settings.sessionLabel == "Test/Project" && a.sessionLabelOverridden,
              "typed project name stays after an override");
        TextButton *mode = nullptr;
        for (auto *child : editor->getChildren())
            if (auto *button = dynamic_cast<TextButton *>(child); button && button->getTitle() == "Recording mode")
                mode = button;
        check(mode && mode->getToggleState(), "Follow Transport mode");
        TextButton *freeMode = nullptr;
        for (auto *child : editor->getChildren())
            if (auto *button = dynamic_cast<TextButton *>(child); button && button->getTitle() == "Free recording mode")
                freeMode = button;
        check(freeMode, "explicit Free Record choice exists");
        freeMode->onClick();
        check(!a.settings.follow && freeMode->getToggleState() && !mode->getToggleState(), "Free Record mode");
        mode->setToggleState(true, dontSendNotification);
        mode->onClick();
        check(a.settings.follow && mode->getButtonText() == "Follow Transport", "Follow Transport restored");

        transportRecord->onClick();
        editor.reset();
        AudioBuffer<float> buffer(1, block);
        clock.p.setBpm(120);
        clock.p.setEditOriginTime(7200.25);
        clock.p.setIsLooping(true);
        clock.p.setLoopPoints(AudioPlayHead::LoopPoints{0, cycle / 24000.});
        clock.p.setIsPlaying(true);
        clock.p.setTimeSignature(AudioPlayHead::TimeSignature{4, 4});
        a.setNonRealtime(true);
        buffer.clear();
        a.processBlock(buffer, midi);
        a.setNonRealtime(false);
        a.processBlockBypassed(buffer, midi);
        check(a.recorder.elapsed() == 0, "bypass/offline");
        DelayInsert upstream;
        for (int pos = 0; pos < 3 * cycle; pos += block) {
            clock.p.setTimeInSamples(pos % cycle);
            clock.p.setPpqPosition((pos % cycle) / 24000.);
            std::array<float, block> expected;
            for (int i = 0; i < block; ++i) {
                // Pass 1: no PDC. Passes 2 and 3: host advances the source by 37 frames.
                int impulse = pos < cycle ? 100 : 63;
                expected[i] = upstream.render((pos + i) % cycle == impulse ? .75f : 0.f);
                buffer.setSample(0, i, expected[i]);
            }
            a.processBlock(buffer, midi);
            for (int i = 0; i < block; ++i)
                check(buffer.getSample(0, i) == expected[i], "pass-through");
            if (pos == cycle + block) {
                const auto head = a.playhead();
                check(a.recorder.mark(), "mark while editor is closed");
                check(marks(a.selected).front() == head, "recording marker matches live playhead");
            }
        }
        a.recorder.stop();
        auto path = a.selected;
        auto info = inspect(path);
        std::array<float, cycle * 3> samples;
        readSamples(path, info, 0, samples.size(), samples.data());
        check(info.frames == 3 * cycle && samples[137] == .75f && samples[cycle + 100] == .75f,
              "latency insert placement");
        check(recordedTimecodeOrigin(path, cycle) == 7200.25,
              "host timecode origin is persisted with the recording");
        auto marked = passage(path, marks(path).front(), false);
        check(marked.range.first == cycle && marked.range.end == 2 * cycle, "pass alignment");
        a.pin = marks(path).front();
        a.range = marked.range;
        a.preview.position = (marked.range.first + marked.range.end) / 2;
        check(path.filename().string().starts_with("Test_Project_Test bass_"),
              "project and track in recording name");
        {
            std::unique_ptr<AudioProcessorEditor> shot(a.createEditor());
            Component *wave = nullptr;
            for (auto *child : shot->getChildren())
                if (child->getTitle() == "Waveform selection and overview")
                    wave = child;
            Component *overlay = nullptr;
            for (auto *component : shot->getChildren())
                for (auto *child : component->getChildren())
                    if (child->getTitle() == "Drag selected waveform into project")
                        overlay = child;
            check(wave && overlay, "waveform drag target exists");
            const float bodyY = (sketch::ui::waveRuler(wave->getHeight()) +
                                 sketch::ui::waveOverviewTop(wave->getHeight())) *
                                0.5f;
            auto waveMouse = [&](float x, float downX, bool dragged) {
                return MouseEvent(Desktop::getInstance().getMainMouseSource(), {x, bodyY},
                                  ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, wave, wave,
                                  Time::getCurrentTime(), {downX, bodyY}, Time::getCurrentTime(), 1, dragged);
            };
            int runStart = -1, bodyStart = -1, bodyEnd = -1;
            for (int x = 0; x < wave->getWidth(); ++x) {
                wave->mouseMove(waveMouse(float(x), float(x), false));
                const bool hand = wave->getMouseCursor() == MouseCursor::DraggingHandCursor;
                if (hand && runStart < 0)
                    runStart = x;
                if (!hand && runStart >= 0) {
                    if (x - runStart > 24)
                        bodyStart = runStart, bodyEnd = x;
                    runStart = -1;
                }
            }
            check(bodyEnd > bodyStart, "completed selection can be held for export");
            const float holdX = (bodyStart + bodyEnd) * 0.5f;
            wave->mouseDown(waveMouse(holdX, holdX, false));
            for (int i = 0; i < 40 && !overlay->isVisible(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                Timer::callPendingTimersSynchronously();
            }
            check(overlay->isVisible() && overlay->getMouseCursor() == MouseCursor::WaitCursor,
                  "waveform in preparation mode");
            wave->mouseUp(waveMouse(holdX, holdX, false));
            for (int i = 0; i < 300 && overlay->getMouseCursor() != MouseCursor::DraggingHandCursor; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                Timer::callPendingTimersSynchronously();
            }
            check(overlay->getMouseCursor() == MouseCursor::DraggingHandCursor && overlay->getWidth() > 8,
                  "waveform drag target ready");
            auto materialized = fs::directory_iterator(path / "Exports")->path();
            check(materialized.filename().string().starts_with("Test_Project_Test bass_"),
                  "project WAV name");
            check(fs::file_size(materialized) == 654 + cycle * 4, "ready drag has exact playable file");
            std::ifstream waveFile(materialized, std::ios::binary);
            waveFile.seekg(44 + 338);
            uint64_t timestamp = 0;
            waveFile.read(reinterpret_cast<char *>(&timestamp), 8);
            check(timestamp == uint64_t(7200.25 * rate),
                  "host timecode origin overrides the default on export");
            if (argc == 2) {
                auto image = shot->createComponentSnapshot(shot->getLocalBounds());
                FileOutputStream out{File{String(argv[1])}};
                out.setPosition(0);
                out.truncate();
                PNGImageFormat().writeImageToStream(image, out);
            }
            const auto keptPin = a.pin;
            const auto keptRange = a.range;
            a.pin = -1;
            a.range = {};
            for (int i = 0; i < 20 && overlay->isVisible(); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                Timer::callPendingTimersSynchronously();
            }
            check(!overlay->isVisible(), "changing the selection leaves drag mode");
            a.pin = keptPin;
            a.range = keptRange;
            check(a.range.first == cycle && a.range.end == 2 * cycle, "selection remains available for editing");
            TextButton *markButton = nullptr, *stopButton = nullptr, *settingsButton = nullptr,
                       *markersButton = nullptr, *playButton = nullptr;
            for (auto *child : shot->getChildren()) {
                if (auto *button = dynamic_cast<TextButton *>(child)) {
                    if (button->getTitle() == "Mark passage") markButton = button;
                    if (button->getTitle() == "Stop") stopButton = button;
                    if (button->getTitle() == "Play selection") playButton = button;
                    if (button->getButtonText() == "Settings") settingsButton = button;
                    if (button->getButtonText() == "Markers") markersButton = button;
                }
            }
            check(markButton && stopButton && settingsButton && markersButton && playButton && wave,
                  "playhead, marker and settings controls");
            const auto savedPin = a.pin;
            const auto savedRange = a.range;
            AudioBuffer<float> transportProbe(1, 0);
            clock.p.setIsPlaying(false);
            a.processBlock(transportProbe, midi);
            check(!a.isPreviewOnlyPlaying(), "stopped preview leaves Space to the host");
            a.preview.play(path, info, marked.range, cycle + 123);
            check(a.isPreviewOnlyPlaying(), "preview can use Space when host transport is stopped");
            clock.p.setIsPlaying(true);
            a.processBlock(transportProbe, midi);
            check(!a.isPreviewOnlyPlaying(), "running host transport takes Space priority during preview");
            clock.p.setIsPlaying(false);
            a.processBlock(transportProbe, midi);
            markButton->onClick();
            check(marks(path).front() == cycle + 123 && a.preview.playing && !a.preview.paused &&
                      a.range.first == savedRange.first && a.range.end == savedRange.end,
                  "playback mark uses exact playhead without interrupting playback or selection");
            AudioBuffer<float> audition(1, block);
            for (int i = 0; i < 100 && a.playhead() == cycle + 123; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                audition.clear();
                a.preview.mix(audition.getArrayOfWritePointers(), 1, block);
            }
            const auto audibleHead = a.playhead();
            check(audibleHead > cycle + 123, "rendered preview advances playhead");
            markButton->onClick();
            check(marks(path).front() == audibleHead && a.preview.playing, "mark follows rendered playback");

            a.preview.paused = true;
            check(!a.isPreviewOnlyPlaying(), "paused preview leaves Space to the host");
            a.preview.position = cycle + 257;
            markButton->onClick();
            check(marks(path).front() == cycle + 257 && a.preview.paused, "paused marker uses playhead");
            if (Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
                const auto markerFrame = a.playhead();
                const auto markerId = namedMarkers(path, 0).front().id;
                auto chooseMarkerAction = [&](bool rename) {
                    markersButton->onClick();
                    auto *menu = Component::getCurrentlyModalComponent();
                    check(menu && menu->getParentComponent() == shot.get(), "markers menu shares the editor view");
                    menu->keyPressed(KeyPress(KeyPress::downKey));
                    menu->keyPressed(KeyPress(KeyPress::rightKey));
                    auto *actions = Component::getCurrentlyModalComponent();
                    check(actions && actions != menu && actions->getParentComponent() == shot.get(),
                          "marker submenu shares the editor view");
                    if (rename)
                        actions->keyPressed(KeyPress(KeyPress::downKey));
                    actions->keyPressed(KeyPress(KeyPress::returnKey));
                    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
                };
                a.preview.stop();
                a.range = {0, markerFrame - 1};
                chooseMarkerAction(false);
                check(a.playhead() == markerFrame && a.range.end <= a.range.first,
                      "marker menu jumps to the selected frame and clears the old selection");
                a.preview.loop = false;
                playButton->onClick();
                check(a.preview.playing && a.playhead() == markerFrame,
                      "with loop off, play starts at the jumped marker");
                stopButton->onClick();
                a.preview.loop = true;
                a.preview.position = markerFrame;
                playButton->onClick();
                check(a.preview.playing && a.playhead() == 0,
                      "with loop on and no selection, play starts at the beginning");
                stopButton->onClick();
                a.preview.position = markerFrame;
                a.range = savedRange;
                chooseMarkerAction(true);
                auto *renameDialog = dynamic_cast<AlertWindow *>(Component::getCurrentlyModalComponent());
                check(renameDialog && renameDialog->getParentComponent() == shot.get(),
                      "marker menu opens a rename dialog in the editor");
                renameDialog->getTextEditor("name")->setText("Take to keep");
                renameDialog->exitModalState(1);
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
                const auto renamed = namedMarkers(path, 0).front();
                check(renamed.id == markerId && renamed.name == "Take to keep", "marker menu saves the new name");
            }
            stopButton->onClick();
            check(a.playhead() == cycle + 257 && !a.preview.playing, "stop retains playhead");
            const auto beforeDuplicate = marks(path);
            markButton->onClick();
            check(marks(path) == beforeDuplicate, "mark at an existing position adds no duplicate");
            a.preview.position = 0;
            markButton->onClick();
            check(marks(path).front() == 0, "marker at tape start");
            a.preview.position = info.frames;
            markButton->onClick();
            check(marks(path).front() == info.frames, "marker at tape end");
            bool rejected = false;
            try { saveMarker(path, info.frames + 1); } catch (...) { rejected = true; }
            check(rejected && marks(path).front() == info.frames, "out-of-range marker rejected");
            a.preview.position = cycle + 257;
            markButton->onClick();
            for (auto size : {juce::Point<int>(740, 480), juce::Point<int>(960, 600),
                              juce::Point<int>(1280, 860)}) {
                shot->setSize(size.x, size.y);
                markButton->onClick(); // Refresh the centred viewport at each size.
                const auto headImage = wave->createComponentSnapshot(wave->getLocalBounds());
                check(headImage.getPixelAt(wave->getWidth() / 2, sketch::ui::wavePlayheadSampleY(wave->getHeight())) == sketch::ui::blue,
                      "contrasting playhead remains centred at each window size");
                for (auto *child : shot->getChildren())
                    if (child->isVisible())
                        check(shot->getLocalBounds().contains(child->getBounds()), "controls fit window");
                if (argc == 2) {
                    FileOutputStream out{File{String(argv[1]) + "." + String(size.x) + ".png"}};
                    out.setPosition(0); out.truncate();
                    PNGImageFormat().writeImageToStream(shot->createComponentSnapshot(shot->getLocalBounds(), true, 2.f), out);
                }
            }
            if (argc == 2) {
                shot->setSize(960, 600);
                for (auto *child : shot->getChildren()) {
                    if (auto *button = dynamic_cast<TextButton *>(child);
                        button && button->getButtonText().contains("Video & Capture")) {
                        button->onClick();
                        FileOutputStream out{File{String(argv[1]) + ".capture.png"}};
                        out.setPosition(0); out.truncate();
                        PNGImageFormat().writeImageToStream(shot->createComponentSnapshot(shot->getLocalBounds()), out);
                        button->onClick();
                        break;
                    }
                }
                shot->setSize(1280, 860);
            }
            a.preview.position = info.frames / 2;
            markButton->onClick();
            const auto rulerImage = wave->createComponentSnapshot(wave->getLocalBounds());
            const int rulerY = sketch::ui::waveOverviewTickY(rulerImage.getHeight());
            int tickCount = 0;
            for (int x = 0; x < rulerImage.getWidth(); ++x)
                if (rulerImage.getPixelAt(x, rulerY) != sketch::ui::background)
                    ++tickCount;
            check(tickCount == 4, "40 ms overview draws four time ticks");
            for (int tick = 1; tick <= 4; ++tick) {
                const int x = std::min(rulerImage.getWidth() - 1,
                                       roundToInt(tick * rulerImage.getWidth() / 4.0));
                check(rulerImage.getPixelAt(x, rulerY) != sketch::ui::background,
                      "overview time ticks are evenly spaced");
            }
            auto viewport = [&] {
                const auto image = wave->createComponentSnapshot(wave->getLocalBounds());
                int bestStart = 0, bestLength = 0, start = 0, length = 0;
                for (int x = 0; x < image.getWidth(); ++x) {
                    if (image.getPixelAt(x, sketch::ui::waveOverviewBorderY(image.getHeight())) == sketch::ui::blue) {
                        if (!length) start = x;
                        if (++length > bestLength) { bestStart = start; bestLength = length; }
                    } else length = 0;
                }
                check(bestLength > 5, "overview viewport border visible");
                return Rectangle<int>(bestStart, 0, bestLength, 1);
            };
            auto mouse = [&](float x, float downX, bool dragged) {
                const float y = float(sketch::ui::waveOverviewHitY(wave->getHeight()));
                return MouseEvent(Desktop::getInstance().getMainMouseSource(), {x, y},
                                  ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, wave, wave,
                                  Time::getCurrentTime(), {downX, y}, Time::getCurrentTime(), 1, dragged);
            };
            auto gesture = [&](float start, float end) {
                wave->mouseDown(mouse(start, start, false));
                wave->mouseDrag(mouse(end, start, true));
                wave->mouseUp(mouse(end, start, true));
            };
            const Frame overviewMarker = cycle + 257;
            const int markerX = roundToInt(double(overviewMarker) * wave->getWidth() / info.frames);
            check(rulerImage.getPixelAt(markerX, sketch::ui::waveOverviewHitY(wave->getHeight())) == sketch::ui::amber,
                  "overview shows the marker at its full-tape position");
            wave->mouseDown(mouse(float(markerX), float(markerX), false));
            wave->mouseUp(mouse(float(markerX), float(markerX), false));
            check(a.playhead() == overviewMarker, "clicking an overview marker jumps to its frame");
            a.preview.position = info.frames / 2;
            markButton->onClick();
            const auto fullView = viewport();
            const float rightGrip = float(fullView.getRight() - 2);
            gesture(rightGrip, rightGrip - float(fullView.getWidth() / 2));
            const auto initialView = viewport();
            check(std::abs(initialView.getWidth() - fullView.getWidth() / 2) <= 2,
                  "overview grip sets visible duration");
            const auto initialHead = a.playhead();
            a.range = {0, 50};
            const auto initialRange = a.range;
            const float grab = float(initialView.getX() + initialView.getWidth() / 3);
            wave->mouseDown(mouse(grab, grab, false));
            check(viewport() == initialView, "body grab does not jump to centre");
            wave->mouseDrag(mouse(grab + 60, grab, true));
            const auto moving = wave->createComponentSnapshot(wave->getLocalBounds());
            check(moving.getPixelAt(wave->getWidth() / 2, sketch::ui::wavePlayheadSampleY(wave->getHeight())) == sketch::ui::blue,
                  "playhead stays centred while dragging the overview box");
            wave->mouseUp(mouse(grab + 60, grab, true));
            const auto panned = viewport();
            check(std::abs(panned.getX() - initialView.getX() - 60) <= 2 &&
                      std::abs(panned.getWidth() - initialView.getWidth()) <= 2,
                  "body drag pans without resizing");
            const auto pannedHead = a.playhead();
            check(pannedHead == initialHead + std::llround(60.0 * info.frames / wave->getWidth()) &&
                      a.range.first == initialRange.first && a.range.end == initialRange.end,
                  "overview pan cues the centre and preserves the audio selection");
            a.preview.loop = false;
            playButton->onClick();
            check(a.preview.playing && a.playhead() == pannedHead &&
                      a.range.first == initialRange.first && a.range.end == initialRange.end,
                  "with loop off, play starts at the audio under the playhead");
            stopButton->onClick();
            a.preview.loop = true;
            a.preview.position = pannedHead;
            playButton->onClick();
            check(a.preview.playing && a.playhead() == initialRange.first &&
                      a.range.first == initialRange.first && a.range.end == initialRange.end,
                  "with loop on, play starts at the selected loop");
            stopButton->onClick();
            a.preview.loop = false;
            const auto beforeGrip = viewport();
            gesture(float(beforeGrip.getX() + 2), float(beforeGrip.getX() + 62));
            const auto leftResized = viewport();
            check(std::abs(leftResized.getX() - beforeGrip.getX() - 60) <= 2 &&
                      std::abs(leftResized.getRight() - beforeGrip.getRight()) <= 2,
                  "left grip resizes with right edge anchored");
            gesture(float(leftResized.getRight() - 2), float(leftResized.getRight() - 62));
            const auto rightResized = viewport();
            check(std::abs(rightResized.getX() - leftResized.getX()) <= 2 &&
                      std::abs(rightResized.getRight() - leftResized.getRight() + 60) <= 2,
                  "right grip resizes with left edge anchored");
            gesture(float(rightResized.getX() + 2), float(wave->getWidth() + 100));
            const auto minimumView = viewport();
            check(minimumView.getWidth() >= int(256.0 * wave->getWidth() / info.frames) - 2,
                  "crossing grips clamps to usable minimum width");
            gesture(float(minimumView.getCentreX()), -1000.f);
            check(viewport().getX() == 0, "pan clamps at tape start");
            check(a.playhead() == 0, "first sample can sit under the centred playhead");
            const auto atStartImage = wave->createComponentSnapshot(wave->getLocalBounds());
            check(atStartImage.getPixelAt(8, sketch::ui::wavePlayheadSampleY(wave->getHeight())) == sketch::ui::leader,
                  "left leader is empty darkened tape");
            const auto atStart = viewport();
            gesture(float(atStart.getCentreX()), float(wave->getWidth() + 1000));
            check(std::abs(viewport().getRight() - wave->getWidth()) <= 1, "pan clamps at tape end");
            check(a.playhead() == info.frames, "end of the recording can sit under the centred playhead");
            const auto atEndImage = wave->createComponentSnapshot(wave->getLocalBounds());
            check(atEndImage.getPixelAt(wave->getWidth() - 8, sketch::ui::wavePlayheadSampleY(wave->getHeight())) == sketch::ui::leader,
                  "right leader is empty darkened tape");
            a.preview.play(path, info, marked.range, cycle + 123);
            const auto playingHead = a.playhead();
            const auto atEnd = viewport();
            gesture(float(atEnd.getCentreX()), float(atEnd.getCentreX() - 100));
            check(a.preview.playing && a.playhead() != playingHead,
                  "overview navigation re-cues active playback at the new centre");
            markButton->onClick();
            const auto browsed = viewport();
            markButton->onClick();
            check(viewport() == browsed, "playback refresh retains manual viewport");
            stopButton->onClick();
            const auto followed = wave->createComponentSnapshot(wave->getLocalBounds());
            check(followed.getPixelAt(wave->getWidth() / 2, sketch::ui::wavePlayheadSampleY(wave->getHeight())) == sketch::ui::blue,
                  "stopping playback restores centred following");
            a.preview.stop();
            settingsButton->onClick();
            check(!wave->isVisible(), "settings hides tape controls");
            const bool foundFolder = findVisible(*shot, [](Component &child) {
                auto *button = dynamic_cast<TextButton *>(&child);
                return button && button->getButtonText() == "Choose Folder...";
            });
            const bool foundOrigin = findVisible(*shot, [](Component &child) {
                auto *button = dynamic_cast<TextButton *>(&child);
                return button && button->getButtonText().startsWith("Default start");
            });
            check(foundFolder && foundOrigin, "folder and default start on settings page");
            if (argc == 2) {
                shot->setSize(740, 480);
                FileOutputStream out{File{String(argv[1]) + ".settings.png"}};
                out.setPosition(0); out.truncate();
                PNGImageFormat().writeImageToStream(shot->createComponentSnapshot(shot->getLocalBounds(), true, 2.f), out);
            }
            settingsButton->onClick();
            check(wave->isVisible(), "settings returns to tape");
            TextButton *libraryButton = nullptr;
            for (auto *child : shot->getChildren())
                if (auto *button = dynamic_cast<TextButton *>(child);
                    button && button->getButtonText() == "Stored Recordings")
                    libraryButton = button;
            check(libraryButton, "stored recordings button");
            libraryButton->onClick();
            auto *library = Component::getCurrentlyModalComponent();
            TableListBox *table = nullptr;
            if (library)
                for (auto *child : library->getChildren())
                    if (auto *list = dynamic_cast<TableListBox *>(child))
                        table = list;
            // The list now scans on a worker; pump the message loop for its completion.
            for (int attempt=0; table && table->getNumRows()!=1 && attempt<30; ++attempt) dispatch();
            check(table && table->getNumRows() == 1, "stored recording appears in the table");
            ToggleButton *projectFilter=nullptr;
            for(auto *child:library->getChildren()) if(auto *toggle=dynamic_cast<ToggleButton *>(child);
                toggle && toggle->getButtonText()=="Show only this project's files") projectFilter=toggle;
            check(projectFilter && projectFilter->getToggleState(), "project scope defaults to checked");
            auto &header = table->getHeader();
            check(header.getNumColumns(true) == 8 && header.getColumnName(1) == "Project" &&
                      header.getColumnName(2) == "Track" && header.getColumnName(3) == "Date" &&
                      header.getColumnName(4) == "Duration" && header.getColumnName(5) == "Delete" &&
                      header.getColumnName(6)=="Title" && header.getColumnName(7)=="Size" && header.getColumnName(8)=="Format / Archive",
                  "recording table shows metadata and a per-recording delete action");
            check(dynamic_cast<TextButton *>(table->getCellComponent(5, 0)), "stored recording has a clickable trash icon");
            for (auto *child : library->getChildren())
                if (auto *button = dynamic_cast<TextButton *>(child); button && button->getButtonText() == "Settings")
                    button->onClick();
            check(!library->isVisible() && settingsButton->getButtonText() == "Back to Recordings",
                  "the recordings browser can open settings");
            const bool foundDeletePreference = findVisible(*shot, [](Component &child) {
                auto *button = dynamic_cast<ToggleButton *>(&child);
                return button && button->getButtonText() == "Don't ask before deleting recordings" &&
                       !button->getBounds().isEmpty();
            });
            check(foundDeletePreference, "deletion preference is visible in settings");
            settingsButton->onClick();
            check(library->isVisible(), "closing settings returns to the recordings browser");
            for(int attempt=0;table->getNumRows()!=1 && attempt<30;++attempt)dispatch();
            check(table->getNumRows()==1,"recording list reloads after settings");
            table->getTableListBoxModel()->sortOrderChanged(4, false);
            if (argc == 2) {
                FileOutputStream out{File{String(argv[1]) + ".library.png"}};
                PNGImageFormat().writeImageToStream(library->createComponentSnapshot(library->getLocalBounds()), out);
            }
            table->getTableListBoxModel()->sortOrderChanged(2, true);
            table->getTableListBoxModel()->returnKeyPressed(0);
            check(a.selected == path && a.pin == -1 && a.range.end == 0 && !library->isVisible(),
                  "choosing a table row loads the original recording path and clears the selection");
            a.preview.stop();
            a.pin = savedPin;
            a.range = savedRange;

        }
        if (testMidi) {
            String sourceId;
            for (const auto &device : MidiInput::getAvailableDevices())
                if (device.name.contains("Sketch Tape marker test"))
                    sourceId = device.identifier;
            if (sourceId.isEmpty()) {
                std::cerr << "Core MIDI sources: " << MIDIGetNumberOfSources() << "\n";
                for (const auto &device : MidiInput::getAvailableDevices())
                    std::cerr << device.name << " (" << device.identifier << ")\n";
            }
            check(sourceId.isNotEmpty(), "virtual MIDI source appears in the input list");
            auto send = [&](UInt32 word) {
                MIDIEventList events{};
                auto *packet = MIDIEventListInit(&events, kMIDIProtocol_1_0);
                MIDIEventListAdd(&events, sizeof(events), packet, 0, 1, &word);
                check(MIDIReceivedEventList(source, &events) == noErr, "send virtual MIDI message");
            };
            a.setMarkerMidiDevice(sourceId);
            dispatch();
            const auto beforeMidi = marks(path).size();
            a.preview.position = 401;
            send(0x20903c64); // Channel 1, notes 60 and 61.
            send(0x20903d64);
            send(0x20803c00);
            dispatch();
            check(marks(path).size() == beforeMidi + 1 && marks(path).front() == 401,
                  "MIDI note-on with the editor closed adds one marker per location");
            a.preview.position = 403;
            send(0x20914864); // Channel 2, note 72.
            dispatch();
            check(marks(path).front() == 403, "any MIDI channel and pitch can trigger a marker");
            a.setMarkerMidiDevice({});
            dispatch();
            a.preview.position = 405;
            send(0x20903e64);
            dispatch();
            check(marks(path).front() == 403, "MIDI off blocks marker triggers");
            MIDIClientDispose(midiClient);
        }
        a.markerSpace = false;
        a.markerHotkey = KeyPress::createFromDescription("F8");
        a.timecodeOrigin = 1800.5;
        MemoryBlock state;
        a.getStateInformation(state);
        b.setStateInformation(state.getData(), int(state.getSize()));
        check(!b.markerSpace && b.markerHotkey == a.markerHotkey && b.getMarkerMidiDevice().isEmpty() &&
                  b.timecodeOrigin == 1800.5 && b.selected == a.selected && b.range.first == cycle &&
                  b.pin == a.pin && b.settings.instanceId != a.settings.instanceId &&
                  b.settings.projectId == a.settings.projectId && !b.settings.projectId.empty() &&
                  b.settings.sessionId == a.settings.sessionId && !b.recorder.busy() && !b.preview.playing &&
                  state.getSize() < 4096,
              "restore and duplicate state");
        b.setPlayConfigDetails(1, 1, rate, block);
        b.prepareToPlay(rate, block);
        b.toggleCapture();
        a.toggleCapture();
        check(b.recorder.folder() != a.recorder.folder(), "independent active files");
        a.setPlayHead(&clock);
        a.preview.loop = false;
        a.preview.play(path, info, marked.range);
        float peak = 0;
        for (int j = 0; j < 100 && a.preview.playing; ++j) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            buffer.clear();
            a.processBlock(buffer, midi);
            peak = std::max(peak, buffer.getMagnitude(0, block));
        }
        check(peak == .75f, "audition reached output");
        a.releaseResources();
        info = inspect(a.selected);
        std::vector<float> silence(info.frames);
        readSamples(a.selected, info, 0, (int)info.frames, silence.data());
        check(std::all_of(silence.begin(), silence.end(), [](float f) { return f == 0; }),
              "preview was captured internally");
        b.prepareToPlay(44100, block);
        check(!b.recorder.busy(), "format change finalizes");
        a.setPlayHead(nullptr);
        fs::remove_all(root);
        std::cout << "PASS processor/editor lifecycle, offline/bypass, closed editor, mono pass-through, "
                     "latency insert (137 without PDC, 100 with simulated 37-frame PDC), no preview "
                     "recapture, ready drag file, state restore, duplicate IDs/files, rate change, exact playback/paused/stopped "
                     "markers, centred playhead, recording modes, settings page, overview pan/resize and cursor isolation\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
