#include "Brand.h"
#include "HostProject.h"
#include "Library.h"
#include "License.h"
#include "Media.h"
#include "Playback.h"
#include "RecordingId.h"
#include "RecordingState.h"
#include "Theme.h"
#include "TransportControls.h"
#include "Updates.h"
#include "VideoCapture.h"
#include "VideoClock.h"
#include "WorkspaceHost.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <cmath>
#include <cstdio>
#include <future>
#include <thread>
using namespace juce;
using namespace sketch;
namespace {
using namespace sketch::ui;
String clockTime(Frame frames, double rate) {
    auto s = rate > 0 ? int64_t(frames / rate) : 0;
    return String(s / 3600) + ":" + String((s / 60) % 60).paddedLeft('0', 2) + ":" +
           String(s % 60).paddedLeft('0', 2);
}
String originLabel(double seconds) {
    auto ms = std::llround(seconds * 1000);
    auto text = clockTime(ms, 1000).paddedLeft('0', 8);
    return ms % 1000 ? text + "." + String(ms % 1000).paddedLeft('0', 3) : text;
}
String gigabytes(uint64_t bytes) {
    auto text = String(double(bytes) / double(uint64_t(1) << 30), 4);
    return text.trimCharactersAtEnd("0").trimCharactersAtEnd(".");
}
void fitLabel(Label &label, bool bold, bool mono = false) {
    label.setMinimumHorizontalScale(1.f);
    const float size = sketch::ui::scaledText(float(label.getHeight()), bold ? 0.62f : 0.58f);
    label.setFont(mono ? FontOptions(Font::getDefaultMonospacedFontName(), size, Font::bold)
                       : FontOptions(size, bold ? Font::bold : Font::plain));
}
void fitField(TextEditor &editor) {
    editor.applyFontToAllText(Font(FontOptions(sketch::ui::scaledText(float(editor.getHeight()), 0.55f))));
}
var libraryCall(const sketch::Path &root, DynamicObject *request) {
    char *catalog = sketch_catalog_path(root.string().c_str());
    const auto body = JSON::toString(var(request));
    char *result = sketch_library_request(root.string().c_str(), catalog ? catalog : "", body.toRawUTF8());
    sketch_catalog_path_free(catalog);
    if (!result)
        throw std::runtime_error("Library service unavailable");
    const String text = String::fromUTF8(result);
    sketch_library_free(result);
    const var parsed = JSON::parse(text);
    if (auto *object = parsed.getDynamicObject())
        if (object->hasProperty("error"))
            throw std::runtime_error(object->getProperty("error").toString().toStdString());
    return parsed;
}
void fitWrappingLabel(Label &label, float rowHeight) {
    label.setMinimumHorizontalScale(1.f);
    label.setJustificationType(Justification::topLeft);
    label.setFont(FontOptions(sketch::ui::scaledText(std::max(1.f, rowHeight), 0.52f)));
}
String timelineTime(Frame position, double rate, int digits = 1) {
    if (rate <= 0)
        return {};
    const int scale = digits == 1 ? 10 : 1000;
    auto units = std::llround(std::abs(double(position)) * scale / rate);
    return String(position < 0 && units > 0 ? "-" : "") + String(units / (60 * scale)) + ":" +
           String((units / scale) % 60).paddedLeft('0', 2) + "." +
           String(units % scale).paddedLeft('0', digits);
}
double overviewTickSpacing(double duration) {
    const double unit = duration >= 4 * 3600 ? 3600 : duration >= 4 * 60 ? 60 : 1;
    const double ideal = duration / (duration < 1 ? 4 : 10);
    const double base = unit * std::pow(10., std::floor(std::log10(ideal / unit)));
    double spacing = base;
    for (double multiple : {2., 2.5, 5., 10.}) {
        if (spacing >= ideal || base * multiple > duration / 4)
            break;
        spacing = base * multiple;
    }
    return spacing;
}
String overviewTime(double seconds) {
    if (seconds < 1)
        return String(seconds * 1000, 4).trimCharactersAtEnd("0").trimCharactersAtEnd(".") + " ms";
    const auto milliseconds = std::llround(seconds * 1000);
    if (seconds >= 3600)
        return clockTime(milliseconds, 1000);
    return timelineTime(milliseconds, 1000, 3).trimCharactersAtEnd("0").trimCharactersAtEnd(".");
}
String formatTimeOfDay(double unixSeconds) {
    if (!std::isfinite(unixSeconds))
        return {};
    const Time when(std::llround(unixSeconds * 1000.0));
    auto clock = when.formatted("%l:%M:%S %p").trimStart();
    const Time now = Time::getCurrentTime();
    if (when.getYear() != now.getYear() || when.getMonth() != now.getMonth() ||
        when.getDayOfMonth() != now.getDayOfMonth())
        return when.formatted("%b ") + String(when.getDayOfMonth()) + ", " + clock;
    return clock;
}
class ClockReadout final : public Component, public SettableTooltipClient {
  public:
    void setReadout(const String &running, const String &captured) {
        if (running == runningTime && captured == capturedTime)
            return;
        runningTime = running;
        capturedTime = captured;
        const auto spoken = captured.isEmpty() ? running : running + ", " + captured;
        setTitle(spoken);
        setDescription(spoken);
        setTooltip(captured.isEmpty() ? "Running time"
                                      : "Running time " + running + "\nCaptured at " + captured);
        repaint();
    }
    void paint(Graphics &g) override {
        auto area = getLocalBounds().toFloat().reduced(0.f, getHeight() * 0.04f);
        const bool split = capturedTime.isNotEmpty();
        auto top = area.removeFromTop(split ? area.getHeight() * 0.56f : area.getHeight());
        g.setColour(ink);
        g.setFont(FontOptions(Font::getDefaultMonospacedFontName(), std::max(1.f, top.getHeight() * 0.78f), Font::bold));
        g.drawFittedText(runningTime, top.toNearestInt(), Justification::centredRight, 1);
        if (!split)
            return;
        g.setColour(muted);
        g.setFont(FontOptions(Font::getDefaultMonospacedFontName(), std::max(1.f, area.getHeight() * 0.72f), Font::plain));
        g.drawFittedText(capturedTime, area.toNearestInt(), Justification::centredRight, 1);
    }

  private:
    String runningTime, capturedTime;
};
String measureLabel(MeasurePoint point) {
    return point.approximateNumber == INT64_MIN ? "Measure start"
                                                : "Measure ~" + String(point.approximateNumber);
}
struct MarkButton : TextButton {
    bool spaceHint = false;
    MarkButton() : TextButton("Mark") {
        setTitle("Mark passage");
        setTooltip("Mark the current playhead position");
    }
    void setSpaceHint(bool enabled) {
        if (spaceHint == enabled)
            return;
        spaceHint = enabled;
        setTooltip(enabled ? "Mark the current playhead position (Space)"
                           : "Mark the current playhead position");
        repaint();
    }
    void resized() override { repaint(); }
    void paintButton(Graphics &g, bool hover, bool pressed) override {
        auto bounds = getLocalBounds().toFloat();
        g.setColour((isEnabled() ? amber : amber.withAlpha(.6f))
                        .withMultipliedBrightness(pressed ? .86f
                                                  : hover ? 1.08f
                                                          : spaceHint ? 1.06f
                                                                      : 1.f));
        g.fillRoundedRectangle(bounds, bounds.getHeight() * 0.12f);
        if (spaceHint) {
            g.setColour(background.withAlpha(0.55f));
            g.drawRoundedRectangle(bounds.reduced(std::max(1.f, bounds.getHeight() * 0.06f)),
                                   bounds.getHeight() * 0.1f, std::max(1.5f, bounds.getHeight() * 0.045f));
        }
        g.setFont(FontOptions(bounds.getHeight() * 0.55f, Font::bold));
        const int textWidth = GlyphArrangement::getStringWidthInt(g.getCurrentFont(), "Mark");
        const float flagW = bounds.getHeight() * 0.5f;
        const float gap = bounds.getHeight() * 0.16f;
        const float pole = std::max(1.f, bounds.getHeight() * 0.045f);
        const float flagH = bounds.getHeight() * 0.52f;
        const float badgeW = spaceHint ? std::min(bounds.getWidth() * 0.38f, bounds.getHeight() * 2.4f) : 0.f;
        int left = std::max(int(bounds.getHeight() * 0.16f),
                            int((getWidth() - badgeW - flagW - gap - float(textWidth)) / 2.f));
        int mid = getHeight() / 2;
        g.setColour(background);
        g.fillRect(float(left), float(mid) - flagH * 0.5f, pole, flagH);
        juce::Path flag;
        const float x0 = float(left) + pole;
        const float top = float(mid) - flagH * 0.5f;
        flag.startNewSubPath(x0, top);
        flag.lineTo(x0 + flagW * 0.85f, top);
        flag.lineTo(x0 + flagW * 0.58f, top + flagH * 0.42f);
        flag.lineTo(x0 + flagW * 0.85f, top + flagH * 0.72f);
        flag.lineTo(x0, top + flagH * 0.72f);
        flag.closeSubPath();
        g.fillPath(flag);
        g.drawText("Mark", left + int(flagW + gap), int(top), textWidth + int(gap), int(flagH),
                   Justification::centredLeft);
        if (spaceHint && badgeW > 8.f) {
            auto badge = bounds.reduced(bounds.getHeight() * 0.2f).removeFromRight(badgeW);
            badge.setX(std::min(badge.getX(), bounds.getRight() - badgeW - bounds.getHeight() * 0.12f));
            g.setColour(background.withAlpha(0.16f));
            g.fillRoundedRectangle(badge, badge.getHeight() * 0.22f);
            g.setColour(background);
            g.setFont(FontOptions(badge.getHeight() * 0.62f, Font::bold));
            g.drawFittedText("Space", badge.toNearestInt(), Justification::centred, 1);
        }
    }
};
class WaveDragSurface final : public Component, public SettableTooltipClient {
    bool sent = false;
    bool wanted = false;

  public:
    File ready;
    sketch::Range range;
    WaveDragSurface() {
        setTitle("Drag selected waveform into project");
    }
    void resized() override { repaint(); }
    void resetDrag() { sent = false; wanted = false; }
    void releasePending() { wanted = false; }
    bool pendingDrag() const { return wanted && !sent; }
    // The file is written after the gesture starts. A move before it exists is remembered
    // and performed as soon as the WAV is ready, while the mouse is still down.
    bool offer(bool moved) {
        if (!moved || sent)
            return false;
        if (!ready.existsAsFile()) {
            wanted = true;
            return false;
        }
        wanted = false;
        sent = true;
        const bool accepted = DragAndDropContainer::performExternalDragDropOfFiles(
            {ready.getFullPathName()}, false, this);
        if (!accepted)
            sent = false;
        return accepted;
    }
    void paint(Graphics &g) override {
        const bool available = ready != File{};
        Colour hue = available ? Colour(0xff69b9ff) : amber;
        g.setColour(hue.withAlpha(.26f));
        g.fillAll();
        g.setColour(hue);
        g.drawRect(getLocalBounds(), std::max(1, roundToInt(getHeight() * 0.01f)));
        if (getWidth() > getHeight() * 0.8f) {
            auto badge = getLocalBounds().withSizeKeepingCentre(roundToInt(std::min(getWidth() * 0.42f, getWidth() - getWidth() * 0.04f)),
                                                                roundToInt(getHeight() * 0.14f));
            g.setColour(background.withAlpha(.94f));
            g.fillRoundedRectangle(badge.toFloat(), badge.getHeight() * 0.18f);
            g.setColour(hue);
            g.setFont(FontOptions(badge.getHeight() * 0.5f, Font::bold));
            g.drawFittedText(available ? "Drag waveform into project" : "Preparing selection...", badge,
                             Justification::centred, 1);
        }
    }
    std::function<void()> pressed;
    void mouseDown(const MouseEvent &) override {
        sent = false;
        wanted = false;
        if (pressed)
            pressed();
    }
    void mouseDrag(const MouseEvent &e) override {
        offer(e.getDistanceFromDragStart() > 4.f);
    }
};
class Wave : public Component, public TooltipClient, private Timer {
    void timerCallback() override {
        std::lock_guard lock(tape.controls);
        if (!dragging && !surface.isVisible())
            centreOnPlayhead();
        repaint();
    }

  public:
    Tape &tape;
    explicit Wave(Tape &t) : tape(t) {
        setTitle("Waveform selection and overview");
        startTimerHz(30);
        addChildComponent(surface);
        // A click on the prepared region ends the gesture that revealed it, including
        // when the mouse-up landed on the overlay instead of this waveform.
        surface.pressed = [this] {
            ++holdSerial;
            dragging = false;
            exportArmed = false;
            gestureSettled = false;
            selectionGesture = WaveGesture::none;
            grabEditing = false;
        };
    }
    WaveDragSurface surface;
    Info info;
    sketch::Range view;
    std::vector<Peak> wave, overview;
    std::vector<Marker> visibleMarks;
    std::vector<Marker> overviewMarks;
    std::vector<std::pair<Frame, String>> snapshots;
    std::function<void(const String &)> showSnapshot;
    sketch::Range waveformRange;
    bool dragging = false;
    sketch::Path cachedPath;
    Frame cachedFrames = -1;
    sketch::Range cachedView;
    int cachedWidth = -1;
    std::function<void()> changed;
    std::function<void()> armExport;
    std::function<void(Frame)> seek;
    std::function<void(Frame)> jump;
    std::function<void(const Marker &, Point<int>)> markerMenu;
    bool markerGesture = false;
    std::optional<Frame> overviewMarkerClick;
    int rulerHeight() const { return sketch::ui::waveRuler(getHeight()); }
    int overviewWaveHeight() const { return sketch::ui::waveOverview(getHeight()); }
    int overviewRulerHeight() const { return sketch::ui::waveOverviewRuler(getHeight()); }
    int overviewTop() const { return getHeight() - overviewWaveHeight() - overviewRulerHeight(); }
    int panBandHeight() const {
        const int cap = std::max(1, roundToInt(getHeight() * 0.04f));
        return std::clamp((overviewTop() - rulerHeight()) / 4, 0, cap);
    }
    bool inPanBand(int y) const {
        const auto height = panBandHeight();
        return (y >= rulerHeight() && y < rulerHeight() + height) ||
               (y >= overviewTop() - height && y < overviewTop());
    }
    struct Tick {
        Frame frame;
        String title, time;
    };
    std::vector<Tick> ticks;
    Frame selectionFrame(Frame position) const {
        if (position == 0 || position == info.frames)
            return position;
        auto point = nearestMeasures(tape.selected, info.rate, info.frames, {position}).front();
        return point.frame >= 0 ? point.frame : position;
    }
    Rectangle<int> markerBounds(const Marker &marker) const {
        const int left = int(x(marker.frame));
        const auto font = Font(FontOptions(rulerHeight() * 0.42f, Font::bold));
        const int pad = std::max(2, roundToInt(rulerHeight() * 0.3f));
        int width = jlimit(pad * 2, roundToInt(rulerHeight() * 4.f),
                           GlyphArrangement::getStringWidthInt(font, String(marker.name)) + pad);
        for (const auto &next : visibleMarks) {
            int distance = int(x(next.frame)) - left;
            if (distance > 0)
                width = std::min(width, std::max(16, distance - 2));
        }
        return {left, rulerHeight(), width, std::max(1, roundToInt(rulerHeight() * 0.55f))};
    }
    int markerAt(Point<int> point) const {
        int result = -1, distance = INT_MAX;
        for (size_t i = 0; i < visibleMarks.size(); ++i) {
            auto bounds = markerBounds(visibleMarks[i]);
            const int gap = std::abs(point.x - bounds.getX());
            if (bounds.contains(point) && gap < distance) {
                result = int(i);
                distance = gap;
            }
        }
        return result;
    }
    int overviewMarkerX(Frame frame) const {
        return std::clamp(roundToInt(double(frame) * getWidth() / info.frames), 0, getWidth() - 1);
    }
    const Marker *overviewMarkerAt(Point<int> point) const {
        const Marker *result = nullptr;
        int nearest = 5;
        if (info.frames <= 0 || getWidth() <= 0 || point.y < overviewTop() ||
            point.y >= overviewTop() + overviewWaveHeight())
            return result;
        for (const auto &marker : overviewMarks) {
            if (marker.frame < 0 || marker.frame > info.frames)
                continue;
            const int distance = std::abs(point.x - overviewMarkerX(marker.frame));
            if (distance < nearest) {
                nearest = distance;
                result = &marker;
            }
        }
        return result;
    }
    const String *snapshotAt(Point<int> point) const {
        if (point.y < 5 || point.y > 18) return nullptr;
        for (const auto &[frame, id] : snapshots)
            if (frame >= view.first && frame <= view.end && std::abs(point.x - x(frame)) <= 7)
                return &id;
        return nullptr;
    }
    String capturedClock(Frame frame) const {
        if (tape.selected.empty() || !(info.rate > 0) || frame < 0)
            return {};
        if (const auto captured = wallTimeAt(tape.selected, frame, info.rate, info.createdUTC))
            return formatTimeOfDay(*captured);
        return {};
    }
    String markerTip(const Marker &marker) const {
        auto text = String(marker.name) + "\n" + timelineTime(marker.frame, info.rate);
        if (const auto captured = capturedClock(marker.frame); captured.isNotEmpty())
            text += "\n" + captured;
        return text + "\nClick to jump; right-click for options";
    }
    String getTooltip() override {
        auto mouse = getMouseXYRelative();
        if (snapshotAt(mouse)) return "View screenshot and capture context";
        if (const auto index = markerAt(mouse); index >= 0)
            return markerTip(visibleMarks[size_t(index)]);
        if (info.rate <= 0 || !getLocalBounds().contains(mouse))
            return {};
        if (const auto *overviewMarker = overviewMarkerAt(mouse))
            return markerTip(*overviewMarker);
        if (mouse.y >= overviewTop())
            return "Drag the middle to move the view. Drag either edge to resize it.";
        if (info.frames > 0 && inPanBand(mouse.y))
            return "Drag to move the zoomed waveform.";
        if (mouse.y >= rulerHeight() && mouse.y < overviewTop() && inLeader(float(mouse.x)) &&
            !hitSelection({float(mouse.x), float(mouse.y)}).edge)
            return "Blank leader. Drag to slide the recording under the playhead.";
        std::lock_guard lock(tape.controls);
        auto position = frame(mouse.x);
        if (mouse.y < rulerHeight())
            for (const auto &tick : ticks)
                if (mouse.x >= int(x(tick.frame)) && mouse.x < int(x(tick.frame)) + 112)
                    position = tick.frame;
        const bool dragHint = hitSelection({float(mouse.x), float(mouse.y)}).body;
        auto withHint = [&](const String &text) {
            return dragHint ? "Hold to drag into the project, or drag past the selection.\n" + text : text;
        };
        if (position == detailFrame && tape.selected == detailPath)
            return withHint(pointDetails);
        detailFrame = position;
        detailPath = tape.selected;
        auto host = projectFrames(tape.selected, info.rate, {position}).front();
        pointDetails = "Tape " + timelineTime(position, info.rate, 3) + "  |  sample " + String(position);
        if (const auto captured = capturedClock(position); captured.isNotEmpty())
            pointDetails += "\n" + captured;
        if (host != INT64_MIN)
            pointDetails += "\nLogic " + timelineTime(host, info.rate, 3) + "  |  sample " + String(host);
        return withHint(pointDetails);
    }
    void centreOnPlayhead() {
        const bool capturing = tape.recorder.busy() && tape.selected == tape.recorder.folder();
        const Frame span = view.end > view.first ? view.end - view.first
            : std::max<Frame>(256, capturing ? Frame(tape.settings.rate * 30) : info.frames);
        // Virtual leader before and after the recording keeps this head on the centre line.
        view.first = tape.playhead() - span / 2;
        view.end = view.first + span;
    }
    // Each leader is half the visible span: half the waveform width at the current zoom.
    // The centre of the view can therefore sit on sample 0 or on the end of the recording.
    Frame clampViewFirst(Frame first, Frame span, Frame tapeFrames) const {
        span = std::max<Frame>(1, span);
        tapeFrames = std::max<Frame>(0, tapeFrames);
        const Frame minFirst = -(span / 2);
        const Frame maxFirst = tapeFrames - span / 2;
        return std::clamp(first, std::min(minFirst, maxFirst), std::max(minFirst, maxFirst));
    }
    bool inLeader(float pixel) const {
        if (info.frames <= 0 || getWidth() <= 0)
            return false;
        return pixel < x(0) || pixel >= x(info.frames);
    }
    enum class OverviewDrag { pan, left, right };
    OverviewDrag overviewHit(float px) const {
        const float left = float(std::clamp<Frame>(view.first, 0, info.frames)) * getWidth() / info.frames;
        const float right = float(std::clamp<Frame>(view.end, 0, info.frames)) * getWidth() / info.frames;
        const float handle = std::min(8.f, (right - left) / 3.f);
        if (std::abs(px - left) <= handle) return OverviewDrag::left;
        if (std::abs(px - right) <= handle) return OverviewDrag::right;
        return OverviewDrag::pan;
    }
    enum class PanHover { none, top, bottom };
    PanHover panHover = PanHover::none;
    void updatePanHover(Point<int> position) {
        PanHover next = PanHover::none;
        if (info.frames > 0 && !dragging && !surface.isVisible() && markerAt(position) < 0 &&
            inPanBand(position.y))
            next = position.y < rulerHeight() + panBandHeight() ? PanHover::top : PanHover::bottom;
        if (next == panHover)
            return;
        panHover = next;
        repaint();
    }
    void mouseExit(const MouseEvent &) override {
        if (panHover != PanHover::none) {
            panHover = PanHover::none;
            repaint();
        }
        setMouseCursor(MouseCursor::NormalCursor);
    }
    void mouseMove(const MouseEvent &e) override {
        updatePanHover(e.getPosition());
        if (exportArmed) {
            setMouseCursor(surface.ready.existsAsFile() ? MouseCursor::DraggingHandCursor
                                                         : MouseCursor::WaitCursor);
            return;
        }
        const auto hit = hitSelection(e.position);
        if (overviewMarkerAt(e.getPosition()))
            setMouseCursor(MouseCursor::PointingHandCursor);
        else if (info.frames > 0 && e.y >= overviewTop())
            setMouseCursor(overviewHit(e.position.x) == OverviewDrag::pan
                               ? MouseCursor::DraggingHandCursor : MouseCursor::LeftRightResizeCursor);
        else if (info.frames > 0 && markerAt(e.getPosition()) < 0 && inPanBand(e.y))
            setMouseCursor(MouseCursor::DraggingHandCursor);
        else if (info.frames > 0 && e.y >= rulerHeight() && e.y < overviewTop() && inLeader(e.position.x) &&
                 !hit.edge)
            setMouseCursor(MouseCursor::DraggingHandCursor);
        else if (!surface.isVisible() && hit.edge)
            setMouseCursor(MouseCursor::LeftRightResizeCursor);
        else if (!surface.isVisible() && hit.body)
            setMouseCursor(MouseCursor::DraggingHandCursor);
        else
            setMouseCursor(markerAt(e.getPosition()) >= 0 ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
    }
    void mouseEnter(const MouseEvent &e) override { mouseMove(e); }
    void refresh() {
        if (!dragging && !surface.isVisible())
            centreOnPlayhead();
        bool newOverview =
            cachedPath != tape.selected || cachedFrames != info.frames || cachedWidth != getWidth();
        if (newOverview || cachedView.first != view.first || cachedView.end != view.end) {
            // Cache a padded viewport at the editor's refresh rate. The 30 Hz drawing
            // timer moves this cached audio under the head without disk I/O.
            const auto padding = (view.end - view.first) / 4;
            waveformRange = {std::max<Frame>(0, view.first - padding),
                             std::min(info.frames, view.end + padding)};
            int pixels = int(std::ceil(double(waveformRange.end - waveformRange.first) * getWidth() /
                                       std::max<Frame>(1, view.end - view.first)));
            wave = peaks(tape.selected, waveformRange, std::max(0, pixels));
            ticks.clear();
            detailFrame = -1;
            std::vector<Frame> positions;
            if (view.end > view.first && info.rate > 0) {
                double ideal = double(view.end - view.first) / std::max(1, getWidth() / 145);
                double base = std::pow(10., std::floor(std::log10(std::max(ideal / info.rate, .1))));
                double normalized = ideal / info.rate / base;
                Frame spacing = std::max<Frame>(1, std::llround(info.rate * base *
                                                                (normalized <= 1   ? 1
                                                                 : normalized <= 2 ? 2
                                                                 : normalized <= 5 ? 5
                                                                                   : 10)));
                for (Frame tick = ((std::max<Frame>(0, view.first) + spacing - 1) / spacing) * spacing;
                     tick < std::min(view.end, info.frames);
                     tick += spacing)
                    positions.push_back(tick);
            }
            if (positions.empty() && info.frames > 0)
                positions.push_back(std::clamp<Frame>(view.first, 0, info.frames));
            auto measures = nearestMeasures(tape.selected, info.rate, info.frames, positions);
            for (size_t i = 0; i < positions.size(); ++i) {
                auto f = measures[i].frame;
                if (f < view.first || f >= view.end)
                    measures[i] = {};
                else
                    positions[i] = f;
            }
            for (size_t i = 0; i < positions.size(); ++i) {
                auto f = positions[i];
                if (!ticks.empty() && x(f) < x(ticks.back().frame) + getWidth() * 0.17f)
                    continue;
                auto time = timelineTime(f, info.rate);
                auto captured = capturedClock(f);
                bool measure = measures[i].frame >= 0;
                if (measure)
                    ticks.push_back({f, measureLabel(measures[i]),
                                     captured.isNotEmpty() ? time + "  " + captured : time});
                else
                    ticks.push_back({f, time, captured});
            }
        }
        if (newOverview)
            overview = peaks(tape.selected, {0, info.frames}, getWidth());
        cachedPath = tape.selected;
        cachedFrames = info.frames;
        cachedWidth = getWidth();
        if (surface.isVisible())
            positionSurface();
        cachedView = view;
        repaint();
    }
    void resized() override { refresh(); }
    void positionSurface() {
        int left = jlimit(0, getWidth(), int(std::floor(x(surface.range.first))));
        int right = jlimit(0, getWidth(), int(std::ceil(x(surface.range.end))));
        surface.setBounds(left, rulerHeight(),
                          std::min(getWidth() - left, std::max(roundToInt(getWidth() * 0.01f), right - left)),
                          std::max(0, overviewTop() - rulerHeight()));
    }
    void beginDragMode(sketch::Range r) {
        if (r.first >= view.end || r.end <= view.first) {
            const auto span = std::max<Frame>(256, view.end - view.first);
            view = {r.first, r.first + span};
        }
        surface.range = r;
        surface.ready = File{};
        surface.resetDrag();
        surface.setMouseCursor(MouseCursor::WaitCursor);
        setMouseCursor(MouseCursor::WaitCursor);
        surface.setVisible(true);
        refresh();
        surface.repaint();
    }
    void finishPreparation(const File &file, Frame timestamp) {
        surface.ready = file;
        surface.setTooltip(
            timestamp == INT64_MIN
                ? "Original Logic position unavailable. Place this audio using Logic's snap grid."
                : "After dropping in Logic, choose Edit > Move > To Recorded Position.\n"
                  "For later movement, choose Bar or Beat in Logic's Snap menu.");
        surface.setMouseCursor(MouseCursor::DraggingHandCursor);
        if (exportArmed)
            setMouseCursor(MouseCursor::DraggingHandCursor);
        surface.repaint();
        if (exportArmed && dragging && surface.pendingDrag()) {
            Component::SafePointer<Wave> self(this);
            MessageManager::callAsync([self] {
                if (self != nullptr && self->dragging && self->exportArmed)
                    self->surface.offer(true);
            });
        }
    }
    void editMode() {
        surface.ready = File{};
        surface.resetDrag();
        surface.setVisible(false);
        // prepare() leaves drag mode and immediately re-enters it. Keep the gesture
        // across that handoff, and clear it for a real return to selection editing.
        if (!armingExport) {
            exportArmed = false;
            gestureSettled = false;
        }
    }
    Frame viewCentre() const { return view.first + (view.end - view.first) / 2; }
    float x(Frame frame) const {
        return getWidth() / 2.f +
               float(double(frame - viewCentre()) * getWidth() / std::max<Frame>(1, view.end - view.first));
    }
    Frame frameAt(int pixel, sketch::Range viewport) const {
        const auto span = viewport.end - viewport.first;
        const auto centre = viewport.first + span / 2;
        return std::clamp<Frame>(centre + std::llround((pixel - getWidth() / 2.0) * span /
                                                     std::max(1, getWidth())), 0, info.frames);
    }
    Frame frame(int pixel) const { return frameAt(pixel, view); }
    void drawWave(Graphics &g, const std::vector<Peak> &data, int mid, int amp, Colour colour) {
        g.setColour(colour);
        for (int i = 0; i < (int)data.size(); ++i)
            g.drawVerticalLine(i, mid - amp * std::clamp(data[i].high, 0.f, 1.f),
                               mid - amp * std::clamp(data[i].low, -1.f, 0.f) + 1);
    }
    // Empty tape before the first sample and after the last. No peaks are drawn here.
    void paintLeader(Graphics &g, int bottom) const {
        if (info.frames <= 0 || getWidth() <= 0 || bottom <= 0)
            return;
        const float left = x(0);
        const float right = x(info.frames);
        const int width = getWidth();
        g.setColour(leader);
        if (left > 0.f)
            g.fillRect(0.f, 0.f, std::min(left, float(width)), float(bottom));
        if (right < float(width)) {
            const float start = std::max(0.f, right);
            g.fillRect(start, 0.f, float(width) - start, float(bottom));
        }
        g.setColour(Colour(0xffe4d2b0));
        if (left > 0.5f && left < float(width) - 0.5f)
            g.fillRect(left - 1.f, 0.f, 2.f, float(bottom));
        if (right > 0.5f && right < float(width) - 0.5f && std::abs(right - left) > 2.f)
            g.fillRect(right - 1.f, 0.f, 2.f, float(bottom));
    }
    void drawOverviewRuler(Graphics &g, int top) {
        if (info.frames <= 0 || !std::isfinite(info.rate) || info.rate <= 0 || getWidth() <= 0)
            return;
        const double duration = info.frames / info.rate;
        const double spacing = overviewTickSpacing(duration);
        const int count = std::min(10, int(std::floor(duration / spacing + 1e-9)));
        const Font font{FontOptions(overviewRulerHeight() * 0.62f)};
        g.setFont(font);
        for (int tick = 1; tick <= count; ++tick) {
            const double seconds = spacing * tick;
            const int x = std::min(getWidth() - 1, roundToInt(seconds * getWidth() / duration));
            const auto label = overviewTime(seconds);
            const auto captured = capturedClock(Frame(std::llround(seconds * info.rate)));
            const int stem = std::max(2, overviewRulerHeight() / 3);
            const int textTop = top + stem;
            const int textHeight = std::max(1, overviewRulerHeight() - stem);
            g.setColour(muted.withAlpha(.65f));
            g.drawVerticalLine(x, float(top), float(top + stem));
            g.setColour(muted);
            if (captured.isNotEmpty() && textHeight >= 16) {
                const Font clockFont{FontOptions(Font::getDefaultMonospacedFontName(), textHeight * 0.38f, Font::plain)};
                const int runningWidth = std::min(getWidth(), GlyphArrangement::getStringWidthInt(font, label) + 4);
                const int clockWidth = std::min(getWidth(), GlyphArrangement::getStringWidthInt(clockFont, captured) + 4);
                const int width = std::max(runningWidth, clockWidth);
                const int left = jlimit(0, std::max(0, getWidth() - width), x - width / 2);
                const int half = std::max(1, textHeight / 2);
                g.setFont(font);
                g.drawText(label, left, textTop, width, half, Justification::centred);
                g.setFont(clockFont);
                g.drawText(captured, left, textTop + half, width, std::max(1, textHeight - half), Justification::centred);
            } else {
                g.setFont(font);
                const int width = std::min(getWidth(), GlyphArrangement::getStringWidthInt(font, label) + 4);
                g.drawText(label, jlimit(0, getWidth() - width, x - width / 2), textTop, width, textHeight,
                           Justification::centred);
            }
        }
    }
    void paint(Graphics &g) override {
        std::lock_guard lock(tape.controls);
        g.fillAll(panel);
        const int h = overviewTop();
        if (info.frames > 0) {
            const auto height = panBandHeight();
            g.setColour(mint.withAlpha(.06f));
            g.fillRect(0, rulerHeight(), getWidth(), height);
            g.fillRect(0, h - height, getWidth(), height);
        }
        auto r = tape.range;
        g.setColour(mint.withAlpha(.13f));
        g.fillRect(Rectangle<float>(x(r.first), 0.f, x(r.end) - x(r.first), float(h)));
        if (!wave.empty()) {
            Graphics::ScopedSaveState saved(g);
            const float left = x(waveformRange.first);
            const float width = x(waveformRange.end) - left;
            g.addTransform(AffineTransform::scale(width / float(wave.size()), 1.f).translated(left, 0));
            const int amp = std::max(1, (h - rulerHeight()) / 2);
            drawWave(g, wave, (h + rulerHeight()) / 2, std::max(1, amp - amp / 8), mint);
        }
        g.setColour(Colour(0xff1b2529));
        g.fillRect(0, 0, getWidth(), rulerHeight());
        paintLeader(g, h);
        for (const auto &tick : ticks) {
            int left = int(x(tick.frame));
            if (left + getWidth() * 0.08f > getWidth())
                continue;
            g.setColour(ink);
            const int labelW = std::max(1, roundToInt(getWidth() * 0.17f));
            const int labelX = left + std::max(1, rulerHeight() / 8);
            g.setFont(FontOptions(rulerHeight() * 0.32f, Font::bold));
            g.drawText(tick.title, labelX, tick.time.isEmpty() ? rulerHeight() / 4 : 1, labelW, rulerHeight() / 2,
                       Justification::left);
            g.setColour(mint);
            g.setFont(FontOptions(rulerHeight() * 0.32f, Font::bold));
            g.drawText(tick.time, labelX, rulerHeight() / 2, labelW, rulerHeight() / 2, Justification::left);
            g.setColour(ink.withAlpha(.12f));
            g.drawVerticalLine(left, 2, h);
        }
        g.setColour(mint);
        for (const auto &[frame, id] : snapshots)
            if (frame >= view.first && frame <= view.end) {
                const auto sx = x(frame);
                juce::Path diamond;
                const float d = rulerHeight() * 0.16f;
                diamond.startNewSubPath(sx, d);
                diamond.lineTo(sx + d, d * 2.f);
                diamond.lineTo(sx, d * 3.f);
                diamond.lineTo(sx - d, d * 2.f);
                diamond.closeSubPath();
                g.fillPath(diamond);
            }
        g.setColour(amber);
        if (r.end > r.first) {
            g.drawVerticalLine(int(x(r.first)), rulerHeight(), h);
            g.drawVerticalLine(int(x(r.end)), rulerHeight(), h);
        }
        for (auto it = visibleMarks.rbegin(); it != visibleMarks.rend(); ++it) {
            const auto bounds = markerBounds(*it);
            g.setColour(it->colour == "Mint" ? mint : it->colour == "Blue" ? blue :
                        it->colour == "Red" ? red : amber);
            g.fillRect(bounds.getX(), rulerHeight(), std::max(1, rulerHeight() / 16), bounds.getHeight());
            g.fillRoundedRectangle(bounds.toFloat(), bounds.getHeight() * 0.15f);
            g.setColour(background);
            g.setFont(FontOptions(bounds.getHeight() * 0.62f, Font::bold));
            g.drawText(String(it->name), bounds.reduced(std::max(1, bounds.getHeight() / 6), 0),
                       Justification::centredLeft, true);
        }
        g.setColour(background);
        g.fillRect(0, h, getWidth(), overviewWaveHeight() + overviewRulerHeight());
        const int overviewMid = h + overviewWaveHeight() / 2;
        drawWave(g, overview, overviewMid, std::max(1, overviewWaveHeight() / 2 - std::max(1, overviewWaveHeight() / 8)),
                 mint.withAlpha(.55f));
        if (info.frames) {
            const auto first = std::clamp<Frame>(view.first, 0, info.frames);
            const auto last = std::clamp<Frame>(view.end, first, info.frames);
            auto viewport = Rectangle<float>(float(first) * getWidth() / info.frames, float(h + 1),
                                               float(last - first) * getWidth() / info.frames,
                                               float(std::max(2, overviewWaveHeight() - 2)));
            g.setColour(blue.withAlpha(.24f));
            g.fillRect(viewport);
            g.setColour(blue);
            g.drawRect(viewport, 2.f);
            if (viewport.getWidth() > viewport.getHeight()) {
                const float grip = std::max(1.f, viewport.getHeight() * 0.12f);
                g.fillRect(viewport.getX() + grip * 2.f, viewport.getY() + grip * 2.f, grip, viewport.getHeight() - grip * 4.f);
                g.fillRect(viewport.getRight() - grip * 3.f, viewport.getY() + grip * 2.f, grip,
                           viewport.getHeight() - grip * 4.f);
            }
        }
        drawOverviewRuler(g, h + overviewWaveHeight());
        if (!info.frames) {
            g.setColour(ink);
            g.setFont(FontOptions(getHeight() * 0.06f, Font::bold));
            g.drawText("Waiting for audio", getLocalBounds(), Justification::centred);
        }
        if (panHover != PanHover::none && info.frames > 0) {
            const int height = std::max(1, panBandHeight());
            const int y = panHover == PanHover::top ? rulerHeight() : h - height;
            g.setColour(mint.withAlpha(0.22f));
            g.fillRect(0, y, getWidth(), height);
            g.setColour(mint);
            const int thickness = std::max(2, height / 5);
            g.fillRect(0, y + (height - thickness) / 2, getWidth(), thickness);
        }
    }
    void paintOverChildren(Graphics &g) override {
        std::lock_guard lock(tape.controls);
        const bool movingView = dragging && navigating;
        const auto head = movingView ? viewCentre() : tape.playhead();
        const float left = surface.isVisible() && !movingView ? x(head) : getWidth() / 2.f;
        g.setColour(blue);
        g.fillRect(left - 1.f, 0.f, 2.f, float(overviewTop()));
        juce::Path pointer;
        const float tip = std::max(3.f, getHeight() * 0.018f);
        pointer.addTriangle(left - tip, 0, left + tip, 0, left, tip * 1.3f);
        g.fillPath(pointer);
        if (info.frames > 0) {
            const float overviewX = float(head) * getWidth() / info.frames;
            g.fillRect(overviewX - 1.f, float(overviewTop()), 2.f, float(overviewWaveHeight()));
            if (getWidth() > 0) {
                for (const auto &marker : overviewMarks)
                    if (marker.frame >= 0 && marker.frame <= info.frames) {
                        g.setColour(marker.colour == "Mint" ? mint : marker.colour == "Blue" ? blue :
                                    marker.colour == "Red" ? red : amber);
                        const int markH = std::max(2, overviewWaveHeight() / 2);
                        const int markW = std::max(2, overviewWaveHeight() / 8);
                        const int markY = overviewTop() + (overviewWaveHeight() - markH) / 2;
                        g.fillRect(std::max(0, overviewMarkerX(marker.frame) - markW / 2), markY, markW, markH);
                    }
            }
        }
    }
    // The highlighted selection is the drag source. Its edges still resize, and a quick
    // drag still redraws the range. Holding the interior, or pulling past it, prepares
    // a WAV that can be dropped into the project.
    struct SelectionHit {
        bool body = false, edge = false, outside = false;
    };
    SelectionHit hitSelection(Point<float> position) const {
        SelectionHit hit;
        if (info.frames <= 0 || tape.range.end <= tape.range.first || position.y < rulerHeight() ||
            position.y >= overviewTop() || inPanBand(int(position.y)))
            return hit;
        const float left = x(tape.range.first), right = x(tape.range.end);
        const float lo = std::min(left, right), hi = std::max(left, right);
        hit.edge = std::abs(position.x - left) < 10.f || std::abs(position.x - right) < 10.f;
        hit.body = !hit.edge && position.x > lo && position.x < hi;
        hit.outside = !hit.edge && !hit.body;
        return hit;
    }
    bool pointerLeftOriginal(Point<float> position) const {
        if (position.x < 0.f || position.y < 0.f || position.x >= float(getWidth()) ||
            position.y >= float(getHeight()))
            return true;
        if (gestureRange.end <= gestureRange.first)
            return false;
        if (position.y < float(rulerHeight()) || position.y >= float(overviewTop()))
            return true;
        const float lo = std::min(x(gestureRange.first), x(gestureRange.end));
        const float hi = std::max(x(gestureRange.first), x(gestureRange.end));
        return position.x < lo - exitPad || position.x > hi + exitPad;
    }
    // Drawing a range stays horizontal. Leaving the waveform on a vertical drag picks up
    // the selection that was already playing and drops it on Logic.
    bool pullingSelectionOff(Point<float> position) const {
        const float dx = std::abs(position.x - gestureDown.x);
        const float dy = std::abs(position.y - gestureDown.y);
        const bool outsideWave = position.y < float(rulerHeight()) || position.y >= float(overviewTop()) ||
                                 position.x < 0.f || position.y < 0.f || position.x >= float(getWidth()) ||
                                 position.y >= float(getHeight());
        return outsideWave && dy >= 18.f && dy > dx * 1.25f;
    }
    void scheduleHold() {
        const auto serial = holdSerial;
        Component::SafePointer<Wave> self(this);
        Timer::callAfterDelay(int(holdToDragMs), [self, serial] {
            if (self == nullptr || self->holdSerial != serial)
                return;
            bool arm = false;
            {
                std::lock_guard lock(self->tape.controls);
                arm = self->selectionGesture == WaveGesture::grab && !self->grabEditing && self->dragging;
            }
            if (arm)
                self->beginExportGesture();
        });
    }
    void beginExportGesture() {
        if (gestureSettled || armingExport)
            return;
        gestureSettled = true;
        selectionGesture = WaveGesture::none;
        grabEditing = false;
        canPickUpOutside = false;
        armedDistance = gestureDistance;
        if (surface.isVisible()) {
            exportArmed = true;
            return;
        }
        armingExport = true;
        if (armExport)
            armExport();
        armingExport = false;
        exportArmed = surface.isVisible();
    }
    void placeSelectionAnchor(float pixel) {
        if (tape.range.end > tape.range.first && std::abs(x(tape.range.first) - pixel) < 10)
            anchor = tape.range.end;
        else if (tape.range.end > tape.range.first && std::abs(x(tape.range.end) - pixel) < 10)
            anchor = tape.range.first;
        else
            anchor = selectionFrame(frame(int(pixel)));
        tape.pin = -1;
        const auto head = tape.playhead();
        tape.preview.stop();
        tape.preview.position = tape.recordingEngaged() ? -1 : head;
    }
    void mouseDown(const MouseEvent &e) override {
        if (!info.frames)
            return;
        ++holdSerial;
        bool follow = false;
        bool hold = false;
        {
            std::lock_guard lock(tape.controls);
            markerGesture = false;
            overviewMarkerClick.reset();
            selectionGesture = WaveGesture::none;
            grabEditing = false;
            canPickUpOutside = false;
            gestureSettled = false;
            exportArmed = false;
            gestureDistance = 0;
            if (!e.mods.isPopupMenu())
                if (const auto *id = snapshotAt(e.getPosition())) {
                    markerGesture = true;
                    showSnapshot(*id);
                    return;
                }
            if (const auto index = markerAt(e.getPosition()); index >= 0) {
                markerGesture = true;
                const auto &marker = visibleMarks[size_t(index)];
                if (e.mods.isPopupMenu())
                    markerMenu(marker, e.getScreenPosition());
                else
                    jump(marker.frame);
                return;
            }
            const auto *overviewMarker = overviewMarkerAt(e.getPosition());
            if (overviewMarker && e.mods.isPopupMenu()) {
                markerGesture = true;
                markerMenu(*overviewMarker, e.getScreenPosition());
                return;
            }
            dragging = true;
            panningWave = e.mods.isLeftButtonDown() && !e.mods.isPopupMenu() && inPanBand(e.y);
            navigating = e.y >= overviewTop() || panningWave;
            scrubbing = e.y < rulerHeight();
            gestureView = view;
            gestureDown = e.position;
            gestureDownMs = Time::getMillisecondCounter();
            if (panningWave) {
                overviewDrag = OverviewDrag::pan;
                overviewStartX = e.position.x;
                overviewFrames = info.frames;
                setMouseCursor(MouseCursor::DraggingHandCursor);
            } else if (navigating) {
                if (overviewMarker && e.mods.isLeftButtonDown())
                    overviewMarkerClick = overviewMarker->frame;
                overviewDrag = overviewHit(e.position.x);
                overviewStartX = e.position.x;
                overviewFrames = info.frames;
                // Clicking the body retains the grab offset; clicking outside pages to that position.
                const auto clicked = Frame(e.position.x * overviewFrames / std::max(1, getWidth()));
                if (!overviewMarkerClick && overviewDrag == OverviewDrag::pan &&
                    (clicked < view.first || clicked > view.end)) {
                    const auto span = std::max<Frame>(1, view.end - view.first);
                    const auto first = clampViewFirst(clicked - span / 2, span, overviewFrames);
                    gestureView = view = {first, first + span};
                }
                mouseMove(e);
            }
            if (!surface.isVisible() && !navigating && !scrubbing && e.mods.isLeftButtonDown() &&
                !e.mods.isPopupMenu() && e.y >= rulerHeight() && e.y < overviewTop() &&
                inLeader(e.position.x) && !hitSelection(e.position).edge) {
                panningWave = true;
                navigating = true;
                overviewDrag = OverviewDrag::pan;
                overviewStartX = e.position.x;
                overviewFrames = info.frames;
                setMouseCursor(MouseCursor::DraggingHandCursor);
            }
            if (scrubbing) {
                follow = true;
            } else if (!navigating && e.mods.isLeftButtonDown() && !e.mods.isPopupMenu() &&
                       hitSelection(e.position).body) {
                selectionGesture = WaveGesture::grab;
                gestureRange = tape.range;
                hold = true;
            } else {
                if (!navigating) {
                    const auto hit = hitSelection(e.position);
                    canPickUpOutside = hit.outside;
                    gestureRange = tape.range;
                    placeSelectionAnchor(e.x);
                }
                follow = true;
            }
        }
        if (hold)
            scheduleHold();
        if (follow)
            mouseDrag(e);
    }
    void mouseDrag(const MouseEvent &e) override {
        if (markerGesture || !dragging)
            return;
        gestureDistance = e.getDistanceFromDragStart();
        bool arm = false;
        bool offer = false;
        {
            std::lock_guard lock(tape.controls);
            if (gestureSettled) {
                offer = exportArmed && gestureDistance > armedDistance + dragSlop;
            } else if (selectionGesture == WaveGesture::grab) {
                const bool held = Time::getMillisecondCounter() - gestureDownMs >= holdToDragMs;
                const bool moved = gestureDistance > editSlop;
                const bool left = pointerLeftOriginal(e.position);
                if (!moved && !held && !left)
                    return;
                if (left || (held && !grabEditing)) {
                    if (grabEditing) {
                        tape.range = gestureRange;
                        changed();
                    }
                    arm = true;
                    offer = left;
                } else {
                    if (!grabEditing) {
                        grabEditing = true;
                        placeSelectionAnchor(gestureDown.x);
                    }
                    const Frame f = selectionFrame(frame(e.x));
                    tape.range = {std::min(f, anchor), std::max(f, anchor)};
                    changed();
                    repaint();
                }
            } else if (scrubbing) {
                seek(frameAt(e.x, gestureView));
            } else if (navigating) {
                // The overview moves its viewport box. The zoomed waveform moves the audio under the grab point.
                // Leader on either side lets the centre line reach the first and last recorded samples.
                const auto framesPerWidth = panningWave ? -(gestureView.end - gestureView.first) : overviewFrames;
                const auto delta = Frame(std::llround((e.position.x - overviewStartX) * framesPerWidth /
                                                      std::max(1, getWidth())));
                const auto tapeFrames = std::max<Frame>(0, overviewFrames);
                const auto minimum = std::min<Frame>(std::max<Frame>(tapeFrames, 1),
                                                    std::max<Frame>(256, (std::max<Frame>(tapeFrames, 1) + 127) / 128));
                if (overviewDrag == OverviewDrag::pan) {
                    const auto span = std::max<Frame>(1, gestureView.end - gestureView.first);
                    const auto first = clampViewFirst(gestureView.first + delta, span, tapeFrames);
                    view = {first, first + span};
                } else if (delta != 0) {
                    // Edges may travel past the recording. The empty leader grows until the
                    // centred playhead can sit on the first sample or the last one.
                    if (overviewDrag == OverviewDrag::left) {
                        const Frame end = gestureView.end;
                        Frame start = std::max<Frame>(gestureView.first, 0) + delta;
                        if (start > end - minimum)
                            start = end - minimum;
                        const Frame lowest = -end;
                        Frame highest = end - minimum;
                        const Frame lastSample = 2 * tapeFrames - end;
                        if (lastSample < highest)
                            highest = lastSample;
                        start = lowest > highest ? highest : std::clamp(start, lowest, highest);
                        view = {start, end};
                    } else {
                        const Frame start = gestureView.first;
                        Frame end = std::min(gestureView.end, tapeFrames) + delta;
                        if (end < start + minimum)
                            end = start + minimum;
                        Frame lowest = start + minimum;
                        const Frame firstSample = -start;
                        if (firstSample > lowest)
                            lowest = firstSample;
                        const Frame highest = 2 * tapeFrames - start;
                        end = lowest > highest ? highest : std::clamp(end, lowest, highest);
                        view = {start, end};
                    }
                } else {
                    view = gestureView;
                }
                refresh();
            } else if (canPickUpOutside && pullingSelectionOff(e.position)) {
                tape.range = gestureRange;
                changed();
                arm = true;
                offer = true;
            } else {
                const Frame f = selectionFrame(frame(e.x));
                tape.range = {std::min(f, anchor), std::max(f, anchor)};
                changed();
                repaint();
            }
        }
        if (arm)
            beginExportGesture();
        if (offer)
            surface.offer(true);
    }

    void mouseUp(const MouseEvent &e) override {
        ++holdSerial;
        if (markerGesture) {
            markerGesture = false;
            return;
        }
        if (!dragging)
            return;
        bool arm = false;
        {
            std::lock_guard lock(tape.controls);
            if (!gestureSettled && selectionGesture == WaveGesture::grab && !grabEditing &&
                Time::getMillisecondCounter() - gestureDownMs >= holdToDragMs)
                arm = true;
            else if (!gestureSettled && selectionGesture == WaveGesture::grab && !grabEditing)
                placeSelectionAnchor(gestureDown.x);
        }
        if (arm)
            beginExportGesture();
        else if (!gestureSettled && selectionGesture == WaveGesture::grab && !grabEditing) {
            std::lock_guard lock(tape.controls);
            const Frame f = selectionFrame(frame(e.x));
            tape.range = {std::min(f, anchor), std::max(f, anchor)};
            changed();
        }
        if (gestureSettled) {
            const bool keepSurface = surface.isVisible();
            dragging = false;
            exportArmed = false;
            gestureSettled = false;
            selectionGesture = WaveGesture::none;
            grabEditing = false;
            canPickUpOutside = false;
            if (keepSurface && !surface.ready.existsAsFile())
                surface.releasePending();
            if (keepSurface)
                mouseMove(e);
            else
                refresh();
            return;
        }
        dragging = false;
        selectionGesture = WaveGesture::none;
        grabEditing = false;
        canPickUpOutside = false;
        const auto clickedMarker = std::exchange(overviewMarkerClick, {});
        if (clickedMarker && !e.mouseWasDraggedSinceMouseDown()) {
            jump(*clickedMarker);
            return;
        }
        if (navigating && (!panningWave || view.first != gestureView.first))
            seek(viewCentre());
        else
            refresh();
        if (panningWave)
            mouseMove(e);
    }
    void mouseWheelMove(const MouseEvent &e, const MouseWheelDetails &wheel) override {
        if (info.frames <= 0 || surface.isVisible() || dragging)
            return;
        const float axis = std::abs(wheel.deltaX) >= std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
        if (axis == 0.f || e.y < 0 || e.y >= getHeight())
            return;
        const auto span = std::max<Frame>(1, view.end > view.first ? view.end - view.first : info.frames);
        // A wheel notch travels about a fifth of the visible timeline. The head stays put.
        wheelCarry += double(axis) * double(span) * 0.2;
        const auto shift = Frame(std::trunc(wheelCarry));
        if (shift == 0)
            return;
        wheelCarry -= double(shift);
        const auto first = clampViewFirst(view.first - shift, span, info.frames);
        if (first == view.first)
            return;
        view = {first, first + span};
        if (seek)
            seek(viewCentre());
    }

  private:
    enum class WaveGesture { none, grab };
    WaveGesture selectionGesture = WaveGesture::none;
    sketch::Range gestureView;
    sketch::Range gestureRange{};
    Point<float> gestureDown{};
    uint32 gestureDownMs = 0, holdSerial = 0;
    float gestureDistance = 0, armedDistance = 0;
    OverviewDrag overviewDrag = OverviewDrag::pan;
    float overviewStartX = 0;
    Frame overviewFrames = 0;
    bool navigating = false, panningWave = false, scrubbing = false;
    double wheelCarry = 0;
    bool grabEditing = false, canPickUpOutside = false;
    bool exportArmed = false, armingExport = false, gestureSettled = false;
    Frame anchor = 0, detailFrame = -1;
    sketch::Path detailPath;
    String pointDetails;
    static constexpr uint32 holdToDragMs = 100;
    static constexpr float dragSlop = 4.f, editSlop = 10.f, exitPad = 6.f;
};
class SettingsPage final : public Component {
  public:
    class Content : public Component {
      public:
        void paint(Graphics &g) override { g.fillAll(background); }
    };
    Content content;
    Viewport viewport;
    SettingsPage() {
        addAndMakeVisible(viewport);
        viewport.setViewedComponent(&content, false);
        viewport.setScrollBarsShown(true, false);
        content.setOpaque(true);
        viewport.getVerticalScrollBar().setColour(ScrollBar::thumbColourId, control);
        viewport.getVerticalScrollBar().setColour(ScrollBar::backgroundColourId, background);
    }
    void resized() override {
        viewport.setBounds(getLocalBounds());
        repaint();
    }
};
PropertiesFile::Options recordingPreferences() {
    PropertiesFile::Options options;
    options.applicationName = "Sketch Tape";
    options.filenameSuffix = "settings";
    options.osxLibrarySubFolder = "Application Support/Sketch Tape";
    options.millisecondsBeforeSaving = -1;
    return options;
}

class VideoIconButton final : public TextButton {
  public:
    VideoIconButton() : TextButton("Video") {
        setTitle("Start video capture");
        setTooltip("Start video capture");
    }
    void setCapturing(bool value) {
        if (capturing == value)
            return;
        capturing = value;
        repaint();
    }
    void paintButton(Graphics &g, bool over, bool down) override {
        getLookAndFeel().drawButtonBackground(g, *this, findColour(buttonColourId), over, down);
        auto area = getLocalBounds().toFloat().reduced(getWidth() * 0.22f, getHeight() * 0.28f);
        auto colour = capturing ? red : over || down ? mint : ink;
        if (!isEnabled())
            colour = muted.withAlpha(0.45f);
        g.setColour(colour);
        g.fillRoundedRectangle(area.removeFromLeft(area.getWidth() * 0.72f), 2.f);
        juce::Path lens;
        lens.addTriangle(area.getX(), area.getCentreY(), area.getRight(), area.getY(), area.getRight(), area.getBottom());
        g.fillPath(lens);
    }

  private:
    bool capturing = false;
};

class VideoPicture final : public Component {
  public:
    void setJpeg(const std::vector<uint8_t> &bytes) {
        if (bytes.empty()) {
            if (!image.isValid() && lastBytes.empty())
                return;
            lastBytes.clear();
            image = {};
            repaint();
            return;
        }
        if (bytes.size() == lastBytes.size() &&
            std::equal(bytes.begin(), bytes.end(), lastBytes.begin()))
            return;
        lastBytes = bytes;
        image = ImageFileFormat::loadFrom(bytes.data(), bytes.size());
        repaint();
    }
    void paint(Graphics &g) override {
        g.fillAll(Colour(0xff0b1014));
        g.setColour(border);
        g.drawRect(getLocalBounds(), 1);
        if (image.isValid())
            g.drawImageWithin(image, 0, 0, getWidth(), getHeight(), RectanglePlacement::centred);
        else {
            g.setColour(muted);
            g.setFont(FontOptions(scaledText(float(getHeight()), 0.08f)));
            g.drawFittedText("No video frame", getLocalBounds().reduced(8), Justification::centred, 2);
        }
    }

  private:
    Image image;
    std::vector<uint8_t> lastBytes;
};

constexpr auto skipDeleteConfirmation = "skipRecordingDeleteConfirmation";

class TrashButton final : public TextButton {
  public:
    TrashButton() : TextButton("Delete Recording") {
        setTitle("Delete recording");
        setTooltip("Move recording to Trash");
    }
    void resized() override { repaint(); }
    void paintButton(Graphics &g, bool over, bool down) override {
        getLookAndFeel().drawButtonBackground(g, *this, findColour(buttonColourId), over, down);
        const auto x = getWidth() / 2.f, y = getHeight() / 2.f;
        const float s = getHeight() / 32.f;
        g.setColour(!isEnabled() ? muted.withAlpha(.45f) : over || down ? red : ink);
        g.drawLine(x - 7.f * s, y - 5.f * s, x + 7.f * s, y - 5.f * s, std::max(1.f, s));
        g.drawLine(x - 3.f * s, y - 7.f * s, x + 3.f * s, y - 7.f * s, std::max(1.f, s));
        juce::Path bin;
        bin.startNewSubPath(x - 5.5f * s, y - 3.f * s);
        bin.lineTo(x - 4.5f * s, y + 7.f * s);
        bin.lineTo(x + 4.5f * s, y + 7.f * s);
        bin.lineTo(x + 5.5f * s, y - 3.f * s);
        g.strokePath(bin, PathStrokeType(std::max(1.f, 1.3f * s)));
        g.drawLine(x, y - 2.f * s, x, y + 4.f * s, std::max(1.f, s));
    }
};

struct HotkeyButton : TextButton {
    HotkeyButton() : TextButton(String::fromUTF8("Assign hotkey…")) {}
    bool learning = false;
    std::function<bool(const KeyPress &)> onKey;
    std::function<void()> onLearningFocusLost;
    bool keyPressed(const KeyPress &key) override {
        if (learning && onKey && onKey(key))
            return true;
        return TextButton::keyPressed(key);
    }
    void focusLost(FocusChangeType cause) override {
        TextButton::focusLost(cause);
        if (learning && onLearningFocusLost)
            onLearningFocusLost();
    }
};

class RecordingsTable final : public Component, private TableListBoxModel {
    static constexpr int deleteColumn = 5;
    struct Row {
        sketch::Path path;
        String id, project, projectId, track, date, duration, title, size, format, tags;
        uint64_t bytes=0;
        double seconds = 0;
        Time created;
    };
    std::vector<Row> rows, allRows;
    uint64_t scanGeneration = 0;
    std::unique_ptr<AlertWindow> associationDialog;
    String projectId;
    sketch::Path current;
    ToggleButton projectOnly{"Show only this project's files"};
    TextEditor search;
    TextButton chooseLibrary{"Choose library…"};
    TextButton projectButton{"Project..."}, libraryButton{"Open Library"}, imagesButton{"Images"};
    TableListBox table{"Stored Recordings", this};
    TextButton finder{"Open in Finder"}, preferences{"Settings"}, closeButton{"Back to Tape"};
    Label heading, empty, error;

    int getNumRows() override { return int(rows.size()); }
    void paintRowBackground(Graphics &g, int row, int, int, bool selected) override {
        g.fillAll(selected ? hover : row % 2 ? panel : background);
    }
    void paintCell(Graphics &g, int row, int column, int width, int height, bool) override {
        if (column == deleteColumn || !isPositiveAndBelow(row, getNumRows()))
            return;
        const auto &item = rows[size_t(row)];
        const auto &text = column == 1 ? item.project : column == 2 ? item.track : column == 3 ? item.date : column == 6 ? item.title : column == 7 ? item.size : column == 8 ? item.format : column == 9 ? item.tags : item.duration;
        g.setColour(item.path == current ? mint : ink);
        g.setFont(FontOptions(sketch::ui::scaledText(float(height), 0.55f)));
        const int inset = std::max(1, roundToInt(float(width) * 0.04f));
        g.drawFittedText(text, inset, 0, std::max(1, width - inset * 2), height, Justification::centredLeft, 1);
    }
    Component *refreshComponentForCell(int row, int column, bool, Component *existing) override {
        if (column != deleteColumn || !isPositiveAndBelow(row, getNumRows())) {
            delete existing;
            return nullptr;
        }
        auto *button = existing ? static_cast<TrashButton *>(existing) : new TrashButton;
        const auto &item = rows[size_t(row)];
        button->setTitle("Delete recording: " + item.project + " / " + item.track + " / " + item.date);
        button->onClick = [this, path = item.path, description = item.project + " / " + item.track + " / " + item.date] {
            MessageManager::callAsync([safe = SafePointer<RecordingsTable>(this), path, description] {
                if (safe && safe->isVisible())
                    safe->onDelete(path, description);
            });
        };
        return button;
    }
    void sortOrderChanged(int column, bool forwards) override {
        std::sort(rows.begin(), rows.end(), [=](const Row &a, const Row &b) {
            const int order = column == 6 ? a.title.compareNatural(b.title)
                              : column == 7 ? (a.bytes>b.bytes)-(a.bytes<b.bytes)
                              : column == 8 ? a.format.compareNatural(b.format)
                              : column == 9 ? a.tags.compareNatural(b.tags)
                              : column == 1 ? a.project.compareNatural(b.project)
                              : column == 2 ? a.track.compareNatural(b.track)
                                            : column == 3 ? (a.created > b.created) - (a.created < b.created)
                                                          : (a.seconds > b.seconds) - (a.seconds < b.seconds);
            return order == 0 ? a.path < b.path : (forwards ? order < 0 : order > 0);
        });
        table.updateContent();
        table.deselectAllRows();
        const auto selected = std::find_if(rows.begin(), rows.end(), [this](const Row &row) {
            return row.path == current;
        });
        if (selected != rows.end())
            table.selectRow(int(selected - rows.begin()));
        table.repaint();
    }
    void activateRow(int row) {
        if (!isPositiveAndBelow(row, getNumRows()))
            return;
        auto item = rows[size_t(row)];
        dismiss();
        onSelect(item.path);
    }
    void cellClicked(int row, int column, const MouseEvent &event) override {
        if (column != deleteColumn && !event.mods.isPopupMenu())
            activateRow(row);
    }
    void returnKeyPressed(int row) override { activateRow(row); }
    void inputAttemptWhenModal() override { dismiss(); }
    bool keyPressed(const KeyPress &key) override {
        if (!key.isKeyCode(KeyPress::escapeKey))
            return false;
        dismiss();
        return true;
    }

  public:
    std::function<void(const sketch::Path &)> onSelect;
    std::function<void(const sketch::Path &, const String &)> onDelete;
    std::function<void()> onFinder, onSettings, onLibrary, onImages;
    std::function<void(const String &, const String &)> onProject;
    RecordingsTable() {
        addAndMakeVisible(heading);
        addAndMakeVisible(projectOnly);
        addAndMakeVisible(search);
        addChildComponent(chooseLibrary);
        search.setTextToShowWhenEmpty("Search recordings or paste an ID", muted);
        search.setTitle("Search recordings");
        search.onTextChange = [this] { filterRows(); };
        chooseLibrary.onClick = [this] {
            dismiss();
            onSettings();
        };
        addAndMakeVisible(projectButton);
        addAndMakeVisible(libraryButton);
        addAndMakeVisible(imagesButton);
        imagesButton.onClick = [this] { dismiss(); onImages(); };
        projectOnly.setToggleState(true, dontSendNotification);
        projectOnly.onClick = [this] { filterRows(); };
        libraryButton.onClick = [this] { dismiss(); onLibrary(); };
        projectButton.onClick = [this] {
            PopupMenu menu;
            menu.addItem(1, "New logical project / Fork this project");
            menu.addItem(2, "Copy current project ID");
            menu.addItem(3, "Join using project ID...");
            menu.addSeparator();
            std::vector<std::pair<String, String>> choices;
            for (const auto &row : allRows) {
                if (row.projectId.isEmpty()) continue;
                if (std::none_of(choices.begin(), choices.end(), [&](const auto &p) { return p.first == row.projectId; }))
                    choices.emplace_back(row.projectId, row.project);
            }
            for (size_t i=0; i<choices.size(); ++i)
                menu.addItem(int(i)+4, choices[i].second + " [" + choices[i].first.substring(0,8) + "]", true, choices[i].first == projectId);
            menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&projectButton),
                [safe=SafePointer<RecordingsTable>(this),choices](int result) {
                    if (!safe) return;
                    if (result == 2) { SystemClipboard::copyTextToClipboard(safe->projectId); return; }
                    if (result == 3) {
                        safe->associationDialog=std::make_unique<AlertWindow>("Join logical project", "Paste the project ID copied from another Sketch Tape instance. This affects new recordings.", AlertWindow::NoIcon);
                        safe->associationDialog->addTextEditor("id", {}, "Project UUID");
                        safe->associationDialog->addTextEditor("name", {}, "Display name");
                        safe->associationDialog->addButton("Join",1);safe->associationDialog->addButton("Cancel",0);
                        safe->associationDialog->enterModalState(true,ModalCallbackFunction::create([safe](int choice){
                            if(!safe||choice!=1)return;
                            const auto id=safe->associationDialog->getTextEditorContents("id").trim().toUpperCase();
                            const auto compact=id.removeCharacters("-");
                            if(id.length()!=36||compact.length()!=32||!compact.containsOnly("0123456789ABCDEF")||Uuid(id).isNull()){safe->showError("Enter a valid project UUID.");return;}
                            safe->projectId=id;safe->onProject(id,safe->associationDialog->getTextEditorContents("name").trim());safe->filterRows();
                        }),false);
                        return;
                    }
                    if (result == 1) {
                        safe->projectId = String(sketch::uuid());
                        safe->onProject(safe->projectId, {});
                    } else if (result >= 4 && size_t(result-4)<choices.size()) {
                        safe->projectId = choices[size_t(result-4)].first;
                        safe->onProject(safe->projectId, choices[size_t(result-4)].second);
                    }
                    safe->filterRows();
                });
        };
        addAndMakeVisible(table);
        addAndMakeVisible(finder);
        addAndMakeVisible(preferences);
        addAndMakeVisible(closeButton);
        addChildComponent(empty);
        addChildComponent(error);
        error.setColour(Label::textColourId, red);
        heading.setText("Stored Recordings", dontSendNotification);
        empty.setText("No stored recordings", dontSendNotification);
        empty.setJustificationType(Justification::centred);
        empty.setColour(Label::textColourId, muted);
        empty.setInterceptsMouseClicks(false, false);
        table.setRowHeight(1);
        auto &header = table.getHeader();
        header.addColumn("Project", 1, 165);
        header.addColumn("Track", 2, 135);
        header.addColumn("Date", 3, 185);
        header.addColumn("Duration", 4, 90);
        header.addColumn("Delete", deleteColumn, 1, 1, -1, TableHeaderComponent::notResizableOrSortable);
        header.addColumn("Title", 6, 150);
        header.addColumn("Size", 7, 80);
        header.addColumn("Format / Archive", 8, 120);
        header.addColumn("Tags", 9, 140, 30, -1, TableHeaderComponent::defaultFlags & ~TableHeaderComponent::visible);
        header.moveColumn(6,0);
        header.setStretchToFitActive(true);
        header.setSortColumnId(3, false);
        finder.onClick = [this] { dismiss(); onFinder(); };
        preferences.onClick = [this] { dismiss(); onSettings(); };
        closeButton.onClick = [this] { dismiss(); };
        setAlwaysOnTop(true);
    }
    void open(const sketch::Path &root, const sketch::Path &selected, const String &project) {
        current = selected;
        projectId = project;
        projectOnly.setToggleState(true, dontSendNotification);
        showError({});
        allRows.clear();
        filterRows();
        empty.setText("Loading recordings…", dontSendNotification);
        resized();
        enterModalState(false);
        toFront(false);
        const auto generation = ++scanGeneration;
        auto safe = SafePointer<RecordingsTable>(this);
        std::thread([root, safe, generation] {
            std::vector<Row> result;
        std::error_code ec;
        for (auto it = std::filesystem::directory_iterator(root, ec);
             !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
            const auto path = it->path();
            const bool recording = std::filesystem::is_regular_file(path / "recording.json", ec);
            ec.clear();
            if (!recording)
                continue;
            Row row;
            row.path = path;
            row.project = "Untitled Project";
            row.track = "Track";
            row.date = "Unknown";
            row.duration = "Unknown";
            try {
                row.projectId = String(sketch::recordingProject(path));
                const auto annotations=sketch::recordingAnnotations(path);
                row.title=String(annotations.title);
                row.tags=String(annotations.tags);
                row.format=std::filesystem::exists(path/"media-v1.json") ? "WavPack float32" : "CAF float32";
                auto media=sketch::currentMedia(path);
                row.bytes=std::filesystem::file_size(media);
                row.size=File::descriptionOfSizeInBytes(int64(row.bytes));
                const auto info = inspect(path);
                row.id = String(info.id);
                if (info.rate > 0) {
                    row.seconds = double(info.frames) / info.rate;
                    row.duration = clockTime(info.frames, info.rate);
                }
                if (!info.project.empty())
                    row.project = String(info.project);
                if (!info.track.empty())
                    row.track = String(info.track);
                if (row.title.isEmpty()) row.title=row.track;
                if (annotations.favorite) row.title=String::fromUTF8("★ ")+row.title;
                if (!annotations.projectName.empty()) row.project=String(annotations.projectName);
                if (!info.createdUTC.empty())
                    row.created = Time::fromISO8601(String(info.createdUTC));
            } catch (const std::exception &) {
                // Keep the row selectable so the tape can report a damaged recording.
            }
            if (row.created == Time{})
                row.created = File(String(path.string())).getCreationTime();
            if (row.created != Time{})
                row.date = row.created.formatted("%Y-%m-%d  %H:%M:%S");
            result.push_back(std::move(row));
        }
            MessageManager::callAsync([safe, generation, result=std::move(result)]() mutable {
                if (!safe || generation != safe->scanGeneration) return;
                safe->allRows = std::move(result);
                safe->empty.setText("No recordings in this scope. Uncheck the project filter to see legacy tapes.", dontSendNotification);
                safe->filterRows();
            });
        }).detach();
        table.grabKeyboardFocus();
    }
    void filterRows() {
        const auto query = search.getText().trim();
        const auto idQuery = String(sketch::recordingIdFromQuery(query.toStdString()));
        rows.clear();
        for (const auto &row : allRows) {
            if (projectOnly.getToggleState() && row.projectId != projectId && idQuery.isEmpty())
                continue;
            if (idQuery.isNotEmpty()) {
                if (row.id.equalsIgnoreCase(idQuery))
                    rows.push_back(row);
                continue;
            }
            if (query.isNotEmpty()) {
                const auto hay = (row.title + " " + row.project + " " + row.track + " " + row.tags).toLowerCase();
                if (!hay.contains(query.toLowerCase()))
                    continue;
            }
            rows.push_back(row);
        }
        const bool missingId = idQuery.isNotEmpty() && rows.empty();
        chooseLibrary.setVisible(missingId);
        if (missingId)
            showError("Recording not found in this library");
        else if (error.getText() == "Recording not found in this library")
            showError({});
        refreshRows();
    }
    void dismiss() {
        setVisible(false);
        exitModalState(0);
    }
    void refreshRows() {
        auto &header = table.getHeader();
        sortOrderChanged(header.getSortColumnId(), header.isSortedForwards());
        empty.setVisible(rows.empty());
    }
    void recordingDeleted(const sketch::Path &path, const sketch::Path &selected) {
        current = selected;
        std::erase_if(allRows, [&](const Row &row) { return row.path == path; });
        filterRows();
        showError({});
        refreshRows();
    }
    void showError(const String &message) {
        error.setText(message, dontSendNotification);
        error.setTooltip(message);
        error.setVisible(message.isNotEmpty());
        resized();
    }
    void paint(Graphics &g) override {
        g.fillAll(panel);
        g.setColour(border);
        g.drawRect(getLocalBounds());
    }
    void resized() override {
        const float gap = getWidth() * 0.012f;
        const float rowH = getHeight() * 0.07f;
        FlexBox column;
        column.flexDirection = FlexBox::Direction::column;
        column.alignItems = FlexBox::AlignItems::stretch;
        FlexBox actions, scope;
        actions.flexDirection = FlexBox::Direction::row;
        actions.alignItems = FlexBox::AlignItems::stretch;
        scope.flexDirection = FlexBox::Direction::row;
        scope.alignItems = FlexBox::AlignItems::stretch;
        actions.items.add(FlexItem(heading).withFlex(1.f));
        actions.items.add(FlexItem(preferences).withFlex(0.7f).withMargin(FlexItem::Margin(0, gap, 0, gap)));
        actions.items.add(FlexItem(finder).withFlex(1.1f).withMargin(FlexItem::Margin(0, gap, 0, 0)));
        actions.items.add(FlexItem(closeButton).withFlex(0.6f));
        scope.items.add(FlexItem(projectOnly).withFlex(1.f));
        scope.items.add(FlexItem(projectButton).withFlex(0.7f).withMargin(FlexItem::Margin(0, gap, 0, gap)));
        scope.items.add(FlexItem(imagesButton).withFlex(0.6f).withMargin(FlexItem::Margin(0, gap, 0, 0)));
        scope.items.add(FlexItem(libraryButton).withFlex(0.9f));
        auto band = [&](FlexBox &row) {
            return FlexItem(0.f, 0.f, row).withFlex(0.f, 0.f, rowH).withMargin(FlexItem::Margin(0, 0, gap, 0));
        };
        column.items.add(band(actions));
        column.items.add(band(scope));
        column.items.add(FlexItem(search).withFlex(0.f, 0.f, rowH * 0.8f).withMargin(FlexItem::Margin(0, 0, gap, 0)));
        if (chooseLibrary.isVisible())
            column.items.add(FlexItem(chooseLibrary).withFlex(0.f, 0.f, rowH * 0.7f).withMargin(FlexItem::Margin(0, 0, gap, 0)));
        if (error.isVisible())
            column.items.add(FlexItem(error).withFlex(0.f, 0.f, rowH * 0.7f).withMargin(FlexItem::Margin(0, 0, gap, 0)));
        column.items.add(FlexItem(table).withFlex(1.f));
        const float pad = getWidth() * 0.02f;
        column.performLayout(getLocalBounds().toFloat().reduced(pad));
        const int headerH = std::max(1, roundToInt(getHeight() * 0.05f));
        table.setHeaderHeight(headerH);
        table.setRowHeight(std::max(1, roundToInt(getHeight() * 0.055f)));
        empty.setBounds(table.getBounds().withTrimmedTop(headerH));
        const int width = std::max(1, table.getWidth());
        auto &header = table.getHeader();
        struct Portion { int id; float share; };
        for (auto portion : {Portion{1, 0.18f}, Portion{2, 0.15f}, Portion{3, 0.2f}, Portion{4, 0.1f},
                             Portion{deleteColumn, 0.07f}, Portion{6, 0.14f}, Portion{7, 0.08f}, Portion{8, 0.08f}})
            header.setColumnWidth(portion.id, std::max(1, roundToInt(float(width) * portion.share)));
        fitLabel(heading, true);
        fitLabel(empty, false);
        fitLabel(error, false);
        repaint();
    }
};
class Editor final : public AudioProcessorEditor, private Timer {
    Theme theme;
    Tape &t;
    Wave wave;
    MarkButton mark;
    TextButton undo{"Undo"}, redo{"Redo"}, previousMark{"Previous"}, nextMark{"Next"};
    bool refreshEdits = true;
    TextButton folder{"Folder..."}, open{"Stored Recordings"}, save{"Save Selection"};
    TextButton timecode{"Default start 01:00:00"};
    TextButton freeRecord{"Free Record"}, newRecording{"New Recording"};
    TrashButton trash;
    TextButton follow{"Follow Transport"}, settingsButton{"Settings"}, markersButton{"Markers"};
    VideoIconButton videoButton;
    VideoPicture videoPicture;
    Label videoStatus;
    std::unique_ptr<AlertWindow> markerDialog;
    std::unique_ptr<AlertWindow> saveDialog;
    ToggleButton dontAskAgain{"Don't ask me again"};
    std::unique_ptr<AlertWindow> deleteDialog;
    SettingsPage settingsPage;
    Label videoSettingsTitle, videoEnableHelp, videoSourceCaption, videoRateCaption, videoResolutionCaption,
        videoCameraCaption;
    ToggleButton videoEnable{"Enable video capture"};
    ComboBox videoSource, videoRate, videoResolution, videoCamera;
    TextButton videoSelectArea{"Select capture area..."};
    Frame lastVideoPreviewFrame = -1;
    sketch::Path videoPackageTape;
    bool videoPackageKnown = false;
    bool videoPackagePresent = false;
    String lastVideoStatusText;
    double nextVideoPreviewLoad = 0;
    RecordingsTable recordings;
    Label settingsTitle, originTitle, originHelp, folderTitle, folderPath, lengthTitle, lengthHelp;
    Label triggersTitle, licenseTitle, licenseStatus, editionLabel, updateStatus;
    ToggleButton markerSpace{"Space in preview"};
    ToggleButton dontAskDelete{"Don't ask before deleting recordings"};
    HotkeyButton markerHotkey;
    TextButton clearHotkey{"Clear"};
    TextButton activateLicense{"Activate"}, deactivateLicense{"Deactivate"}, revalidateLicense{"Revalidate"};
    TextButton purchasePro{"Purchase Pro"}, supportLink{"Support"}, checkUpdates{"Check for Updates"};
    TextEditor licenseKey;
    ComboBox markerMidi;
    ComboBox editionOverride;
    Array<MidiDeviceInfo> midiDevices;
    bool learningHotkey = false;
    bool hotkeyCaptureQueued = false;
    void *hotkeyCapture = nullptr;
    KeyPress capturedHotkey;
    bool settingsOpen = false;
    bool editorOpen = false;
    bool returnToRecordings = false;
    NSViewComponent workspaceComponent;
    SketchWorkspaceHandle workspace = nullptr;
    TooltipWindow tooltips{this};
    TextEditor label, session, maximumLength;
    Label title, state, track, detail, storageStatus, projectCaption, trackCaption;
    ClockReadout time;
    Label storageTitle, storageHelp, storageLowCaption, storageCriticalCaption, storageReserveCaption,
        storageUnavailable;
    TextEditor storageLow, storageCritical, storageReserve;
    struct StorageView {
        std::mutex mutex;
        std::atomic<bool> running{false};
        sketch::LibraryStorage stats;
        String error;
        sketch::Path root, current;
        std::string project;
    };
    std::shared_ptr<StorageView> storageView = std::make_shared<StorageView>();
    double nextStorageCheck = 0;
    InputMeter meter;
    TransportButton record{TransportKey::record, "Record"}, first{TransportKey::first, "Selection start"},
        back{TransportKey::back, "Back 5 seconds"}, play{TransportKey::play, "Play selection"},
        pause{TransportKey::pause, "Pause preview"}, stop{TransportKey::stop, "Stop"},
        forward{TransportKey::forward, "Forward 5 seconds"}, last{TransportKey::last, "Selection end"},
        panicButton{TransportKey::siren, "Panic"};
    ToggleButton loop{"Loop Playback"};
    Label publisher;
    TooltipWindow tips{this, 500};
    bool canUseMarkerKeys() const {
        return mark.isEnabled() && !settingsOpen && !editorOpen && hasKeyboardFocus(true) &&
               !getCurrentlyModalComponent() && !dynamic_cast<TextEditor *>(getCurrentlyFocusedComponent());
    }
    void closeWorkspaceEditor() {
        if (workspace)
            sketch_workspace_flush(workspace);
        editorOpen = false;
        workspaceComponent.setVisible(false);
        for (auto *c : getChildren())
            if (c != &title && c != &publisher && c != &settingsButton && c != &panicButton &&
                c != &settingsPage && c != &recordings && c != &workspaceComponent)
                c->setVisible(!settingsOpen);
        update();
        resized();
    }
    bool videoFeatureOn() const { return hasFeature(Feature::VideoCapture); }
    void applyVideoSetup(VideoSetup setup) {
        std::lock_guard lock(t.controls);
        setup.displayId = t.videoSetup.displayId;
        setup.regionX = t.videoSetup.regionX;
        setup.regionY = t.videoSetup.regionY;
        setup.regionW = t.videoSetup.regionW;
        setup.regionH = t.videoSetup.regionH;
        if (setup.source != VideoSourceKind::Camera)
            setup.screenFps = setup.screenFps > 0 ? setup.screenFps : t.videoSetup.screenFps;
        if (setup.source == VideoSourceKind::Camera || setup.source == VideoSourceKind::ScreenAndCamera)
            setup.cameraFps = setup.cameraFps > 0 ? setup.cameraFps : t.videoSetup.cameraFps;
        if (setup.cameraDeviceId.empty())
            setup.cameraDeviceId = t.videoSetup.cameraDeviceId;
        t.videoSetup = setup;
        t.cameraDevice = String(setup.cameraDeviceId);
        t.captureDisplay = setup.displayId;
        t.syncVideoCapture();
    }
    bool startVideoOnCurrentTake() {
        sketch::Path tape;
        double rate = 0;
        {
            std::lock_guard lock(t.controls);
            if (!t.recorder.busy())
                return false;
            tape = t.recorder.folder();
            rate = t.settings.rate;
        }
        std::string id;
        try {
            id = inspect(tape).id;
        } catch (...) {
        }
        return t.videoCapture.start(tape, id, rate);
    }
    void toggleVideoCapture() {
        if (!videoFeatureOn())
            return;
        const auto status = t.videoCapture.status();
        if (status == VideoCaptureStatus::Finalizing)
            return;
        if (status == VideoCaptureStatus::Recording) {
            t.videoCapture.stop();
            update();
            return;
        }
        bool takeOpen = false;
        {
            std::lock_guard lock(t.controls);
            t.videoSetup.enabled = true;
            t.syncVideoCapture();
            takeOpen = t.recorder.busy();
        }
        bool started = false;
        if (takeOpen) {
            started = startVideoOnCurrentTake();
        } else {
            t.toggleCapture();
            const auto videoStatus = t.videoCapture.status();
            started = t.recorder.busy() && videoStatus != VideoCaptureStatus::Attention &&
                      videoStatus != VideoCaptureStatus::Off;
        }
        if (!started) {
            const auto attention = t.videoCapture.attention();
            message = attention.empty() ? String(t.recorder.error()) : String(attention);
            if (message.isEmpty())
                message = "Video capture didn't start";
        }
        if (settingsOpen)
            syncSettingsVideoControls();
        update();
    }
    void commitVideoSettings() {
        if (!videoFeatureOn())
            return;
        VideoSetup setup = t.videoSetup;
        setup.enabled = videoEnable.getToggleState();
        setup.source = VideoSourceKind(jlimit(0, 2, videoSource.getSelectedId() - 1));
        const int fps = videoRate.getSelectedId() > 0 ? videoRate.getSelectedId() : 5;
        if (setup.source == VideoSourceKind::Camera)
            setup.cameraFps = fps;
        else
            setup.screenFps = fps;
        if (setup.source == VideoSourceKind::ScreenAndCamera)
            setup.cameraFps = std::max(t.videoSetup.cameraFps, 30);
        setup.resolution = videoResolution.getSelectedId() == 1 ? 0 : videoResolution.getSelectedId();
        const auto devices = t.videoCapture.cameras();
        const int cameraIndex = videoCamera.getSelectedItemIndex();
        if (isPositiveAndBelow(cameraIndex, int(devices.size())))
            setup.cameraDeviceId = devices[size_t(cameraIndex)].id;
        const bool stopNow = !setup.enabled && t.videoCapture.status() == VideoCaptureStatus::Recording;
        applyVideoSetup(setup);
        if (stopNow)
            t.videoCapture.stop();
    }
    bool tapeHasVideoPackage(const sketch::Path &tape) {
        if (tape.empty()) {
            videoPackageTape.clear();
            videoPackageKnown = false;
            videoPackagePresent = false;
            return false;
        }
        if (videoPackageKnown && tape == videoPackageTape)
            return videoPackagePresent;
        videoPackageTape = tape;
        videoPackageKnown = true;
        videoPackagePresent = t.videoCapture.hasPackage(tape);
        return videoPackagePresent;
    }
    void invalidateVideoPackageCache() {
        videoPackageKnown = false;
        videoPackagePresent = false;
        lastVideoPreviewFrame = -1;
        nextVideoPreviewLoad = 0;
    }
    void refreshVideoPicture() {
        if (!videoPicture.isVisible())
            return;
        if (t.videoCapture.status() == VideoCaptureStatus::Recording ||
            t.videoCapture.status() == VideoCaptureStatus::Finalizing) {
            videoPicture.setJpeg(t.videoCapture.livePreview().jpeg);
            return;
        }
        sketch::Path tape;
        Frame frame = -1;
        {
            std::lock_guard lock(t.controls);
            tape = t.selected;
            frame = t.playhead();
        }
        if (tape.empty() || frame < 0)
            return;
        if (frame == lastVideoPreviewFrame)
            return;
        const double now = Time::getMillisecondCounterHiRes();
        // AVAssetImageGenerator is too heavy for the message thread at timer rate.
        if (now < nextVideoPreviewLoad)
            return;
        nextVideoPreviewLoad = now + 200.0;
        PreviewFrame preview;
        if (t.videoCapture.loadPreview(tape, frame, preview)) {
            lastVideoPreviewFrame = frame;
            videoPicture.setJpeg(preview.jpeg);
        } else {
            lastVideoPreviewFrame = frame;
        }
    }
    void syncSettingsVideoControls() {
        const bool entitled = videoFeatureOn();
        videoSettingsTitle.setVisible(entitled);
        videoEnable.setVisible(entitled);
        videoEnableHelp.setVisible(entitled);
        videoSource.setVisible(entitled);
        videoRate.setVisible(entitled);
        videoResolution.setVisible(entitled);
        videoCamera.setVisible(entitled);
        videoSelectArea.setVisible(entitled);
        videoSourceCaption.setVisible(entitled);
        videoRateCaption.setVisible(entitled);
        videoResolutionCaption.setVisible(entitled);
        videoCameraCaption.setVisible(entitled);
        if (!entitled)
            return;
        videoEnable.setToggleState(t.videoSetup.enabled, dontSendNotification);
        videoSource.setSelectedId(int(t.videoSetup.source) + 1, dontSendNotification);
        const bool cameraOnly = t.videoSetup.source == VideoSourceKind::Camera;
        videoRate.setSelectedId(cameraOnly ? t.videoSetup.cameraFps : t.videoSetup.screenFps, dontSendNotification);
        videoResolution.setSelectedId(t.videoSetup.resolution > 0 ? t.videoSetup.resolution : 1, dontSendNotification);
        videoCamera.clear(dontSendNotification);
        int selected = 1, index = 1;
        for (const auto &device : t.videoCapture.cameras()) {
            videoCamera.addItem(String(device.name), index);
            if (device.id == t.videoSetup.cameraDeviceId)
                selected = index;
            ++index;
        }
        if (videoCamera.getNumItems() == 0)
            videoCamera.addItem("No camera found", 1);
        videoCamera.setSelectedId(selected, dontSendNotification);
        const bool on = videoEnable.getToggleState();
        const auto kind = VideoSourceKind(jlimit(0, 2, videoSource.getSelectedId() - 1));
        const bool screen = on && (kind == VideoSourceKind::Screen || kind == VideoSourceKind::ScreenAndCamera);
        const bool camera = on && (kind == VideoSourceKind::Camera || kind == VideoSourceKind::ScreenAndCamera);
        videoSelectArea.setVisible(screen);
        videoCamera.setVisible(camera);
        videoCameraCaption.setVisible(camera);
        videoSource.setVisible(on);
        videoSourceCaption.setVisible(on);
        videoRate.setVisible(on);
        videoRateCaption.setVisible(on);
        videoResolution.setVisible(on);
        videoResolutionCaption.setVisible(on);
    }
    static char *workspaceActionThunk(void *context, const char *action, const char *argumentsJSON, char **errorOut) {
        auto *self = static_cast<Editor *>(context);
        return self->handleWorkspaceAction(action, argumentsJSON, errorOut);
    }
    char *handleWorkspaceAction(const char *action, const char *argumentsJSON, char **errorOut) {
        const String name(action ? action : "");
        var args = JSON::parse(String(argumentsJSON ? argumentsJSON : "{}"));
        try {
            if (name == "play" || name == "pause" || name == "seek" || name == "stop" || name == "poll" ||
                name == "loop") {
                if (t.recordingEngaged()) {
                    if (errorOut) *errorOut = strdup("Playback is unavailable while recording");
                    return nullptr;
                }
                std::lock_guard lock(t.controls);
                const double rate = wave.info.rate > 0 ? wave.info.rate : t.settings.rate;
                if (name == "loop") {
                    t.preview.loop = bool(args.getProperty("enabled", false));
                } else if (name == "stop") {
                    t.preview.stop();
                    t.preview.position = 0;
                } else if (name == "seek" || (name == "play" && args.hasProperty("seconds"))) {
                    const double seconds = args.getProperty("seconds", 0.0);
                    seekTo(Frame(seconds * rate));
                }
                if (name == "play") {
                    if (t.preview.playing.load() && t.preview.paused.load())
                        t.preview.paused = false;
                    else if (!t.preview.playing.load() && !loaded.empty()) {
                        const auto start =
                            args.hasProperty("seconds") ? t.preview.position.load() : t.playhead();
                        audition(start < 0 ? 0 : start);
                    }
                } else if (name == "pause") {
                    if (t.preview.playing.load())
                        t.preview.paused = true;
                }
                const auto frame = t.preview.position.load();
                DynamicObject::Ptr state = new DynamicObject();
                state->setProperty("position", frame < 0 || rate <= 0 ? 0.0 : double(frame) / rate);
                state->setProperty("duration", rate > 0 ? double(wave.info.frames) / rate : 0.0);
                state->setProperty("playing", t.preview.playing.load() && !t.preview.paused.load());
                state->setProperty("loop", t.preview.loop.load());
                const auto json = JSON::toString(var(state.get()));
                return strdup(json.toRawUTF8());
            }
            if (name == "openInLibrary") {
                if (workspace) sketch_workspace_flush(workspace);
                String recording = args.getProperty("recordingId", String()).toString();
                String visual = args.getProperty("visualId", String()).toString();
                if (recording.isEmpty()) {
                    try {
                        if (!t.selected.empty()) recording = String(inspect(t.selected).id);
                    } catch (...) {}
                }
                URL url = libraryURL(recording, {}, visual, true);
                if (!url.launchInDefaultBrowser()) {
                    if (errorOut)
                        *errorOut = strdup("Open SketchTape Library.app once from Finder to register it, then try again.");
                    return nullptr;
                }
                return strdup("{\"ok\":true}");
            }
            if (name == "reveal") {
                std::lock_guard lock(t.controls);
                if (t.selected.empty()) {
                    if (errorOut) *errorOut = strdup("No recording is selected");
                    return nullptr;
                }
                File(String(t.selected.string())).revealToUser();
                return strdup("{\"ok\":true}");
            }
            if (name == "chooseVideo" || name == "importImage") {
                if (errorOut)
                    *errorOut = strdup(name == "chooseVideo"
                                           ? "Choose Video is available in the shared editor after the recording is enrolled"
                                           : "Import Image from the Library app or use paste where supported");
                // AU opens native panels through the workspace host path in a follow-up; Library handles pickers today.
                return strdup("{\"cancelled\":true}");
            }
            if (errorOut) *errorOut = strdup("Unsupported host action");
            return nullptr;
        } catch (const std::exception &e) {
            if (errorOut) *errorOut = strdup(e.what());
            return nullptr;
        }
    }
    URL libraryURL(const String &recording, const String &marker = {}, const String &visual = {},
                   bool editorRoute = false) {
        String root, project, projectName;
        {
            std::lock_guard lock(t.controls);
            root = String(t.settings.root.string());
            project = String(t.settings.projectId);
            projectName = String(t.activeProjectName());
        }
        URL url("sketchtape-library://open");
        url = url.withParameter("root", root)
                 .withParameter("project", project)
                 .withParameter("projectName", projectName)
                 .withParameter("recording", recording);
        if (editorRoute)
            url = url.withParameter("route", "editor");
        if (visual.isNotEmpty())
            url = url.withParameter("visual", visual);
        if (marker.isNotEmpty()) {
            url = url.withParameter("imageTargetType", "marker").withParameter("imageTargetId", marker);
            if (visual.isEmpty())
                url = url.withParameter("anchorType", "marker").withParameter("anchorId", marker);
        } else if (recording.isNotEmpty()) {
            url = url.withParameter("imageTargetType", "recording").withParameter("imageTargetId", recording);
        } else {
            url = url.withParameter("imageTargetType", "project").withParameter("imageTargetId", project);
        }
        return url;
    }
    void openWorkspaceEditor(const sketch::Path &tapePath, const String &marker = {}, const String &visual = {}) {
        String recording;
        try {
            recording = String(inspect(tapePath).id);
        } catch (const std::exception &e) {
            message = e.what();
            return;
        }
        if (recording.isEmpty()) {
            message = "Select a recording before opening the editor.";
            return;
        }
        sketch::Path root;
        {
            std::lock_guard lock(t.controls);
            root = t.settings.root;
        }
        // Enroll the trusted AU tape path when the catalog does not yet contain it.
        try {
            char *catalog = sketch_catalog_path(root.string().c_str());
            DynamicObject::Ptr args = new DynamicObject();
            args->setProperty("path", String(tapePath.string()));
            args->setProperty("id", recording);
            DynamicObject::Ptr request = new DynamicObject();
            request->setProperty("version", 1);
            request->setProperty("operation", "enrollRecording");
            request->setProperty("arguments", var(args.get()));
            const String body = JSON::toString(var(request.get()));
            if (char *result = sketch_library_request(root.string().c_str(), catalog ? catalog : "", body.toRawUTF8()))
                sketch_library_free(result);
            sketch_catalog_path_free(catalog);
        } catch (...) {
        }
        if (!workspace) {
            workspace = sketch_workspace_create();
            sketch_workspace_set_close_handler(workspace, [](void *ctx) {
                static_cast<Editor *>(ctx)->closeWorkspaceEditor();
            }, this);
            sketch_workspace_set_action_handler(workspace, &Editor::workspaceActionThunk, this);
            workspaceComponent.setView(sketch_workspace_nsview(workspace));
            sketch_workspace_load(workspace);
        }
        DynamicObject::Ptr caps = new DynamicObject();
        caps->setProperty("screenshot", false);
        caps->setProperty("chooseVideo", true);
        caps->setProperty("openInLibrary", true);
        caps->setProperty("host", "au");
        sketch_workspace_set_context(workspace, root.string().c_str(), recording.toRawUTF8(),
                                     visual.toRawUTF8(), JSON::toString(var(caps.get())).toRawUTF8());
        editorOpen = true;
        settingsOpen = false;
        settingsPage.setVisible(false);
        for (auto *c : getChildren())
            if (c != &title && c != &publisher && c != &settingsButton && c != &panicButton &&
                c != &workspaceComponent && c != &recordings)
                c->setVisible(false);
        workspaceComponent.setVisible(true);
        resized();
        workspaceComponent.grabKeyboardFocus();
    }
    bool canMarkWithSpace() const {
        return t.markerSpace && t.isPreviewOnlyPlaying() && canUseMarkerKeys();
    }
    void stopHotkeyCapture() {
        hotkeyCaptureQueued = false;
        if (hotkeyCapture) {
            sketch_key_capture_end(hotkeyCapture);
            hotkeyCapture = nullptr;
        }
    }
    void beginHotkeyCapture() {
        stopHotkeyCapture();
        hotkeyCapture = sketch_key_capture_begin(
            [](void *context, int keyCode, int modifiers, unsigned text) {
                return static_cast<Editor *>(context)->takeCapturedKey(keyCode, modifiers, text);
            },
            this);
    }
    int takeCapturedKey(int keyCode, int sketchModifiers, unsigned text) {
        if (!learningHotkey)
            return 0;
        if (hotkeyCaptureQueued)
            return 1;
        int flags = 0;
        if (sketchModifiers & 1)
            flags |= ModifierKeys::commandModifier;
        if (sketchModifiers & 2)
            flags |= ModifierKeys::shiftModifier;
        if (sketchModifiers & 4)
            flags |= ModifierKeys::altModifier;
        if (sketchModifiers & 8)
            flags |= ModifierKeys::ctrlModifier;
        capturedHotkey = KeyPress(keyCode, ModifierKeys(flags), (juce_wchar)text);
        if (capturedHotkey.isKeyCode(KeyPress::spaceKey))
            return 1;
        hotkeyCaptureQueued = true;
        MessageManager::callAsync([safe = Component::SafePointer<Editor>(this)] {
            if (safe)
                safe->acceptHotkey(safe->capturedHotkey);
        });
        return 1;
    }
    bool acceptHotkey(const KeyPress &key) {
        if (key.isKeyCode(KeyPress::spaceKey))
            return true;
        if (!learningHotkey && !hotkeyCaptureQueued)
            return false;
        {
            std::lock_guard lock(t.controls);
            if (!key.isKeyCode(KeyPress::escapeKey))
                t.markerHotkey = KeyPress(key.getKeyCode(), key.getModifiers().withoutMouseButtons(), 0);
            learningHotkey = false;
        }
        stopHotkeyCapture();
        updateHotkeyButton();
        return true;
    }
    void updateHotkeyButton() {
        const bool assigned = t.markerHotkey.isValid();
        markerHotkey.learning = learningHotkey;
        markerHotkey.setButtonText(learningHotkey ? String::fromUTF8("Press a key…") : assigned
                                   ? t.markerHotkey.getTextDescriptionWithIcons() : String::fromUTF8("Assign hotkey…"));
        clearHotkey.setEnabled(assigned);
    }
    void refreshMidiDevices() {
        midiDevices = MidiInput::getAvailableDevices();
        const auto selected = t.getMarkerMidiDevice();
        markerMidi.clear(dontSendNotification);
        markerMidi.addItem("MIDI: Off", 1);
        int selectedId = 1;
        for (int i = 0; i < midiDevices.size(); ++i) {
            markerMidi.addItem(midiDevices[i].name, i + 2);
            if (midiDevices[i].identifier == selected)
                selectedId = i + 2;
        }
        if (selected.isNotEmpty() && selectedId == 1) {
            selectedId = midiDevices.size() + 2;
            markerMidi.addItem("MIDI input unavailable", selectedId);
        }
        markerMidi.setSelectedId(selectedId, dontSendNotification);
    }
    void seekTo(Frame target) {
        const Frame frames = wave.info.frames;
        if (frames <= 0)
            return;
        target = std::clamp(target, Frame{0}, frames - 1);
        if (t.preview.playing && !t.preview.paused) {
            const auto cue = playbackCue(target, t.range, frames, t.preview.loop, true);
            if (cue.range.end <= cue.range.first)
                return;
            t.preview.play(t.selected, wave.info, cue.range, cue.start);
        } else {
            t.preview.stop();
            t.preview.position = target;
        }
        wave.refresh();
    }
    // A point left by a click is not a selection. Return-to-start lands on the
    // first sample of a real selection, or the start of the recording.
    void returnToStart() {
        std::lock_guard lock(t.controls);
        const Frame frames = wave.info.frames;
        if (frames <= 0)
            return;
        const Frame target = returnToStartFrame(t.range, frames);
        if (t.preview.playing && !t.preview.paused) {
            const auto cue = playbackCue(target, t.range, frames, t.preview.loop, true);
            if (cue.range.end <= cue.range.first)
                return;
            t.preview.play(t.selected, wave.info, cue.range, cue.start);
        } else {
            t.preview.stop();
            t.preview.position = target;
        }
        wave.centreOnPlayhead();
        wave.refresh();
    }
    bool measureTape() {
        std::lock_guard lock(t.controls);
        if (t.selected.empty())
            return false;
        try {
            auto info = inspect(t.selected);
            if (info.frames <= 0 || !(info.rate > 0.0))
                return false;
            wave.info = info;
            return true;
        } catch (...) {
            return false;
        }
    }
    bool audition(Frame preferred) {
        std::lock_guard lock(t.controls);
        if (t.selected.empty())
            return false;
        if (wave.info.frames <= 0 || !(wave.info.rate > 0.0))
            if (!measureTape())
                return false;
        if (!previewRatesMatch(t.getSampleRate(), wave.info.rate))
            return false;
        const auto cue = playbackCue(preferred, t.range, wave.info.frames, t.preview.loop.load());
        if (cue.range.end <= cue.range.first)
            return false;
        t.preview.play(t.selected, wave.info, cue.range, cue.start);
        return t.preview.playing.load() && !t.preview.readFailed.load();
    }
    // Start from stopped using the single playback cue. A checked loop begins at
    // the selection start or the first sample. Loop off begins under the playhead.
    void startPlayheadPlayback(bool keepPause) {
        const bool paused = keepPause && t.preview.paused.load() && t.preview.playing.load();
        const Frame head = t.playhead();
        bool started = audition(head);
        if (!started) {
            measureTape();
            started = audition(head);
        }
        if (started && paused)
            t.preview.paused = true;
        if (!started) {
            if (t.selected.empty() || wave.info.frames <= 0)
                message = "Nothing recorded to play yet";
            else if (!previewRatesMatch(t.getSampleRate(), wave.info.rate))
                message = "Preview needs the project sample rate to match this recording.";
            else
                message = "Playback didn't start";
        } else if (message == "Playback didn't start" || message == "Nothing recorded to play yet") {
            message.clear();
        }
        update();
        repaint();
    }
    void cueTape(Frame target) {
        std::lock_guard lock(t.controls);
        const Frame frames = wave.info.frames;
        if (frames <= 0)
            return;
        target = std::clamp<Frame>(target, 0, frames);
        const bool looping = t.preview.loop.load();
        const bool playing = t.preview.playing.load();
        const bool paused = t.preview.paused.load();
        if (playing && !paused) {
            // The frame after the last sample is the end of the recording, not more audio.
            if (target >= frames) {
                t.preview.stop();
                t.preview.position = frames;
            } else {
                const auto cue = playbackCue(target, t.range, frames, looping, true);
                if (cue.range.end > cue.range.first)
                    t.preview.play(t.selected, wave.info, cue.range, cue.start);
            }
        } else {
            t.preview.stop();
            t.preview.position = target;
            if (playing && paused) {
                const auto cue = playbackCue(target, t.range, frames, looping, true);
                if (cue.range.end > cue.range.first && target >= cue.range.first && target < cue.range.end) {
                    t.preview.play(t.selected, wave.info, cue.range, target);
                    t.preview.paused = true;
                }
            }
        }
        invalidate();
        wave.centreOnPlayhead();
        wave.refresh();
    }
    void jumpToMarker(Frame target) {
        std::lock_guard lock(t.controls);
        target = std::clamp<Frame>(target, 0, std::max<Frame>(0, wave.info.frames - 1));
        auto r = selection();
        if (target < r.first || target >= r.end) {
            t.range = {};
            r = {0, wave.info.frames};
        }
        const bool playing = t.preview.playing, paused = t.preview.paused;
        t.pin = -1;
        if (playing && target < r.end) {
            t.preview.play(t.selected, wave.info, r, target);
            t.preview.paused = paused;
        } else {
            t.preview.stop();
            t.preview.position = target;
        }
        invalidate();
        update();
    }
    void editMarker(Marker marker, sketch::Path source) {
        if (markerDialog)
            return;
        markerDialog = std::make_unique<AlertWindow>(
            "Rename Marker", "Enter a name, or leave blank to restore its number.", MessageBoxIconType::NoIcon);
        auto *dialog = markerDialog.get();
        // Keep the dialog inside the host's plug-in view so it can receive input.
        addChildComponent(*dialog);
        dialog->addTextEditor("name", String(marker.name), "Name");
        auto *name = dialog->getTextEditor("name");
        name->setInputRestrictions(128);
        dialog->addButton("Save", 1, KeyPress(KeyPress::returnKey));
        dialog->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
        dialog->setCentrePosition(getLocalBounds().getCentre());
        dialog->enterModalState(
            false, ModalCallbackFunction::create(
                       [safe = Component::SafePointer<Editor>(this), id = marker.id, source](int result) {
                           if (!safe)
                               return;
                           auto dismissed = std::move(safe->markerDialog);
                           if (result != 1)
                               return;
                           try {
                               renameMarker(source, id, dismissed->getTextEditorContents("name").toStdString());
                               safe->refreshEdits = true;
                               safe->message = "Marker name saved";
                           } catch (const std::exception &e) {
                               safe->message = e.what();
                           }
                           safe->update();
                       }));
        name->grabKeyboardFocus();
        name->selectAll();
    }
    PopupMenu markerActions(const Marker &marker, const sketch::Path &source) {
        PopupMenu actions;
        const auto onMarker = [safe = Component::SafePointer<Editor>(this), marker, source](auto action) {
            return [safe, marker, source, action] {
                if (!safe)
                    return;
                std::lock_guard lock(safe->t.controls);
                if (source == safe->t.selected)
                    action(*safe, marker, source);
            };
        };
        actions.addItem("Jump to", onMarker([](Editor &editor, const Marker &item, const sketch::Path &) {
            editor.jumpToMarker(item.frame);
        }));
        actions.addItem("Rename", onMarker([](Editor &editor, const Marker &item, const sketch::Path &path) {
            editor.editMarker(item, path);
        }));
        actions.addItem("Delete", onMarker([](Editor &editor, const Marker &item, const sketch::Path &path) {
            try {
                deleteMarker(path, item.id);
                editor.refreshEdits = true;
                if (editor.t.pin == item.frame) {
                    editor.t.pin = -1;
                    editor.invalidate();
                }
                editor.message = "Marker deleted";
            } catch (const std::exception &e) {
                editor.message = e.what();
            }
            editor.update();
        }));
        actions.addItem("Move to cursor", onMarker([](Editor &editor, const Marker &item, const sketch::Path &path) {
            try {
                moveMarker(path, item.id, editor.t.playhead());
                editor.refreshEdits = true;
                editor.message = "Marker moved";
            } catch (const std::exception &e) { editor.message = e.what(); }
            editor.update();
        }));
        actions.addItem(String::fromUTF8("Notes and colour…"), onMarker([](Editor &editor, const Marker &item, const sketch::Path &path) {
            editor.editNotes(item, path);
        }));
        actions.addItem("Open Editor / Images", onMarker([](Editor &editor, const Marker &item, const sketch::Path &path) {
            editor.openWorkspaceEditor(path, String(item.uuid));
        }));
        return actions;
    }
    void openImages(const String &marker = {}) {
        // Project gallery fallback when no recording is selected — keep the external Library URL.
        String recording;
        try { if (!t.selected.empty()) recording = String(inspect(t.selected).id); } catch (...) {}
        if (recording.isNotEmpty() && marker.isEmpty()) {
            openWorkspaceEditor(t.selected);
            return;
        }
        URL url = libraryURL(recording, marker);
        if (!url.launchInDefaultBrowser()) message = "Open SketchTape Library.app once from Finder to register image actions.";
    }
    void showMarkerMenu(const Marker &marker, Point<int> screenPosition) {
        markerActions(marker, loaded).showMenuAsync(
            PopupMenu::Options().withTargetComponent(wave).withParentComponent(this)
                                .withTargetScreenArea(Rectangle<int>().withPosition(screenPosition)),
            [](int) {});
    }
    void showMarkers() {
        std::lock_guard lock(t.controls);
        const auto source = loaded;
        PopupMenu menu;
        for (const auto &marker : wave.visibleMarks)
            menu.addSubMenu(markerCaption(marker), markerActions(marker, source));
        if (wave.visibleMarks.empty()) menu.addItem("No markers", false, false, nullptr);
        menu.addSeparator();
        menu.addItem(1001, "Newer markers", page > 0);
        menu.addItem(1002, "Older markers", page + 64 < wave.overviewMarks.size());
        // Keep the menu and its submenus on Logic's plug-in view peer.
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&markersButton).withParentComponent(this),
            [safe = Component::SafePointer<Editor>(this), source](int id) {
                if (!safe || (id != 1001 && id != 1002))
                    return;
                std::lock_guard lock(safe->t.controls);
                if (source != safe->t.selected)
                    return;
                safe->page = id == 1002 ? safe->page + 64 : safe->page >= 64 ? safe->page - 64 : 0;
                safe->update();
                safe->showMarkers();
            });
    }
    std::unique_ptr<FileChooser> picker;
    std::future<std::pair<sketch::Path, Frame>> job;
    sketch::Path loaded, preparedSource;
    sketch::Range selectionAtStart;
    Frame preparedPin = -1;
    bool pending = false;
    bool exportingSave = false;
    bool openManagementAfterSave = false;
    bool refreshing = false;
    int heldMarkerKey = 0;
    size_t page = 0;
    uint64_t seenMarkerRevision = 0;
    uintmax_t overviewMarkerBytes = 0;
    std::filesystem::file_time_type overviewMarkerMetadata{};
    String message;
    template <class... T> void show(T &...controls) {
        (addAndMakeVisible(controls), ...);
    }
    void invalidate() { wave.editMode(); }
    String capturedAt(Frame frame) const {
        const double rate = wave.info.rate > 0 ? wave.info.rate : t.settings.rate;
        if (loaded.empty() || !(rate > 0) || frame < 0)
            return {};
        if (const auto captured = wallTimeAt(loaded, frame, rate, wave.info.createdUTC))
            return formatTimeOfDay(*captured);
        return {};
    }
    String markerCaption(const Marker &marker) const {
        auto text = String(marker.name) + String::fromUTF8("  ·  ") + timelineTime(marker.frame, wave.info.rate);
        if (const auto captured = capturedAt(marker.frame); captured.isNotEmpty())
            text += String::fromUTF8("  ·  ") + captured;
        return text;
    }
    bool saveRecordingPreference(const String &key, bool value) {
        PropertiesFile preferences(recordingPreferences());
        preferences.setValue(key, value);
        if (preferences.saveIfNeeded())
            return true;
        message = "Could not save the setting.";
        return false;
    }
    bool saveDeletePreference(bool skip) {
        if (!saveRecordingPreference(skipDeleteConfirmation, skip)) {
            message = "Could not save the recording deletion preference.";
            return false;
        }
        return true;
    }
    void deleteRecording(const sketch::Path &path, bool skipNextTime = false) {
        std::lock_guard lock(t.controls);
        try {
            if (job.valid() && preparedSource == path)
                throw std::runtime_error("Wait for the audio export to finish before deleting this recording.");
            t.trashRecording(path);
            if (recordings.isVisible())
                recordings.recordingDeleted(path, t.selected);
            message = "Recording moved to Trash";
            if (skipNextTime && !saveDeletePreference(true) && recordings.isVisible())
                recordings.showError(message);
        } catch (const std::exception &e) {
            message = e.what();
            if (recordings.isVisible())
                recordings.showError(message);
        }
        update();
    }
    void requestDelete(sketch::Path path, const String &description) {
        if (path.empty() || deleteDialog)
            return;
        if (PropertiesFile(recordingPreferences()).getBoolValue(skipDeleteConfirmation)) {
            deleteRecording(path);
            return;
        }
        deleteDialog = std::make_unique<AlertWindow>(
            "Delete recording?", "Are you sure you want to move this recording to Trash?\n\n" + description,
            MessageBoxIconType::WarningIcon);
        auto &dialog = *deleteDialog;
        addChildComponent(dialog);
        dontAskAgain.setName({}); // Avoid AlertWindow's label above the checkbox.
        dontAskAgain.setButtonText("Don't ask me again");
        dontAskAgain.setSize(210, 26);
        dontAskAgain.setToggleState(false, dontSendNotification);
        dialog.addCustomComponent(&dontAskAgain);
        dialog.addButton("No", 0, KeyPress(KeyPress::escapeKey), KeyPress(KeyPress::returnKey));
        dialog.addButton("Yes", 1);
        dialog.setCentrePosition(getLocalBounds().getCentre());
        dialog.enterModalState(false, ModalCallbackFunction::create(
            [safe = Component::SafePointer<Editor>(this), path = std::move(path)](int result) {
                if (!safe)
                    return;
                const bool skip = safe->dontAskAgain.getToggleState();
                safe->deleteDialog.reset();
                if (result == 1)
                    safe->deleteRecording(path, skip);
            }));
        dialog.toFront(false);
        dialog.getButton("No")->grabKeyboardFocus();
    }
    sketch::Range selection() const {
        auto r = t.range;
        if (r.end <= r.first)
            return {std::clamp<Frame>(r.first, 0, wave.info.frames), wave.info.frames};
        return r;
    }
    void markNow() {
        try {
            if (const auto frame = t.addMarker()) {
                message = "Marker saved at " + timelineTime(*frame, wave.info.rate > 0 ? wave.info.rate : t.settings.rate, 3);
                if (const auto captured = capturedAt(*frame); captured.isNotEmpty())
                    message += String::fromUTF8("  ·  ") + captured;
            }
        } catch (const std::exception &e) { message = e.what(); }
        update();
    }
    bool history(bool forward) {
        try {
            if (!t.editHistory(forward)) return false;
            message = forward ? "Edit redone" : "Edit undone";
            refreshEdits = true;
        } catch (const std::exception &e) { message = e.what(); }
        update();
        return true;
    }
    void navigateMarker(bool forward) {
        const auto cursor = t.playhead();
        Frame nearest = forward ? INT64_MAX : -1;
        for (const auto &m : wave.overviewMarks)
            if (forward ? m.frame > cursor && m.frame < nearest : m.frame < cursor && m.frame > nearest)
                nearest = m.frame;
        if (nearest != -1 && nearest != INT64_MAX) jumpToMarker(nearest);
    }
    void editNotes(const Marker &m, const sketch::Path &path) {
        if (markerDialog) return;
        markerDialog = std::make_unique<AlertWindow>("Marker details", "Keep a note or choose a flag colour.",
                                                    MessageBoxIconType::NoIcon);
        auto *dialog = markerDialog.get();
        addChildComponent(*dialog);
        dialog->addTextEditor("notes", String(m.notes), "Notes");
        dialog->addComboBox("colour", {"Amber", "Mint", "Blue", "Red"}, "Colour");
        auto *colour = dialog->getComboBoxComponent("colour");
        const StringArray palette{"Amber", "Mint", "Blue", "Red"};
        colour->setSelectedItemIndex(std::max(0, palette.indexOf(String(m.colour))));
        dialog->addButton("Save", 1, KeyPress(KeyPress::returnKey));
        dialog->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
        dialog->setCentrePosition(getLocalBounds().getCentre());
        dialog->enterModalState(false, ModalCallbackFunction::create(
            [safe = Component::SafePointer<Editor>(this), path, id = m.id](int result) {
                if (!safe) return;
                auto dismissed = std::move(safe->markerDialog);
                if (result != 1) return;
                try {
                    annotateMarker(path, id, dismissed->getTextEditorContents("notes").toStdString(),
                                   dismissed->getComboBoxComponent("colour")->getText().toStdString());
                    safe->refreshEdits = true;
                } catch (const std::exception &e) { safe->message = e.what(); }
                safe->update();
            }));
        dialog->getTextEditor("notes")->grabKeyboardFocus();
    }
    void pick(bool root) {
        picker = std::make_unique<FileChooser>(root ? "Recording destination" : "Open a recording folder",
                                               File(String(t.settings.root.string())));
        picker->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                            [safe = Component::SafePointer<Editor>(this), root](const FileChooser &chooser) {
                                if (!safe)
                                    return;
                                auto &self = *safe;
                                auto f = chooser.getResult();
                                if (f == File())
                                    return;
                                std::lock_guard lock(self.t.controls);
                                sketch::Path p = f.getFullPathName().toStdString();
                                try {
                                    if (root) {
                                        self.t.settings.root = p;
                                        self.message = "Destination: " + f.getFileName();
                                    } else {
                                        inspect(p);
                                        self.t.preview.stop();
                                        self.t.selected = p;
                                        self.t.range = {};
                                        self.t.pin = -1;
                                        self.invalidate();
                                        self.message.clear();
                                    }
                                } catch (const std::exception &e) {
                                    self.message = e.what();
                                }
                                self.update();
                            });
    }
    void commitSelectionSave(String title, String notes, String tagsText) {
        sketch::Path source, root;
        sketch::Range range;
        String projectId;
        double rate = 0;
        {
            std::lock_guard lock(t.controls);
            source = t.selected;
            root = t.settings.root;
            range = t.range;
            projectId = String(t.settings.projectId);
            rate = wave.info.rate;
        }
        if (source.empty() || range.end <= range.first) {
            message = "Highlight a selection before saving";
            update();
            return;
        }
        title = title.trim();
        notes = notes.trim();
        StringArray tags;
        for (auto part : StringArray::fromTokens(tagsText, ",", "")) {
            auto tag = part.trim();
            if (tag.isNotEmpty())
                tags.addIfNotAlreadyThere(tag);
        }
        try {
            saveIdea(source, range, title.toStdString(), tags.joinIntoString(", ").toStdString(), false);
            const auto info = inspect(source);
            const String id(info.id);
            DynamicObject::Ptr enrollArgs = new DynamicObject();
            enrollArgs->setProperty("path", String(source.string()));
            enrollArgs->setProperty("id", id);
            DynamicObject::Ptr enroll = new DynamicObject();
            enroll->setProperty("version", 1);
            enroll->setProperty("operation", "enrollRecording");
            enroll->setProperty("arguments", var(enrollArgs.get()));
            libraryCall(root, enroll.get());
            DynamicObject::Ptr getArgs = new DynamicObject();
            getArgs->setProperty("id", id);
            DynamicObject::Ptr get = new DynamicObject();
            get->setProperty("version", 1);
            get->setProperty("operation", "getRecording");
            get->setProperty("arguments", var(getArgs.get()));
            const var current = libraryCall(root, get.get());
            const var recording = current.getProperty("recording", var());
            StringArray merged;
            if (auto *existing = recording.getProperty("tags", var()).getArray())
                for (const auto &tag : *existing) {
                    auto text = tag.toString().trim();
                    if (text.isNotEmpty())
                        merged.addIfNotAlreadyThere(text);
                }
            for (const auto &tag : tags)
                merged.addIfNotAlreadyThere(tag);
            DynamicObject::Ptr patch = new DynamicObject();
            if (title.isNotEmpty())
                patch->setProperty("title", title);
            if (notes.isNotEmpty())
                patch->setProperty("notes", notes);
            Array<var> tagVars;
            for (const auto &tag : merged)
                tagVars.add(tag);
            patch->setProperty("tags", tagVars);
            DynamicObject::Ptr updateArgs = new DynamicObject();
            updateArgs->setProperty("id", id);
            updateArgs->setProperty("revision", recording.getProperty("revision", 0));
            updateArgs->setProperty("patch", var(patch.get()));
            DynamicObject::Ptr update = new DynamicObject();
            update->setProperty("version", 1);
            update->setProperty("operation", "updateRecordingMetadata");
            update->setProperty("arguments", var(updateArgs.get()));
            libraryCall(root, update.get());
            auto safeName = File::createLegalFileName(title.isNotEmpty() ? title : "Selection");
            if (safeName.isEmpty())
                safeName = "Selection";
            const auto dest = source / "Exports" /
                              (safeName.toStdString() + "_" + std::to_string(range.first) + "-" +
                               std::to_string(range.end) + ".wav");
            message = rate > 0 ? "Saving " + timelineTime(range.first, rate) + " - " + timelineTime(range.end, rate)
                               : "Saving selection";
            openManagementAfterSave = true;
            prepare(dest, true);
            recordings.open(root, source, projectId);
            if (!job.valid())
                recordings.showError(message);
        } catch (const std::exception &e) {
            message = e.what();
            openManagementAfterSave = false;
            update();
        }
    }
    void prepare(sketch::Path dest, bool saveAs) {
        if (job.valid())
            return;
        if (!hasFeature(Feature::AudioExport)) {
            message = "Audio export is not available in this edition.";
            return;
        }
        auto source = t.selected;
        auto r = selection();
        if (r.end <= r.first) {
            message = "Select recorded audio first";
            return;
        }
        preparedSource = source;
        selectionAtStart = t.range;
        preparedPin = t.pin;
        exportingSave = saveAs;
        invalidate();
        if (!saveAs)
            wave.beginDragMode(r);
        message = "Preparing WAV";
        auto origin = t.timecodeOrigin;
        job = std::async(std::launch::async, [source, r, dest, origin] {
            auto timestamp = exportWave(source, r, dest, origin);
            return std::make_pair(dest, timestamp);
        });
    }
    void timerCallback() override {
        std::lock_guard lock(t.controls);
        update();
    }
    void update() {
        if (refreshing)
            return;
        refreshing = true;
        struct RefreshGuard {
            bool &flag;
            ~RefreshGuard() { flag = false; }
        } guard{refreshing};
        // Resolve Logic's project before taking the plug-in lock. The lookup reads Logic's
        // open files and must not stall the audio thread.
        const auto logicProject = logicProjectName(getPeer() != nullptr ? getPeer()->getNativeHandle() : nullptr);
        std::lock_guard lock(t.controls);
        if (seenMarkerRevision != t.markerRevision) {
            seenMarkerRevision = t.markerRevision;
            page = 0;
            refreshEdits = true;
        }
        pending = false;
        if (job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                auto result = job.get();
                message = exportingSave ? "Saved " + String(result.first.filename().string()) : "WAV ready";
                if (!exportingSave && wave.surface.isVisible() && t.selected == preparedSource &&
                    t.range.first == selectionAtStart.first && t.range.end == selectionAtStart.end &&
                    t.pin == preparedPin) {
                    wave.finishPreparation(File(String(result.first.string())), result.second);
                    message = result.second == INT64_MIN
                                  ? "Original position unavailable | use Logic snap"
                                  : "After dropping | Edit > Move > To Recorded Position";
                } else
                    invalidate();
            } catch (const std::exception &e) {
                message = e.what();
                invalidate();
                if (openManagementAfterSave && recordings.isVisible())
                    recordings.showError(message);
            }
            openManagementAfterSave = false;
        }
        const auto clock = Time::getMillisecondCounterHiRes();
        if (clock >= nextStorageCheck && !storageView->running.exchange(true)) {
            nextStorageCheck = clock + 5000;
            const auto root = t.settings.root, current = t.selected;
            const auto project = t.settings.projectId;
            std::thread([view=storageView,root,current,project] {
                sketch::LibraryStorage stats;
                String error;
                try { stats = sketch::measureLibraryStorage(root,project,current); }
                catch (const std::exception &e) { error=e.what(); }
                { std::lock_guard lock(view->mutex); view->stats=stats; view->error=error; view->root=root; view->current=current; view->project=project; }
                view->running=false;
            }).detach();
        }
        {
            std::lock_guard lock(storageView->mutex);
            const auto &stats=storageView->stats;
            const auto size=[](uint64_t value){ return File::descriptionOfSizeInBytes(int64(value)); };
            String text;
            auto statusColour = muted;
            if (storageView->root != t.settings.root || storageView->project != t.settings.projectId)
                text = "Calculating how much space recordings are using…";
            else if (storageView->error.isNotEmpty())
                text = "Could not measure storage: " + storageView->error;
            else {
                if (t.recorder.busy())
                    text = "Recording now: about " +
                           size(uint64_t(t.recorder.elapsed()) * t.settings.channels * 4) +
                           " accepted, " + size(uint64_t(t.recorder.committed()) * t.settings.channels * 4) +
                           " written to disk. ";
                else
                    text = "This tape: " + size(stats.currentBytes) + ". ";
                text += "This project: " + size(stats.projectBytes) + ". Library: " + size(stats.libraryBytes) +
                        ". Free on the recording disk: " + size(stats.availableBytes) + ".";
                if (stats.availableBytes <= t.settings.criticalSpaceWarning) {
                    text = "Critical: the recording disk is almost full. " + text;
                    statusColour = red;
                } else if (stats.availableBytes <= t.settings.lowSpaceWarning) {
                    text = "Low space on the recording disk. " + text;
                    statusColour = amber;
                }
            }
            storageStatus.setColour(Label::textColourId, statusColour);
            storageStatus.setText(text, dontSendNotification);
        }
        const auto st = t.recorder.status();
        const bool active = t.recorder.busy();
        const bool engaged = t.recordingEngaged();
        const auto presentation = recordingPresentation(t.settings.follow, engaged, st);
        const auto *playbackStatus = t.preview.playing
            ? (t.preview.paused ? "Playback · Paused" : "Playback · Playing")
            : "Playback · Stopped";
        state.setText(String::fromUTF8(engaged || st == Status::error ? presentation.label : playbackStatus),
                      dontSendNotification);
        const auto actionColour = st == Status::error ? red : !engaged ? blue
                                 : presentation.indicator == RecordIndicator::recording ? red
                                 : presentation.indicator == RecordIndicator::waiting ? amber : muted;
        state.setColour(Label::textColourId, actionColour);
        record.setToggleState(engaged, dontSendNotification);
        record.setRecordIndicator(presentation.indicator, (Time::getMillisecondCounter() / 600) % 2 == 0);
        record.setActionColour(actionColour);
        record.setButtonText(t.settings.follow ? (engaged ? "DISARM" : "ARM")
                                               : (engaged ? "PAUSE" : "RECORD"));
        record.setTooltip(t.settings.follow ? (engaged ? "Disarm" : "Arm")
                                            : (engaged ? "Pause" : "Record"));
        follow.setEnabled(!engaged);
        freeRecord.setEnabled(!engaged);
        follow.setToggleState(t.settings.follow, dontSendNotification);
        freeRecord.setToggleState(!t.settings.follow, dontSendNotification);
        newRecording.setTooltip("Start a new tape with the current recording mode");
        const bool controlsVisible = !settingsOpen && !editorOpen;
        const bool canTrash = controlsVisible && !engaged && !t.selected.empty();
        trash.setVisible(canTrash);
        trash.setEnabled(canTrash && !(job.valid() && preparedSource == t.selected));
        wave.snapshots.clear();
        if (!label.hasKeyboardFocus(true) && t.settings.label.empty())
            label.setText(t.hostName.empty() ? "Track" : String(t.hostName), false);
        if (logicProject.available)
            t.hostProject = logicProject.name;
        if (!session.hasKeyboardFocus(true)) {
            auto shown = String(t.activeProjectName());
            if (shown.isEmpty() && !t.sessionLabelOverridden)
                shown = "Untitled Project";
            if (session.getText() != shown)
                session.setText(shown, false);
        }
        folderPath.setText(String(t.settings.root.string()), dontSendNotification);
        folderPath.setTooltip(String(t.settings.root.string()));
        maximumLength.setEnabled(!active);
        folder.setEnabled(!active);
        mark.setEnabled((t.recorder.capturing() && t.recorder.elapsed() > 0) ||
                        (!t.selected.empty() && wave.info.frames > 0));
        mark.setSpaceHint(canMarkWithSpace());
        play.setToggleState(t.preview.playing && !t.preview.paused, dontSendNotification);
        pause.setToggleState(t.preview.playing && t.preview.paused, dontSendNotification);
        loop.setToggleState(t.preview.loop, dontSendNotification);
        track.setText(t.hostName.empty() ? "Track" : String(t.hostName), dontSendNotification);
        if (t.selected != loaded) {
            loaded = t.selected;
            page = 0;
            wave.info = {};
            wave.view = {};
            wave.visibleMarks.clear();
            wave.overviewMarks.clear();
            overviewMarkerBytes = 0;
            refreshEdits = true;
            invalidate();
        }
        try {
            if (!loaded.empty()) {
                wave.info = inspect(loaded);
                std::error_code markerError;
                auto bytes = std::filesystem::file_size(loaded / "flags.idx", markerError);
                if (markerError) bytes = 0;
                const auto metadata = std::filesystem::last_write_time(loaded / "edits-v1.json", markerError);
                if (refreshEdits || bytes != overviewMarkerBytes || metadata != overviewMarkerMetadata) {
                    wave.overviewMarks = namedMarkers(loaded, 0, SIZE_MAX);
                    const auto [canUndo, canRedo] = markerHistory(loaded);
                    undo.setEnabled(canUndo);
                    redo.setEnabled(canRedo);
                    overviewMarkerBytes = bytes;
                    overviewMarkerMetadata = metadata;
                    refreshEdits = false;
                }
                if (page > 0 && page >= wave.overviewMarks.size())
                    page = wave.overviewMarks.empty() ? 0 : (wave.overviewMarks.size() - 1) / 64 * 64;
                const auto first = wave.overviewMarks.begin() + page;
                const auto last = first + std::min<size_t>(64, wave.overviewMarks.size() - page);
                wave.visibleMarks.assign(first, last);
                const bool hasPin = std::any_of(wave.visibleMarks.begin(), wave.visibleMarks.end(),
                                               [this](const Marker &marker) { return marker.frame == t.pin; });
                if (hasPin) {
                    const auto p = passage(loaded, t.pin, active && loaded == t.recorder.folder());
                    pending = p.pending;
                    t.range = p.cycle ? p.range : sketch::Range{t.pin, t.pin};
                }
                if (hasPin && !job.valid() && !wave.surface.isVisible()) {
                    message = "Flag at " + timelineTime(t.pin, wave.info.rate);
                    if (const auto captured = capturedAt(t.pin); captured.isNotEmpty())
                        message += String::fromUTF8("  ·  ") + captured;
                    if (t.range.end > t.range.first)
                        message += "  |  " + timelineTime(t.range.first, wave.info.rate) + " - " +
                                   timelineTime(t.range.end, wave.info.rate);
                }
            }
            if (!engaged && wave.info.frames > 0 && t.preview.position.load() < 0 && !t.preview.playing)
                t.preview.position = std::clamp<Frame>(t.playhead(), 0, wave.info.frames - 1);
            wave.refresh();
        } catch (const std::exception &e) {
            if (!active)
                message = String(e.what()) + "  |  Choose the recording folder in Settings, then select a Stored Recording";
        }
        const bool hasTape = !loaded.empty() && wave.info.frames > 0;
        const bool showPlayback = controlsVisible && !engaged;
        for (auto *c : std::initializer_list<Component *>{&first, &back, &play, &pause, &stop, &forward, &last,
                                                         &loop, &previousMark, &nextMark, &undo, &redo})
            c->setVisible(showPlayback);
        if (!hasTape) { undo.setEnabled(false); redo.setEnabled(false); }
        previousMark.setEnabled(!wave.overviewMarks.empty());
        nextMark.setEnabled(!wave.overviewMarks.empty());
        timecode.setButtonText("Default start " + originLabel(t.timecodeOrigin));
        timecode.setEnabled(!job.valid());
        auto rate = wave.info.rate;
        auto frames = active ? t.recorder.elapsed() : wave.info.frames;
        String counter = clockTime(frames, active ? t.settings.rate : rate);
        if (active && t.minutes > 0)
            counter += "/" + clockTime(std::max<Frame>(0, std::llround(t.minutes * 60 * t.settings.rate) - frames),
                                       t.settings.rate);
        const Frame clockFrame = frames > 0 ? frames - 1 : 0;
        String captured = frames > 0 ? capturedAt(clockFrame) : String();
        if (captured.isEmpty() && active && t.recorder.capturing() && frames > 0)
            captured = formatTimeOfDay(Time::getCurrentTime().toMilliseconds() / 1000.0);
        time.setReadout(counter, captured);
        const bool canMove = hasTape && !engaged;
        const bool canAudition = canMove && previewRatesMatch(t.getSampleRate(), wave.info.rate);
        String status = st == Status::error    ? String(t.recorder.error())
                        : t.preview.readFailed ? "Preview read failed"
                                               : message;
        if (status.isEmpty() && canMove && !canAudition)
            status = "Preview needs the project sample rate to match this recording.";
        detail.setText(status, dontSendNotification);
        for (auto *button : {&first, &back, &forward, &last})
            button->setEnabled(canMove);
        // Keep Play clickable whenever playback controls are shown. Rate checks run on click.
        play.setEnabled(showPlayback && hasTape);
        pause.setEnabled(t.preview.playing.load() && !t.preview.paused.load() && !t.recordingEngaged());
        loop.setEnabled(!t.recordingEngaged());
        stop.setEnabled(t.preview.playing.load() || t.preview.position.load() >= 0);
        if (wave.surface.isVisible() && (t.range.first != selectionAtStart.first ||
                                         t.range.end != selectionAtStart.end || t.pin != preparedPin))
            invalidate();
        const bool showSave = controlsVisible && t.range.end > t.range.first;
        save.setEnabled(showSave && !pending && !job.valid());
        if (save.isVisible() != showSave) {
            save.setVisible(showSave);
            resized();
        }
        const bool entitled = videoFeatureOn();
        const bool showVideoChrome = controlsVisible && entitled;
        if (videoButton.isVisible() != showVideoChrome)
            videoButton.setVisible(showVideoChrome);
        if (videoStatus.isVisible() != showVideoChrome)
            videoStatus.setVisible(showVideoChrome);
        bool showPicture = false;
        if (showVideoChrome) {
            const auto status = String(t.videoCapture.statusText());
            if (status != lastVideoStatusText) {
                lastVideoStatusText = status;
                videoStatus.setText(status, dontSendNotification);
            }
            const auto captureStatus = t.videoCapture.status();
            const bool capturing = captureStatus == VideoCaptureStatus::Recording ||
                                   captureStatus == VideoCaptureStatus::Finalizing;
            videoButton.setCapturing(capturing);
            videoButton.setTitle(capturing ? "Stop video capture" : "Start video capture");
            videoButton.setTooltip(capturing ? "Stop video capture" : "Start video capture");
            showPicture = capturing || tapeHasVideoPackage(t.selected);
        }
        if (videoPicture.isVisible() != showPicture) {
            videoPicture.setVisible(showPicture);
            resized();
        } else if (showPicture) {
            refreshVideoPicture();
        }
    }

  public:
    explicit Editor(Tape &p) : AudioProcessorEditor(p), t(p), wave(p), meter(p) {
        setLookAndFeel(&theme);
        theme.setWindowSize(960, 600);
        setWantsKeyboardFocus(true);
        setResizable(true, true);
        setResizeLimits(740, 480, 3840, 2160);
        show(wave, title, state, time, track, detail, record, mark, open, first, back,
             play, pause, stop, forward, last, loop, publisher, save, follow, freeRecord, newRecording, panicButton,
             settingsButton, videoButton, videoStatus, videoPicture, markersButton, projectCaption, trackCaption,
             label, session, meter, undo, redo, previousMark, nextMark, trash);
        videoPicture.setVisible(false);
        videoStatus.setJustificationType(Justification::centredLeft);
        videoStatus.setColour(Label::textColourId, muted);
        panicButton.setTooltip(String::fromUTF8("Panic — Stop & Reset"));
        panicButton.onClick = [this] {
            t.panic();
            message = "Ready";
            update();
        };
        videoButton.onClick = [this] { toggleVideoCapture(); };
        title.setText(sketch::brand::productName, dontSendNotification);
        mark.setColour(TextButton::buttonColourId, amber);
        mark.setColour(TextButton::textColourOffId, background);
        record.onClick = [this] {
            t.toggleRecording();
            invalidateVideoPackageCache();
            message.clear();
            update();
        };
        newRecording.onClick = [this] {
            t.newRecording();
            invalidateVideoPackageCache();
            message.clear();
            update();
        };
        trash.onClick = [this] {
            std::lock_guard lock(t.controls);
            if (t.recordingEngaged() || t.selected.empty())
                return;
            String description(t.selected.filename().string());
            try {
                const auto info = inspect(t.selected);
                description = String(info.project) + " / " + String(info.track) + " / " +
                              Time::fromISO8601(String(info.createdUTC)).formatted("%Y-%m-%d  %H:%M:%S");
            } catch (const std::exception &) {}
            requestDelete(t.selected, description);
        };
        newRecording.setTitle("New Recording");
        mark.onClick = [this] { markNow(); };
        undo.onClick = [this] { history(false); };
        redo.onClick = [this] { history(true); };
        previousMark.onClick = [this] { navigateMarker(false); };
        nextMark.onClick = [this] { navigateMarker(true); };
        follow.setClickingTogglesState(true);
        freeRecord.setClickingTogglesState(true);
        freeRecord.setTitle("Free recording mode");
        follow.setTitle("Recording mode");
        follow.setTooltip("Follow Transport records with Logic. Free Record captures independently.");
        follow.setToggleState(t.settings.follow, dontSendNotification);
        auto selectMode = [this](bool follows) {
            std::lock_guard lock(t.controls);
            if (t.recordingEngaged()) return;
            if (t.settings.follow != follows) {
                t.recorder.stop();
                t.settings.follow = follows;
            }
            update();
        };
        follow.onClick = [selectMode] { selectMode(true); };
        freeRecord.onClick = [selectMode] { selectMode(false); };
        label.setText(t.settings.label, false);
        session.setText(t.settings.sessionLabel, false);
        label.setTextToShowWhenEmpty("Track name", Colours::grey);
        session.setTextToShowWhenEmpty("Project name", Colours::grey);
        label.setTitle("Track name");
        session.setTitle("Project name");
        projectCaption.setText("Project name", dontSendNotification);
        trackCaption.setText("Track name", dontSendNotification);
        projectCaption.setJustificationType(Justification::bottomLeft);
        trackCaption.setJustificationType(Justification::bottomLeft);
        projectCaption.setColour(Label::textColourId, muted);
        trackCaption.setColour(Label::textColourId, muted);
        projectCaption.setBorderSize(BorderSize<int>(0, 4, 1, 4));
        trackCaption.setBorderSize(BorderSize<int>(0, 4, 1, 4));
        projectCaption.setInterceptsMouseClicks(false, false);
        trackCaption.setInterceptsMouseClicks(false, false);
        session.setTooltip("Project name for new recordings and WAV filenames. Starts as the Logic project name. "
                           "After you edit it, your text stays and Logic no longer replaces it. "
                           "Resuming keeps the current tape name.");
        label.setTooltip("Track name for new recordings. Starts as the Logic track name. "
                         "After you edit it, your text stays. Resuming keeps the current tape name.");
        label.onTextChange = [this] {
            std::lock_guard lock(t.controls);
            t.settings.label = label.getText().toStdString();
        };
        session.onTextChange = [this] {
            std::lock_guard lock(t.controls);
            t.settings.sessionLabel = session.getText().toStdString();
            t.sessionLabelOverridden = true;
        };
        maximumLength.setTitle("Maximum recording length in minutes");
        maximumLength.setInputRestrictions(6, "0123456789");
        auto commitLength = [this] {
            std::lock_guard lock(t.controls);
            const auto value = maximumLength.getText();
            if (!t.recorder.busy() && value.isNotEmpty() && value.containsOnly("0123456789"))
                t.minutes = std::min(value.getIntValue(), 100000);
            maximumLength.setText(String(t.minutes), false);
        };
        maximumLength.onReturnKey = commitLength;
        maximumLength.onFocusLost = commitLength;
        auto showStorageLimits = [this] {
            std::lock_guard lock(t.controls);
            storageLow.setText(gigabytes(t.settings.lowSpaceWarning), false);
            storageCritical.setText(gigabytes(t.settings.criticalSpaceWarning), false);
            storageReserve.setText(gigabytes(t.settings.reserve), false);
        };
        auto commitStorage = [this, showStorageLimits] {
            if (!hasFeature(Feature::StorageProtection))
                return;
            const auto warning = storageLow.getText().getDoubleValue();
            const auto critical = storageCritical.getText().getDoubleValue();
            const auto reserve = storageReserve.getText().getDoubleValue();
            if (!std::isfinite(warning) || !std::isfinite(critical) || !std::isfinite(reserve) || reserve < .0625 ||
                warning > 1024 || critical < reserve || warning < critical) {
                message = "Set the low warning at or above the critical warning, and the critical warning at or "
                          "above the reserve. The reserve must be at least 0.0625 GB.";
                showStorageLimits();
                update();
                return;
            }
            constexpr auto bytesPerGiB = 1ull << 30;
            {
                std::lock_guard lock(t.controls);
                t.settings.lowSpaceWarning = uint64_t(std::llround(warning * double(bytesPerGiB)));
                t.settings.criticalSpaceWarning = uint64_t(std::llround(critical * double(bytesPerGiB)));
                t.settings.reserve = uint64_t(std::llround(reserve * double(bytesPerGiB)));
            }
            showStorageLimits();
            t.updateHostDisplay();
        };
        for (auto *field : {&storageLow, &storageCritical, &storageReserve}) {
            field->setInputRestrictions(8, "0123456789.");
            field->onReturnKey = commitStorage;
            field->onFocusLost = commitStorage;
        }
        storageLow.setTitle("Low space warning in gigabytes of free space");
        storageCritical.setTitle("Critical space warning in gigabytes of free space");
        storageReserve.setTitle("Reserved free space in gigabytes");
        storageLow.setTooltip("Warn when free space on the recording disk falls below this many gigabytes.");
        storageCritical.setTooltip(
            "Show a stronger warning when free space falls below this many gigabytes. Keep it at or below the low warning.");
        storageReserve.setTooltip(
            "Stop recording when only this many gigabytes are left, so the disk is not filled.");
        showStorageLimits();
        addChildComponent(recordings);
        open.onClick = [this] {
            sketch::Path root, selected;
            {
                std::lock_guard lock(t.controls);
                root = t.settings.root;
                selected = t.selected;
            }
            recordings.open(root, selected, String(t.settings.projectId));
        };
        recordings.onProject = [this](const String &id, const String &name) {
            std::lock_guard lock(t.controls);
            t.settings.projectId = id.toStdString();
            if (name.isNotEmpty()) {
                t.settings.sessionLabel = name.toStdString();
                t.sessionLabelOverridden = true;
                session.setText(name, false);
            }
            message = "Project association saved for new recordings. Existing tapes keep their association.";
            t.updateHostDisplay();
        };
        recordings.onImages = [this] {
            sketch::Path selected;
            {
                std::lock_guard lock(t.controls);
                selected = t.selected;
            }
            if (selected.empty()) {
                message = "Select a recording before opening the editor.";
                return;
            }
            openWorkspaceEditor(selected);
        };
        recordings.onLibrary = [this] {
            String id;
            try {
                std::lock_guard lock(t.controls);
                if (!t.selected.empty()) id = String(inspect(t.selected).id);
            } catch (...) {}
            URL url = libraryURL(id, {}, {}, true);
            if (!url.launchInDefaultBrowser())
                message = "Open SketchTape Library.app once from Finder to register it, then try again.";
        };
        addChildComponent(workspaceComponent);
        workspaceComponent.setVisible(false);
        recordings.onSelect = [this](const sketch::Path &path) {
            std::lock_guard lock(t.controls);
            t.preview.stop();
            t.selected = path;
            t.range = {};
            t.pin = -1;
            message.clear();
            update();
        };
        recordings.onDelete = [this](const sketch::Path &path, const String &description) {
            requestDelete(path, description);
        };
        recordings.onSettings = [this] {
            returnToRecordings = true;
            settingsButton.onClick();
        };
        recordings.onFinder = [this] {
            std::lock_guard lock(t.controls);
            const File library(String(t.settings.root.string()));
            if (!library.isDirectory() || !library.startAsProcess()) {
                message = "Could not open recording folder. Check Settings > Recording folder.";
                detail.setText(message, dontSendNotification);
            }
        };
        timecode.setTitle("Logic timeline start timecode");
        timecode.setTooltip("Uses the recorded project timecode origin when the host provides it.\n"
                            "Otherwise, the default is 01:00:00. Click to match Logic's project "
                            "Synchronization settings.\nThis is the SMPTE time at timeline sample zero.");
        timecode.onClick = [this] {
            auto *dialog = new AlertWindow(
                "Logic timeline start",
                "Match the SMPTE time at Logic's timeline start in Project Settings > Synchronization. "
                "The standard is 01:00:00. Use hours:minutes:seconds, with optional decimal seconds. "
                "A recorded host value takes priority when available.",
                MessageBoxIconType::NoIcon);
            dialog->addTextEditor("origin", originLabel(t.timecodeOrigin), "Timecode");
            dialog->addButton("Apply", 1, KeyPress(KeyPress::returnKey));
            dialog->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
            dialog->enterModalState(
                true,
                ModalCallbackFunction::create(
                    [safe = Component::SafePointer<Editor>(this), dialog](int result) {
                        if (!safe || result != 1)
                            return;
                        auto text = dialog->getTextEditorContents("origin").trim();
                        auto parts = StringArray::fromTokens(text, ":", "");
                        bool valid = parts.size() == 3;
                        for (int i = 0; valid && i < parts.size(); ++i)
                            valid = parts[i].isNotEmpty() &&
                                    parts[i].containsOnly(i == 2 ? "0123456789." : "0123456789");
                        double hours = valid ? parts[0].getDoubleValue() : 0;
                        double minutes = valid ? parts[1].getDoubleValue() : 0;
                        double seconds = valid ? parts[2].getDoubleValue() : 0;
                        valid = valid && hours < 24 && minutes < 60 && seconds < 60 &&
                                parts[2].removeCharacters("0123456789").length() <= 1 &&
                                parts[2].containsAnyOf("0123456789");
                        if (!valid) {
                            safe->message = "Use a timecode such as 01:00:00 or 01:00:00.5";
                            return;
                        }
                        std::lock_guard lock(safe->t.controls);
                        safe->t.timecodeOrigin = hours * 3600 + minutes * 60 + seconds;
                        safe->invalidate();
                        safe->message = "Default Logic start " + originLabel(safe->t.timecodeOrigin);
                        safe->update();
                    }),
                true);
        };
        folder.onClick = [this] { pick(true); };

        wave.changed = [this] {
            invalidate();
            auto endpoint = [this](Frame frame) {
                auto text = timelineTime(frame, wave.info.rate);
                if (const auto captured = capturedAt(frame); captured.isNotEmpty())
                    text += String::fromUTF8("  ·  ") + captured;
                return text;
            };
            message = endpoint(t.range.first) + " - " + endpoint(t.range.end) + "  |  " +
                      timelineTime(t.range.end - t.range.first, wave.info.rate);
        };
        wave.seek = [this](Frame f) { cueTape(f); };
        wave.jump = [this](Frame frame) { jumpToMarker(frame); };
        wave.showSnapshot = [this](const String &id) {
            openImages(id);
            update();
        };
        wave.markerMenu = [this](const Marker &marker, Point<int> position) { showMarkerMenu(marker, position); };
        markersButton.onClick = [this] { showMarkers(); };
        first.onClick = [this] { returnToStart(); };
        first.setTooltip("Go to the start of the selection, or the start of the recording");
        last.onClick = [this] {
            const auto r = selection();
            seekTo(r.end > r.first ? r.end - 1 : r.first);
        };
        auto skip = [this](int direction) {
            const auto rate = wave.info.rate > 0 ? wave.info.rate : t.getSampleRate();
            if (rate <= 0)
                return;
            seekTo(t.playhead() + std::llround(direction * 5.0 * rate));
        };
        back.onClick = [skip] { skip(-1); };
        forward.onClick = [skip] { skip(1); };
        play.setTooltip("Play from the loop start when Loop Playback is on, or from the playhead when it is off.");
        play.onClick = [this] {
            if (t.preview.playing.load() && t.preview.paused.load() && !t.preview.readFailed.load()) {
                t.preview.paused = false;
                update();
                repaint();
                return;
            }
            startPlayheadPlayback(false);
        };
        pause.onClick = [this] {
            if (t.preview.playing)
                t.preview.paused = !t.preview.paused;
            update();
            repaint();
        };
        stop.onClick = [this] {
            std::lock_guard lock(t.controls);
            const auto head = t.playhead();
            t.preview.stop();
            t.preview.position = head;
            update();
            repaint();
        };
        loop.onClick = [this] {
            t.preview.loop = loop.getToggleState();
            if (t.preview.playing)
                startPlayheadPlayback(t.preview.paused.load());
        };
        publisher.setText(String(sketch::brand::publisherName).toUpperCase(), dontSendNotification);
        publisher.setColour(Label::textColourId, mint);
        auto exportName = [this] {
            auto r = selection();
            return filePrefix(wave.info.project.empty() ? t.activeProjectName() : wave.info.project,
                              wave.info.track) +
                   "_" + std::to_string(r.first) + "-" + std::to_string(r.end);
        };
        wave.armExport = [this, exportName] {
            prepare(t.selected / "Exports" / (exportName() + "_" + uuid().substr(0, 8) + ".wav"), false);
        };
        save.onClick = [this] {
            sketch::Path source;
            sketch::Range range;
            double rate = 0;
            String trackName;
            String existingTags;
            {
                std::lock_guard lock(t.controls);
                source = t.selected;
                range = t.range;
                rate = wave.info.rate > 0 ? wave.info.rate : t.settings.rate;
                trackName = wave.info.track.empty() ? String(t.settings.label) : String(wave.info.track);
            }
            if (source.empty() || range.end <= range.first)
                return;
            try {
                existingTags = String(recordingAnnotations(source).tags);
            } catch (const std::exception &) {
            }
            if (trackName.isEmpty())
                trackName = "Selection";
            const auto suggested = trackName + " " + timelineTime(range.first, rate) + " - " +
                                   timelineTime(range.end, rate);
            saveDialog = std::make_unique<AlertWindow>(
                "Save Selection",
                "Save this highlighted passage in the Sketch Tape library. The audio is stored with the recording, "
                "and you can return to the tape from the library list.",
                MessageBoxIconType::NoIcon);
            auto &dialog = *saveDialog;
            addChildComponent(dialog);
            dialog.addTextEditor("title", suggested, "Title");
            dialog.addTextEditor("notes", {}, "Notes");
            dialog.addTextEditor("tags", existingTags, "Tags, separated by commas");
            if (auto *notesEditor = dialog.getTextEditor("notes")) {
                notesEditor->setMultiLine(true, true);
                notesEditor->setReturnKeyStartsNewLine(true);
            }
            dialog.addButton("Save", 1, KeyPress(KeyPress::returnKey));
            dialog.addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
            dialog.setCentrePosition(getLocalBounds().getCentre());
            dialog.enterModalState(false, ModalCallbackFunction::create(
                [safe = Component::SafePointer<Editor>(this)](int result) {
                    if (!safe)
                        return;
                    auto dismissed = std::move(safe->saveDialog);
                    if (result != 1 || dismissed == nullptr)
                        return;
                    safe->commitSelectionSave(dismissed->getTextEditorContents("title"),
                                              dismissed->getTextEditorContents("notes"),
                                              dismissed->getTextEditorContents("tags"));
                }));
            dialog.getTextEditor("title")->grabKeyboardFocus();
        };
        for (auto *field : {&label, &session, &maximumLength, &storageLow, &storageCritical, &storageReserve}) {
            field->setColour(TextEditor::backgroundColourId, panel);
            field->setColour(TextEditor::outlineColourId, Colour(0xff435256));
        }
        addChildComponent(settingsPage);
        for (Component *c : std::initializer_list<Component *>{
                 &settingsTitle, &originTitle, &originHelp, &folderTitle, &folderPath, &folder, &timecode,
                 &storageTitle, &storageHelp, &storageStatus, &storageLow, &storageLowCaption, &storageCritical,
                 &storageCriticalCaption, &storageReserve, &storageReserveCaption, &storageUnavailable, &lengthTitle,
                 &lengthHelp, &maximumLength, &triggersTitle, &markerSpace, &markerHotkey, &clearHotkey, &markerMidi,
                 &dontAskDelete, &videoSettingsTitle, &videoEnable, &videoEnableHelp,
                 &videoSourceCaption, &videoSource,
                 &videoRateCaption, &videoResolutionCaption, &videoRate, &videoResolution, &videoCameraCaption,
                 &videoCamera, &videoSelectArea, &licenseTitle, &editionLabel,
                 &licenseKey, &activateLicense, &deactivateLicense, &revalidateLicense, &purchasePro, &supportLink,
                 &licenseStatus, &checkUpdates, &updateStatus, &editionOverride})
            settingsPage.content.addAndMakeVisible(c);
        settingsTitle.setText("Settings", dontSendNotification);
        videoSettingsTitle.setText("Video Capture", dontSendNotification);
        videoEnableHelp.setText("Start and stop with audio recording", dontSendNotification);
        videoEnableHelp.setColour(Label::textColourId, muted);
        videoSourceCaption.setText("Capture source", dontSendNotification);
        videoRateCaption.setText("Frame rate", dontSendNotification);
        videoResolutionCaption.setText("Resolution", dontSendNotification);
        videoCameraCaption.setText("Camera", dontSendNotification);
        for (auto *caption : {&videoSourceCaption, &videoRateCaption, &videoResolutionCaption, &videoCameraCaption})
            caption->setColour(Label::textColourId, muted);
        videoSource.addItem("Selected screen area", 1);
        videoSource.addItem("Camera", 2);
        videoSource.addItem("Screen and camera", 3);
        for (int fps : {1, 2, 5, 10, 15, 30})
            videoRate.addItem(String(fps) + " fps", fps);
        videoResolution.addItem("480p", 480);
        videoResolution.addItem("720p", 720);
        videoResolution.addItem("1080p", 1080);
        videoResolution.addItem("Original", 1);
        auto refreshVideoSettings = [this] {
            commitVideoSettings();
            syncSettingsVideoControls();
            resized();
        };
        videoEnable.onClick = refreshVideoSettings;
        videoSource.onChange = refreshVideoSettings;
        videoRate.onChange = [this] { commitVideoSettings(); };
        videoResolution.onChange = [this] { commitVideoSettings(); };
        videoCamera.onChange = [this] { commitVideoSettings(); };
        videoSelectArea.onClick = [this] {
            t.videoCapture.setSetup(t.videoSetup);
            videoSelectArea.setEnabled(false);
            t.videoCapture.beginSelectCaptureArea([safe = Component::SafePointer<Editor>(this)](bool accepted) {
                MessageManager::callAsync([safe, accepted] {
                    if (!safe)
                        return;
                    safe->videoSelectArea.setEnabled(true);
                    if (accepted) {
                        std::lock_guard lock(safe->t.controls);
                        safe->t.videoSetup = safe->t.videoCapture.setup();
                        safe->t.captureDisplay = safe->t.videoSetup.displayId;
                    }
                });
            });
        };
        licenseTitle.setText("License", dontSendNotification);
        licenseKey.setTextToShowWhenEmpty("License key", Colours::grey);
        licenseKey.setColour(TextEditor::backgroundColourId, panel);
        licenseKey.setColour(TextEditor::outlineColourId, Colour(0xff435256));
        editionOverride.addItem("Development: all features", 1);
        editionOverride.addItem("Simulate Free", 2);
        editionOverride.addItem("Simulate Pro", 3);
#if !defined(SKETCHTAPE_DEVELOPMENT)
        editionOverride.setVisible(false);
#endif
        auto refreshLicenseUi = [this] {
            LicenseManager::shared().reload();
            editionLabel.setText(String(FeatureManager::shared().productNameForEdition()), dontSendNotification);
            licenseStatus.setText(String(LicenseManager::shared().statusMessage()), dontSendNotification);
            const auto config = LicenseManager::shared().getConfig();
            purchasePro.setVisible(!config.proProductUrl.empty());
            supportLink.setVisible(!config.supportUrl.empty());
            const auto record = LicenseManager::shared().getRecord();
            licenseKey.setText(String(record.key), false);
#if defined(SKETCHTAPE_DEVELOPMENT)
            const auto o = FeatureManager::shared().getOverride();
            editionOverride.setSelectedId(o == EditionOverride::Free ? 2 : o == EditionOverride::Pro ? 3 : 1,
                                          dontSendNotification);
#endif
        };
        activateLicense.onClick = [this, refreshLicenseUi] {
            auto result = LicenseManager::shared().activate(licenseKey.getText().toStdString());
            message = String(result.message);
            refreshLicenseUi();
            update();
        };
        deactivateLicense.onClick = [this, refreshLicenseUi] {
            LicenseManager::shared().deactivate();
            message = String(LicenseManager::shared().statusMessage());
            refreshLicenseUi();
            update();
        };
        revalidateLicense.onClick = [this, refreshLicenseUi] {
            auto result = LicenseManager::shared().revalidate();
            message = String(result.message);
            refreshLicenseUi();
            update();
        };
        purchasePro.onClick = [] {
            const auto url = LicenseManager::shared().getConfig().proProductUrl;
            if (!url.empty())
                URL(String(url)).launchInDefaultBrowser();
        };
        supportLink.onClick = [] {
            const auto url = LicenseManager::shared().getConfig().supportUrl;
            if (!url.empty())
                URL(String(url)).launchInDefaultBrowser();
        };
        checkUpdates.onClick = [this] {
            const auto url = LicenseManager::shared().getConfig().updateManifestUrl;
            if (url.empty()) {
                updateStatus.setText("Update checking is not configured.", dontSendNotification);
                return;
            }
            updateStatus.setText("Checking for updates…", dontSendNotification);
            std::thread([safe = SafePointer<Editor>(this), url] {
                std::string error;
                std::ostringstream cmd;
                cmd << "/usr/bin/curl -sS '" << url << "' 2>/dev/null";
                FILE *pipe = popen(cmd.str().c_str(), "r");
                std::string body;
                if (pipe) {
                    char buffer[4096];
                    while (true) {
                        const auto n = fread(buffer, 1, sizeof(buffer), pipe);
                        if (n == 0)
                            break;
                        body.append(buffer, n);
                    }
                    pclose(pipe);
                } else {
                    error = "Could not reach the update service.";
                }
                MessageManager::callAsync([safe, body, error] {
                    if (!safe)
                        return;
                    if (!error.empty() || body.empty()) {
                        safe->updateStatus.setText(error.empty() ? "Update check failed." : String(error),
                                                   dontSendNotification);
                        return;
                    }
                    auto result = evaluateUpdate(sketch::brand::version, body);
                    safe->updateStatus.setText(String(result.message), dontSendNotification);
                    if (result.updateAvailable && !result.manifest.downloadUrl.empty()) {
                        safe->message = String(result.message);
                        URL(String(result.manifest.downloadUrl));
                    }
                });
            }).detach();
        };
        editionOverride.onChange = [this, refreshLicenseUi] {
#if defined(SKETCHTAPE_DEVELOPMENT)
            const int id = editionOverride.getSelectedId();
            FeatureManager::shared().setOverride(id == 2   ? EditionOverride::Free
                                                 : id == 3 ? EditionOverride::Pro
                                                           : EditionOverride::None);
            refreshLicenseUi();
            update();
#endif
        };
        refreshLicenseUi();
        {
            const auto url = LicenseManager::shared().getConfig().updateManifestUrl;
            if (!url.empty()) {
                const auto stampPath =
                    File::getSpecialLocation(File::userApplicationDataDirectory)
                        .getChildFile("Sketch Tape")
                        .getChildFile("last-update-check.txt");
                const auto now = Time::getCurrentTime().toMilliseconds();
                const auto previous = stampPath.existsAsFile() ? stampPath.loadFileAsString().getLargeIntValue() : 0;
                if (now - previous > 24 * 60 * 60 * 1000) {
                    stampPath.getParentDirectory().createDirectory();
                    stampPath.replaceWithText(String(now));
                    std::thread([safe = SafePointer<Editor>(this), url] {
                        std::ostringstream cmd;
                        cmd << "/usr/bin/curl -sS --max-time 8 '" << url << "' 2>/dev/null";
                        FILE *pipe = popen(cmd.str().c_str(), "r");
                        std::string body;
                        if (pipe) {
                            char buffer[4096];
                            while (true) {
                                const auto n = fread(buffer, 1, sizeof(buffer), pipe);
                                if (n == 0)
                                    break;
                                body.append(buffer, n);
                            }
                            pclose(pipe);
                        }
                        if (body.empty())
                            return;
                        MessageManager::callAsync([safe, body] {
                            if (!safe)
                                return;
                            auto result = evaluateUpdate(sketch::brand::version, body);
                            if (result.updateAvailable)
                                safe->updateStatus.setText(String(result.message), dontSendNotification);
                        });
                    }).detach();
                }
            }
        }
        originTitle.setText("Default start timecode", dontSendNotification);
        originHelp.setText("Match Logic's project start. Recorded host timecode takes priority for export.", dontSendNotification);
        originHelp.setColour(Label::textColourId, muted);
        folderTitle.setText("Recording folder", dontSendNotification);
        folderPath.setColour(Label::textColourId, muted);
        folderPath.setTooltip(String(t.settings.root.string()));
        folder.setButtonText("Choose Folder...");
        storageTitle.setText("Storage", dontSendNotification);
        storageHelp.setText(
            "Space used by this tape, this project, and the library, plus free space on the recording disk. "
            "The limits are gigabytes of free space. The low warning must stay at or above the critical warning, "
            "and the critical warning must stay at or above the reserve.",
            dontSendNotification);
        storageHelp.setColour(Label::textColourId, muted);
        storageHelp.setJustificationType(Justification::topLeft);
        storageStatus.setJustificationType(Justification::topLeft);
        storageLowCaption.setText(String::fromUTF8("GB free \xe2\x80\x94 warn that the recording disk is getting low"),
                                  dontSendNotification);
        storageCriticalCaption.setText(
            String::fromUTF8("GB free \xe2\x80\x94 warn that the recording disk is almost full"), dontSendNotification);
        storageReserveCaption.setText(
            String::fromUTF8("GB free \xe2\x80\x94 stop recording and leave the disk this much room"),
            dontSendNotification);
        storageUnavailable.setText("Storage protection is not available in this edition.", dontSendNotification);
        for (auto *caption : {&storageLowCaption, &storageCriticalCaption, &storageReserveCaption, &storageUnavailable})
            caption->setColour(Label::textColourId, muted);
        lengthTitle.setText("Maximum recording length", dontSendNotification);
        lengthHelp.setText("Whole minutes (0 for unlimited)", dontSendNotification);
        lengthHelp.setColour(Label::textColourId, muted);
        triggersTitle.setText("Marker triggers", dontSendNotification);
        markerSpace.setTooltip("Use Space during plug-in preview while Logic is stopped");
        markerSpace.onClick = [this] {
            std::lock_guard lock(t.controls);
            t.markerSpace = markerSpace.getToggleState();
        };
        dontAskDelete.onClick = [this] {
            if (!saveDeletePreference(dontAskDelete.getToggleState())) {
                dontAskDelete.setToggleState(!dontAskDelete.getToggleState(), dontSendNotification);
                dontAskDelete.setTooltip(message);
            } else {
                dontAskDelete.setTooltip("Applies to the tape and Stored Recordings.");
            }
        };
        dontAskDelete.setTooltip("Applies to the tape and Stored Recordings.");
        markerHotkey.setTooltip("Assign a marker shortcut for when SketchTape has keyboard focus");
        markerHotkey.onClick = [this] {
            {
                std::lock_guard lock(t.controls);
                learningHotkey = true;
            }
            markerHotkey.grabKeyboardFocus();
            updateHotkeyButton();
            beginHotkeyCapture();
        };
        markerHotkey.onKey = [this](const KeyPress &key) {
            if (hotkeyCaptureQueued)
                return true;
            return acceptHotkey(key);
        };
        markerHotkey.onLearningFocusLost = [this] {
            if (hotkeyCaptureQueued || !learningHotkey)
                return;
            learningHotkey = false;
            stopHotkeyCapture();
            updateHotkeyButton();
        };
        clearHotkey.onClick = [this] {
            std::lock_guard lock(t.controls);
            t.markerHotkey = {};
            learningHotkey = false;
            stopHotkeyCapture();
            updateHotkeyButton();
        };
        markerMidi.setTitle("MIDI input for markers");
        markerMidi.setTooltip("Any key on the selected MIDI input places a marker. Select MIDI: Off to disable.");
        markerMidi.onChange = [this] {
            const int id = markerMidi.getSelectedId();
            if (id == 1)
                t.setMarkerMidiDevice({});
            else if (isPositiveAndBelow(id - 2, midiDevices.size()))
                t.setMarkerMidiDevice(midiDevices[id - 2].identifier);
        };
        settingsButton.onClick = [this, commitLength, commitStorage, showStorageLimits] {
            if (settingsOpen) {
                commitLength();
                commitStorage();
                commitVideoSettings();
                learningHotkey = false;
                stopHotkeyCapture();
                updateHotkeyButton();
            } else {
                std::lock_guard lock(t.controls);
                maximumLength.setText(String(t.minutes), false);
                showStorageLimits();
                markerSpace.setToggleState(t.markerSpace, dontSendNotification);
                dontAskDelete.setToggleState(PropertiesFile(recordingPreferences()).getBoolValue(skipDeleteConfirmation),
                                             dontSendNotification);
                updateHotkeyButton();
                refreshMidiDevices();
                editionLabel.setText(String(FeatureManager::shared().productNameForEdition()),
                                     dontSendNotification);
                licenseStatus.setText(String(LicenseManager::shared().statusMessage()),
                                      dontSendNotification);
                syncSettingsVideoControls();
            }
            if (editorOpen)
                closeWorkspaceEditor();
            settingsOpen = !settingsOpen;
            for (auto *c : getChildren())
                if (c != &title && c != &publisher && c != &settingsButton && c != &panicButton &&
                    c != &settingsPage && c != &recordings && c != &workspaceComponent)
                    c->setVisible(!settingsOpen);
            settingsPage.setVisible(settingsOpen);
            workspaceComponent.setVisible(false);
            settingsButton.setButtonText(settingsOpen ? (returnToRecordings ? "Back to Recordings" : "Back to Tape")
                                                      : "Settings");
            update();
            resized();
            if (!settingsOpen && std::exchange(returnToRecordings, false))
                open.onClick();
        };
        track.setColour(Label::textColourId, muted);
        detail.setColour(Label::textColourId, muted);
        setSize(960, 600);
        update();
        startTimerHz(5);
    }
    ~Editor() override {
        learningHotkey = false;
        markerHotkey.learning = false;
        markerHotkey.onKey = nullptr;
        markerHotkey.onLearningFocusLost = nullptr;
        stopHotkeyCapture();
        if (workspace) {
            sketch_workspace_set_close_handler(workspace, nullptr, nullptr);
            sketch_workspace_set_action_handler(workspace, nullptr, nullptr);
            workspaceComponent.setView(nullptr);
            sketch_workspace_destroy(workspace);
            workspace = nullptr;
        }
        setLookAndFeel(nullptr);
    }
    bool keyPressed(const KeyPress &k) override {
        std::lock_guard lock(t.controls);
        if (editorOpen)
            return false;
        if (learningHotkey && (markerHotkey.hasKeyboardFocus(true) || hotkeyCaptureQueued))
            return acceptHotkey(k);
        if (hasKeyboardFocus(true) && !settingsOpen && !t.recordingEngaged() && !getCurrentlyModalComponent() &&
            !dynamic_cast<TextEditor *>(getCurrentlyFocusedComponent()) &&
            (k.isKeyCode('z') || k.isKeyCode('Z')) && k.getModifiers().isCommandDown() &&
            !k.getModifiers().isAltDown() && !k.getModifiers().isCtrlDown())
            return history(k.getModifiers().isShiftDown());
        const bool space = k.isKeyCode(KeyPress::spaceKey) && !k.getModifiers().isAnyModifierKeyDown();
        if (!(space ? canMarkWithSpace() : canUseMarkerKeys() && k == t.markerHotkey))
            return false;
        if (heldMarkerKey != k.getKeyCode()) {
            heldMarkerKey = k.getKeyCode();
            markNow();
        }
        return true;
    }
    bool keyStateChanged(bool) override {
        if (!KeyPress::isKeyCurrentlyDown(heldMarkerKey))
            heldMarkerKey = 0;
        return false;
    }
    void focusGained(FocusChangeType) override { update(); }
    void focusLost(FocusChangeType) override { update(); }
    void focusOfChildComponentChanged(FocusChangeType) override { update(); }
    void paint(Graphics &g) override {
        g.fillAll(background);
        if (!settingsOpen && !editorOpen && follow.getHeight() > 0 && mark.getHeight() > 0) {
            auto band = follow.getBounds().getUnion(mark.getBounds());
            band = band.expanded(roundToInt(getWidth() * 0.006f), roundToInt(getHeight() * 0.006f));
            g.setColour(panel);
            g.fillRoundedRectangle(band.toFloat(), band.getHeight() * 0.08f);
        }
    }
    void resized() override {
        theme.setWindowSize(getWidth(), getHeight());
        const float padX = getWidth() * 0.016f;
        const float padY = getHeight() * 0.014f;
        const float gap = getHeight() * 0.008f;
        const float cellGap = getWidth() * 0.006f;
        auto area = getLocalBounds().toFloat().reduced(padX, padY);
        if (editorOpen) {
            const auto headerBottom = title.getBottom() > 0 ? title.getBottom() + roundToInt(gap) : roundToInt(getHeight() * 0.08f);
            workspaceComponent.setBounds(roundToInt(padX), headerBottom,
                                         roundToInt(getWidth() - padX * 2.f),
                                         std::max(1, roundToInt(getHeight() - headerBottom - padY)));
        }
        auto cell = [&](Component &c, float weight) {
            return FlexItem(c).withFlex(weight).withMargin(FlexItem::Margin(0, cellGap, 0, 0));
        };
        auto band = [&](FlexBox &row, float weight) {
            return FlexItem(0.f, 0.f, row).withFlex(weight).withMargin(FlexItem::Margin(0, 0, gap, 0));
        };
        const bool picture = videoPicture.isVisible();
        const float headerFlex = 1.45f, identityFlex = 1.9f, recordFlex = 1.15f, markFlex = 1.3f;
        const float waveFlex = picture ? 6.f : 8.f, pictureFlex = picture ? 4.5f : 0.f;
        const float weightSum = headerFlex + identityFlex + recordFlex + markFlex + waveFlex + pictureFlex + 3.f;
        const int bands = picture ? 9 : 8;
        const float freeH = std::max(1.f, area.getHeight() - gap * float(bands - 1));
        const float identityH = freeH * (identityFlex / weightSum);
        const float captionH = std::clamp(identityH * 0.34f, 14.f, 26.f);
        const float fieldH = std::max(18.f, identityH - captionH - gap * 0.25f);
        FlexBox header, identity, projectColumn, trackColumn, recordRow, markRow, markerRow, transportRow, actionRow,
            column;
        header.flexDirection = identity.flexDirection = recordRow.flexDirection = markRow.flexDirection =
            markerRow.flexDirection = transportRow.flexDirection = actionRow.flexDirection = FlexBox::Direction::row;
        projectColumn.flexDirection = trackColumn.flexDirection = FlexBox::Direction::column;
        header.alignItems = identity.alignItems = recordRow.alignItems = markRow.alignItems = markerRow.alignItems =
            transportRow.alignItems = actionRow.alignItems = projectColumn.alignItems = trackColumn.alignItems =
                FlexBox::AlignItems::stretch;
        column.flexDirection = FlexBox::Direction::column;
        column.alignItems = FlexBox::AlignItems::stretch;
        const float square = getHeight() * 0.052f;
        header.items.add(cell(title, 1.6f));
        header.items.add(cell(publisher, 1.f));
        header.items.add(cell(track, 1.1f));
        header.items.add(cell(time, 2.2f));
        header.items.add(FlexItem(panicButton).withWidth(square).withMinWidth(square).withFlex(0.f, 0.f, square)
                             .withMargin(FlexItem::Margin(0, cellGap, 0, 0)));
        if (videoButton.isVisible()) {
            header.items.add(FlexItem(videoButton).withWidth(square).withMinWidth(square).withFlex(0.f, 0.f, square)
                                 .withMargin(FlexItem::Margin(0, cellGap, 0, 0)));
        }
        header.items.add(cell(settingsButton, 1.2f));
        auto captionItem = [&](Component &c) {
            return FlexItem(c).withHeight(captionH).withMargin(FlexItem::Margin(0, 0, gap * 0.2f, 0));
        };
        projectColumn.items.add(captionItem(projectCaption));
        projectColumn.items.add(FlexItem(session).withFlex(1.f));
        trackColumn.items.add(captionItem(trackCaption));
        trackColumn.items.add(FlexItem(label).withFlex(1.f));
        auto labeled = [&](FlexBox &stack, float weight) {
            return FlexItem(0.f, 0.f, stack).withFlex(weight).withMargin(FlexItem::Margin(0, cellGap, 0, 0));
        };
        auto fieldAligned = [&](Component &c, float weight) {
            return FlexItem(c).withFlex(weight).withHeight(fieldH).withAlignSelf(FlexItem::AlignSelf::flexEnd)
                .withMargin(FlexItem::Margin(0, cellGap, 0, 0));
        };
        identity.items.add(labeled(projectColumn, 1.4f));
        identity.items.add(labeled(trackColumn, 1.5f));
        identity.items.add(fieldAligned(open, 1.45f));
        identity.items.add(fieldAligned(state, 2.1f));
        recordRow.items.add(cell(follow, 1.4f));
        recordRow.items.add(cell(freeRecord, 1.05f));
        recordRow.items.add(cell(record, 1.25f));
        recordRow.items.add(cell(newRecording, 1.25f));
        recordRow.items.add(FlexItem(meter).withWidth(getHeight() * 0.03f).withFlex(0.f, 0.f, getHeight() * 0.03f)
                                .withMargin(FlexItem::Margin(0, cellGap, 0, 0)));
        if (videoStatus.isVisible())
            recordRow.items.add(cell(videoStatus, 1.4f));
        recordRow.items.add(FlexItem().withFlex(1.f));
        markRow.items.add(FlexItem().withFlex(1.f));
        markRow.items.add(cell(mark, 1.2f));
        markRow.items.add(FlexItem().withFlex(1.f));
        markerRow.items.add(cell(markersButton, 1.5f));
        markerRow.items.add(cell(previousMark, 1.3f));
        markerRow.items.add(cell(nextMark, 1.f));
        markerRow.items.add(FlexItem().withFlex(4.f));
        for (auto *button : {&first, &back, &forward, &last, &stop, &play, &pause})
            transportRow.items.add(cell(*button, 1.f));
        transportRow.items.add(cell(loop, 3.4f));
        transportRow.items.add(cell(undo, 2.1f));
        transportRow.items.add(cell(redo, 2.1f));
        transportRow.items.add(cell(trash, 1.1f));
        if (save.isVisible())
            actionRow.items.add(cell(save, 1.3f));
        actionRow.items.add(cell(detail, 3.f));
        column.items.add(band(header, headerFlex));
        column.items.add(band(identity, identityFlex));
        column.items.add(band(recordRow, recordFlex));
        if (picture)
            column.items.add(FlexItem(videoPicture).withFlex(pictureFlex).withMargin(FlexItem::Margin(0, 0, gap, 0)));
        column.items.add(band(markRow, markFlex));
        column.items.add(FlexItem(wave).withFlex(waveFlex).withMargin(FlexItem::Margin(0, 0, gap, 0)));
        column.items.add(band(markerRow, 1.f));
        column.items.add(band(transportRow, 1.f));
        column.items.add(band(actionRow, 1.f));
        column.performLayout(area);
        const auto headerBottom = column.items[0].currentBounds.getBottom();
        settingsPage.setBounds(roundToInt(padX), roundToInt(headerBottom), roundToInt(getWidth() - padX * 2.f),
                               std::max(1, roundToInt(getHeight() - headerBottom - padY)));
        recordings.setBounds(getLocalBounds().reduced(roundToInt(getWidth() * 0.06f), roundToInt(getHeight() * 0.08f)));
        const float rowH = getHeight() * 0.046f;
        const float pageGap = getHeight() * 0.01f;
        const float pagePad = getWidth() * 0.012f;
        const bool protectStorage = hasFeature(Feature::StorageProtection);
        storageUnavailable.setVisible(!protectStorage);
        for (auto *field : {&storageLow, &storageCritical, &storageReserve})
            field->setVisible(protectStorage);
        for (auto *caption : {&storageLowCaption, &storageCriticalCaption, &storageReserveCaption})
            caption->setVisible(protectStorage);
        FlexBox page, timecodeRow, folderRow, lowRow, criticalRow, reserveRow, lengthRow, triggerRow, licenseRow, linkRow;
        page.flexDirection = FlexBox::Direction::column;
        page.alignItems = FlexBox::AlignItems::stretch;
        page.justifyContent = FlexBox::JustifyContent::flexStart;
        for (auto *row : {&timecodeRow, &folderRow, &lowRow, &criticalRow, &reserveRow, &lengthRow, &triggerRow,
                          &licenseRow, &linkRow}) {
            row->flexDirection = FlexBox::Direction::row;
            row->alignItems = FlexBox::AlignItems::stretch;
        }
        auto stack = [&](Component &c, float lines) {
            page.items.add(FlexItem(c).withFlex(0.f, 0.f, rowH * lines).withMargin(FlexItem::Margin(0, 0, pageGap, 0)));
        };
        auto stackRow = [&](FlexBox &row, float lines) {
            page.items.add(FlexItem(0.f, 0.f, row).withFlex(0.f, 0.f, rowH * lines).withMargin(FlexItem::Margin(0, 0, pageGap, 0)));
        };
        stack(settingsTitle, 1.3f);
        stack(originTitle, 0.9f);
        stack(originHelp, 2.f);
        timecodeRow.items.add(cell(timecode, 0.f).withFlex(0.f, 0.f, getWidth() * 0.28f));
        timecodeRow.items.add(FlexItem().withFlex(1.f));
        stackRow(timecodeRow, 1.f);
        stack(folderTitle, 0.9f);
        stack(folderPath, 1.8f);
        folderRow.items.add(cell(folder, 0.f).withFlex(0.f, 0.f, getWidth() * 0.2f));
        folderRow.items.add(FlexItem().withFlex(1.f));
        stackRow(folderRow, 1.f);
        stack(storageTitle, 0.9f);
        stack(storageHelp, 3.8f);
        stack(storageStatus, 4.2f);
        if (protectStorage) {
            lowRow.items.add(cell(storageLow, 0.f).withFlex(0.f, 0.f, getWidth() * 0.1f));
            lowRow.items.add(cell(storageLowCaption, 1.f));
            criticalRow.items.add(cell(storageCritical, 0.f).withFlex(0.f, 0.f, getWidth() * 0.1f));
            criticalRow.items.add(cell(storageCriticalCaption, 1.f));
            reserveRow.items.add(cell(storageReserve, 0.f).withFlex(0.f, 0.f, getWidth() * 0.1f));
            reserveRow.items.add(cell(storageReserveCaption, 1.f));
            stackRow(lowRow, 1.6f);
            stackRow(criticalRow, 1.6f);
            stackRow(reserveRow, 1.6f);
        } else {
            stack(storageUnavailable, 0.9f);
        }
        stack(lengthTitle, 0.9f);
        lengthRow.items.add(cell(maximumLength, 0.f).withFlex(0.f, 0.f, getWidth() * 0.12f));
        lengthRow.items.add(cell(lengthHelp, 1.f));
        stackRow(lengthRow, 1.f);
        stack(dontAskDelete, 1.f);
        stack(triggersTitle, 0.9f);
        triggerRow.items.add(cell(markerSpace, 1.5f));
        triggerRow.items.add(cell(markerHotkey, 1.5f));
        triggerRow.items.add(cell(clearHotkey, 0.7f));
        triggerRow.items.add(cell(markerMidi, 2.2f));
        stackRow(triggerRow, 1.f);
        if (videoFeatureOn()) {
            FlexBox videoQuality, videoQualityLabels;
            videoQuality.flexDirection = videoQualityLabels.flexDirection = FlexBox::Direction::row;
            videoQuality.alignItems = videoQualityLabels.alignItems = FlexBox::AlignItems::stretch;
            stack(videoSettingsTitle, 0.9f);
            stack(videoEnable, 1.f);
            stack(videoEnableHelp, 0.8f);
            if (videoSource.isVisible()) {
                stack(videoSourceCaption, 0.7f);
                stack(videoSource, 1.f);
                if (videoSelectArea.isVisible())
                    stack(videoSelectArea, 1.f);
                if (videoCamera.isVisible()) {
                    stack(videoCameraCaption, 0.7f);
                    stack(videoCamera, 1.f);
                }
                videoQualityLabels.items.add(cell(videoRateCaption, 1.f));
                videoQualityLabels.items.add(cell(videoResolutionCaption, 1.f));
                stackRow(videoQualityLabels, 0.7f);
                videoQuality.items.add(cell(videoRate, 1.f));
                videoQuality.items.add(cell(videoResolution, 1.f));
                stackRow(videoQuality, 1.f);
            }
        }
        stack(licenseTitle, 0.9f);
        stack(editionLabel, 0.7f);
        licenseRow.items.add(cell(licenseKey, 2.2f));
        licenseRow.items.add(cell(activateLicense, 1.f));
        licenseRow.items.add(cell(deactivateLicense, 1.1f));
        licenseRow.items.add(cell(revalidateLicense, 1.1f));
        stackRow(licenseRow, 1.f);
        linkRow.items.add(cell(purchasePro, 1.1f));
        linkRow.items.add(cell(supportLink, 0.9f));
        linkRow.items.add(cell(checkUpdates, 1.4f));
        linkRow.items.add(cell(editionOverride, 1.8f));
        stackRow(linkRow, 1.f);
        stack(licenseStatus, 1.8f);
        stack(updateStatus, 1.8f);
        const float contentWidth = std::max(1.f, float(settingsPage.getWidth()) - getWidth() * 0.02f);
        page.performLayout(Rectangle<float>(pagePad, pagePad, std::max(1.f, contentWidth - pagePad * 2.f), getHeight() * 6.f));
        const float contentBottom = page.items.isEmpty() ? pagePad : page.items.getLast().currentBounds.getBottom();
        settingsPage.content.setSize(settingsPage.getWidth(), std::max(settingsPage.getHeight(), roundToInt(contentBottom + pagePad)));
        for (auto *label : {&title, &publisher, &state, &settingsTitle, &originTitle, &folderTitle, &storageTitle,
                            &lengthTitle, &triggersTitle, &videoSettingsTitle, &licenseTitle})
            fitLabel(*label, true);
        for (auto *label : {&track, &detail})
            fitLabel(*label, false);
        for (auto *caption : {&projectCaption, &trackCaption}) {
            caption->setMinimumHorizontalScale(1.f);
            caption->setFont(FontOptions(std::max(11.f, sketch::ui::scaledText(float(caption->getHeight()), 0.72f))));
        }
        for (auto *label : {&originHelp, &folderPath, &storageHelp, &storageStatus, &storageLowCaption,
                            &storageCriticalCaption, &storageReserveCaption, &storageUnavailable, &lengthHelp,
                            &videoEnableHelp, &videoSourceCaption, &videoRateCaption, &videoResolutionCaption,
                            &videoCameraCaption, &editionLabel, &licenseStatus, &updateStatus})
            fitWrappingLabel(*label, rowH);
        for (auto *field : {&label, &session, &maximumLength, &storageLow, &storageCritical, &storageReserve, &licenseKey})
            fitField(*field);
        repaint();
    }
};
} // namespace
AudioProcessorEditor *Tape::createEditor() {
    return new Editor(*this);
}
