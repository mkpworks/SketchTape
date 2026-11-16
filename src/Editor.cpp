#include "Brand.h"
#include "Library.h"
#include "License.h"
#include "Media.h"
#include "Playback.h"
#include "RecordingState.h"
#include "Theme.h"
#include "TransportControls.h"
#include "Updates.h"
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
String measureLabel(MeasurePoint point) {
    return point.approximateNumber == INT64_MIN ? "Measure start"
                                                : "Measure ~" + String(point.approximateNumber);
}
struct MarkButton : TextButton {
    MarkButton() : TextButton("Mark") {
        setTitle("Mark passage");
        setTooltip("Mark the current playhead position");
    }
    void paintButton(Graphics &g, bool hover, bool pressed) override {
        auto bounds = getLocalBounds().toFloat();
        g.setColour((isEnabled() ? amber : amber.withAlpha(.6f))
                        .withMultipliedBrightness(pressed ? .86f
                                                  : hover ? 1.08f
                                                          : 1.f));
        g.fillRoundedRectangle(bounds, 5);
        g.setFont(FontOptions(24, Font::bold));
        const int textWidth = GlyphArrangement::getStringWidthInt(g.getCurrentFont(), "Mark");
        const int flagWidth = 24, gap = 8;
        int left = std::max(8, (getWidth() - flagWidth - gap - textWidth) / 2);
        int mid = getHeight() / 2;
        g.setColour(background);
        g.fillRect(left, mid - 12, 2, 25);
        juce::Path flag;
        flag.startNewSubPath(left + 2, mid - 12);
        flag.lineTo(left + 22, mid - 12);
        flag.lineTo(left + 16, mid - 5);
        flag.lineTo(left + 22, mid + 1);
        flag.lineTo(left + 2, mid + 1);
        flag.closeSubPath();
        g.fillPath(flag);
        g.drawText("Mark", left + flagWidth + gap, mid - 17, textWidth + 4, 34, Justification::centredLeft);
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
        g.drawRect(getLocalBounds(), 2);
        if (getWidth() > 160) {
            auto badge = getLocalBounds().withSizeKeepingCentre(std::min(218, getWidth() - 8), 28);
            g.setColour(background.withAlpha(.94f));
            g.fillRoundedRectangle(badge.toFloat(), 5);
            g.setColour(hue);
            g.setFont(FontOptions(14, Font::bold));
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
    static constexpr int rulerHeight = 40;
    static constexpr int overviewWaveHeight = 24, overviewRulerHeight = 18;
    int overviewTop() const { return getHeight() - overviewWaveHeight - overviewRulerHeight; }
    int panBandHeight() const { return std::clamp((overviewTop() - rulerHeight) / 4, 0, 14); }
    bool inPanBand(int y) const {
        const auto height = panBandHeight();
        return (y >= rulerHeight && y < rulerHeight + height) ||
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
        const auto font = Font(FontOptions(12.f, Font::bold));
        int width = jlimit(20, 120, GlyphArrangement::getStringWidthInt(font, String(marker.name)) + 12);
        for (const auto &next : visibleMarks) {
            int distance = int(x(next.frame)) - left;
            if (distance > 0)
                width = std::min(width, std::max(16, distance - 2));
        }
        return {left, rulerHeight, width, 22};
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
            point.y >= overviewTop() + overviewWaveHeight)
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
    String getTooltip() override {
        auto mouse = getMouseXYRelative();
        if (snapshotAt(mouse)) return "View screenshot and capture context";
        if (const auto index = markerAt(mouse); index >= 0)
            return String(visibleMarks[size_t(index)].name) + String::fromUTF8(" — click to jump; right-click for options");
        if (info.rate <= 0 || !getLocalBounds().contains(mouse))
            return {};
        if (overviewMarkerAt(mouse))
            return "Click to jump to marker; right-click for options";
        if (mouse.y >= overviewTop())
            return "Drag the middle to move the view. Drag either edge to resize it.";
        if (info.frames > 0 && inPanBand(mouse.y))
            return "Drag to move the zoomed waveform.";
        if (mouse.y >= rulerHeight && mouse.y < overviewTop() && inLeader(float(mouse.x)) &&
            !hitSelection({float(mouse.x), float(mouse.y)}).edge)
            return "Blank leader. Drag to slide the recording under the playhead.";
        std::lock_guard lock(tape.controls);
        auto position = frame(mouse.x);
        if (mouse.y < rulerHeight)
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
    void mouseMove(const MouseEvent &e) override {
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
        else if (info.frames > 0 && e.y >= rulerHeight && e.y < overviewTop() && inLeader(e.position.x) &&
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
                if (!ticks.empty() && x(f) < x(ticks.back().frame) + 112)
                    continue;
                auto time = timelineTime(f, info.rate);
                bool measure = measures[i].frame >= 0;
                ticks.push_back({f, measure ? measureLabel(measures[i]) : time, measure ? time : String()});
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
    void positionSurface() {
        int left = jlimit(0, getWidth(), int(std::floor(x(surface.range.first))));
        int right = jlimit(0, getWidth(), int(std::ceil(x(surface.range.end))));
        surface.setBounds(left, rulerHeight, std::min(getWidth() - left, std::max(8, right - left)),
                          std::max(0, overviewTop() - rulerHeight));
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
        const Font font{FontOptions(11.f)};
        g.setFont(font);
        for (int tick = 1; tick <= count; ++tick) {
            const double seconds = spacing * tick;
            const int x = std::min(getWidth() - 1, roundToInt(seconds * getWidth() / duration));
            const auto label = overviewTime(seconds);
            const int width = std::min(getWidth(), GlyphArrangement::getStringWidthInt(font, label) + 4);
            g.setColour(muted.withAlpha(.65f));
            g.drawVerticalLine(x, float(top), float(top + 4));
            g.setColour(muted);
            g.drawText(label, jlimit(0, getWidth() - width, x - width / 2), top + 4,
                       width, overviewRulerHeight - 4, Justification::centred);
        }
    }
    void paint(Graphics &g) override {
        std::lock_guard lock(tape.controls);
        g.fillAll(panel);
        const int h = overviewTop();
        if (info.frames > 0) {
            const auto height = panBandHeight();
            g.setColour(mint.withAlpha(.06f));
            g.fillRect(0, rulerHeight, getWidth(), height);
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
            drawWave(g, wave, (h + rulerHeight) / 2, std::max(1, (h - rulerHeight) / 2 - 8), mint);
        }
        g.setColour(Colour(0xff1b2529));
        g.fillRect(0, 0, getWidth(), rulerHeight);
        paintLeader(g, h);
        for (const auto &tick : ticks) {
            int left = int(x(tick.frame));
            if (left + 90 > getWidth())
                continue;
            g.setColour(ink);
            g.setFont(FontOptions(13.f, Font::bold));
            g.drawText(tick.title, left + 5, tick.time.isEmpty() ? 10 : 1, 108, 19, Justification::left);
            g.setColour(mint);
            g.setFont(FontOptions(13.f, Font::bold));
            g.drawText(tick.time, left + 5, 19, 108, 16, Justification::left);
            g.setColour(ink.withAlpha(.12f));
            g.drawVerticalLine(left, 2, h);
        }
        g.setColour(mint);
        for (const auto &[frame, id] : snapshots)
            if (frame >= view.first && frame <= view.end) {
                const auto sx = x(frame);
                juce::Path diamond;
                diamond.startNewSubPath(sx, 6);
                diamond.lineTo(sx + 6, 12);
                diamond.lineTo(sx, 18);
                diamond.lineTo(sx - 6, 12);
                diamond.closeSubPath();
                g.fillPath(diamond);
            }
        g.setColour(amber);
        if (r.end > r.first) {
            g.drawVerticalLine(int(x(r.first)), rulerHeight, h);
            g.drawVerticalLine(int(x(r.end)), rulerHeight, h);
        }
        for (auto it = visibleMarks.rbegin(); it != visibleMarks.rend(); ++it) {
            const auto bounds = markerBounds(*it);
            g.setColour(it->colour == "Mint" ? mint : it->colour == "Blue" ? blue :
                        it->colour == "Red" ? red : amber);
            g.fillRect(bounds.getX(), rulerHeight, 2, 24);
            g.fillRoundedRectangle(bounds.withHeight(18).toFloat(), 2.f);
            g.setColour(background);
            g.setFont(FontOptions(12.f, Font::bold));
            g.drawText(String(it->name), bounds.reduced(4, 0).withHeight(18), Justification::centredLeft, true);
        }
        g.setColour(background);
        g.fillRect(0, h, getWidth(), overviewWaveHeight + overviewRulerHeight);
        drawWave(g, overview, h + 12, 9, mint.withAlpha(.55f));
        if (info.frames) {
            const auto first = std::clamp<Frame>(view.first, 0, info.frames);
            const auto last = std::clamp<Frame>(view.end, first, info.frames);
            auto viewport = Rectangle<float>(float(first) * getWidth() / info.frames, float(h + 1),
                                               float(last - first) * getWidth() / info.frames, 22);
            g.setColour(blue.withAlpha(.24f));
            g.fillRect(viewport);
            g.setColour(blue);
            g.drawRect(viewport, 2.f);
            if (viewport.getWidth() > 16) {
                g.fillRect(viewport.getX() + 4, float(h + 7), 2.f, 10.f);
                g.fillRect(viewport.getRight() - 6, float(h + 7), 2.f, 10.f);
            }
        }
        drawOverviewRuler(g, h + overviewWaveHeight);
        if (!info.frames) {
            g.setColour(ink);
            g.drawText("Waiting for audio", getLocalBounds(), Justification::centred);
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
        pointer.addTriangle(left - 6, 0, left + 6, 0, left, 8);
        g.fillPath(pointer);
        if (info.frames > 0) {
            const float overviewX = float(head) * getWidth() / info.frames;
            g.fillRect(overviewX - 1.f, float(overviewTop()), 2.f, float(overviewWaveHeight));
            if (getWidth() > 0) {
                g.setColour(amber);
                for (const auto &marker : overviewMarks)
                    if (marker.frame >= 0 && marker.frame <= info.frames)
                        g.fillRect(std::max(0, overviewMarkerX(marker.frame) - 1), overviewTop() + 7, 2, 13);
            }
        }
    }
    // The highlighted selection is the drag source. Its edges still resize, and a quick
    // drag still redraws the range. Holding the interior, or pulling past it, prepares
    // the same WAV as "Drag Audio into Project".
    struct SelectionHit {
        bool body = false, edge = false, outside = false;
    };
    SelectionHit hitSelection(Point<float> position) const {
        SelectionHit hit;
        if (info.frames <= 0 || tape.range.end <= tape.range.first || position.y < rulerHeight ||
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
        if (position.y < float(rulerHeight) || position.y >= float(overviewTop()))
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
        const bool outsideWave = position.y < float(rulerHeight) || position.y >= float(overviewTop()) ||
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
            scrubbing = e.y < rulerHeight;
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
                !e.mods.isPopupMenu() && e.y >= rulerHeight && e.y < overviewTop() &&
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
    void paint(Graphics &g) override { g.fillAll(background); }
};
PropertiesFile::Options recordingPreferences() {
    PropertiesFile::Options options;
    options.applicationName = "Sketch Tape";
    options.filenameSuffix = "settings";
    options.osxLibrarySubFolder = "Application Support/Sketch Tape";
    options.millisecondsBeforeSaving = -1;
    return options;
}
constexpr auto skipDeleteConfirmation = "skipRecordingDeleteConfirmation";

class TrashButton final : public TextButton {
  public:
    TrashButton() : TextButton("Delete Recording") {
        setTitle("Delete recording");
        setTooltip("Move recording to Trash");
    }
    void paintButton(Graphics &g, bool over, bool down) override {
        getLookAndFeel().drawButtonBackground(g, *this, findColour(buttonColourId), over, down);
        const auto x = getWidth() / 2.f, y = getHeight() / 2.f;
        g.setColour(!isEnabled() ? muted.withAlpha(.45f) : over || down ? red : ink);
        g.drawHorizontalLine(int(y - 5), x - 7, x + 7);
        g.drawHorizontalLine(int(y - 7), x - 3, x + 3);
        juce::Path bin;
        bin.startNewSubPath(x - 5.5f, y - 3);
        bin.lineTo(x - 4.5f, y + 7);
        bin.lineTo(x + 4.5f, y + 7);
        bin.lineTo(x + 5.5f, y - 3);
        g.strokePath(bin, PathStrokeType(1.3f));
        g.drawVerticalLine(int(x), y - 2, y + 4);
    }
};

class RecordingsTable final : public Component, private TableListBoxModel {
    static constexpr int deleteColumn = 5;
    struct Row {
        sketch::Path path;
        String project, projectId, track, date, duration, title, size, format, tags;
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
    TextButton projectButton{"Project..."}, libraryButton{"Open Library"}, imagesButton{"Images…"};
    TableListBox table{"Stored Recordings", this};
    TextButton finder{"Open in Finder"}, preferences{"Settings"}, closeButton{"Close"};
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
        g.setFont(FontOptions(fontSize));
        g.drawFittedText(text, 8, 0, width - 16, height, Justification::centredLeft, 1);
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
        error.setFont(FontOptions(fontSize));
        heading.setText("Stored Recordings", dontSendNotification);
        heading.setFont(FontOptions(18.f, Font::bold));
        empty.setText("No stored recordings", dontSendNotification);
        empty.setJustificationType(Justification::centred);
        empty.setColour(Label::textColourId, muted);
        empty.setInterceptsMouseClicks(false, false);
        table.setRowHeight(28);
        auto &header = table.getHeader();
        header.addColumn("Project", 1, 165);
        header.addColumn("Track", 2, 135);
        header.addColumn("Date", 3, 185);
        header.addColumn("Duration", 4, 90);
        header.addColumn("Delete", deleteColumn, 55, 55, 55, TableHeaderComponent::visible);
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
        rows.clear();
        for (const auto &row : allRows)
            if (!projectOnly.getToggleState() || row.projectId == projectId)
                rows.push_back(row);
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
        auto area = getLocalBounds().reduced(12);
        auto top = area.removeFromTop(32);
        closeButton.setBounds(top.removeFromRight(72));
        top.removeFromRight(8);
        finder.setBounds(top.removeFromRight(126));
        top.removeFromRight(8);
        preferences.setBounds(top.removeFromRight(82));
        heading.setBounds(top);
        auto scope = area.removeFromTop(32);
        libraryButton.setBounds(scope.removeFromRight(110));
        scope.removeFromRight(8);
        imagesButton.setBounds(scope.removeFromRight(85));
        scope.removeFromRight(8);
        projectButton.setBounds(scope.removeFromRight(90));
        projectOnly.setBounds(scope);
        area.removeFromTop(8);
        if (error.isVisible())
            error.setBounds(area.removeFromBottom(28));
        table.setBounds(area);
        empty.setBounds(area.withTrimmedTop(table.getHeaderHeight()));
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
    TextButton drag{"Drag Audio into Project"}, timecode{"Default start 01:00:00"};
    TextButton freeRecord{"Free Record"}, newRecording{"New Recording"};
    TrashButton trash;
    TextButton follow{"Follow Transport"}, settingsButton{"Settings"}, markersButton{"Markers"};
    std::unique_ptr<AlertWindow> markerDialog;
    ToggleButton dontAskAgain{"Don't ask me again"};
    std::unique_ptr<AlertWindow> deleteDialog;
    SettingsPage settingsPage;
    RecordingsTable recordings;
    Label settingsTitle, originTitle, originHelp, folderTitle, folderPath, lengthTitle, lengthHelp;
    Label triggersTitle, licenseTitle, licenseStatus, editionLabel, updateStatus;
    ToggleButton markerSpace{"Space in preview"};
    ToggleButton dontAskDelete{"Don't ask before deleting recordings"};
    TextButton markerHotkey{String::fromUTF8("Assign hotkey…")}, clearHotkey{"Clear"};
    TextButton activateLicense{"Activate"}, deactivateLicense{"Deactivate"}, revalidateLicense{"Revalidate"};
    TextButton purchasePro{"Purchase Pro"}, supportLink{"Support"}, checkUpdates{"Check for Updates"};
    TextEditor licenseKey;
    ComboBox markerMidi;
    ComboBox editionOverride;
    Array<MidiDeviceInfo> midiDevices;
    bool learningHotkey = false;
    bool settingsOpen = false;
    bool returnToRecordings = false;
    TooltipWindow tooltips{this};
    TextEditor label, session, maximumLength;
    Label title, state, time, track, detail, storageStatus;
    TextButton storageSettings{"Storage..."};
    struct StorageSheet final : public Component {
        TextEditor warning, critical, reserve;
        TextButton save{"Save"}, cancel{"Cancel"};
        std::function<void(bool)> onDone;
        StorageSheet() {
            for (auto *field : {&warning, &critical, &reserve})
                addAndMakeVisible(field);
            addAndMakeVisible(save);
            addAndMakeVisible(cancel);
            warning.setTextToShowWhenEmpty("Low-space warning (GiB)", Colours::grey);
            critical.setTextToShowWhenEmpty("Critical warning (GiB)", Colours::grey);
            reserve.setTextToShowWhenEmpty("Hard reserve (GiB)", Colours::grey);
            cancel.onClick = [this] {
                if (onDone)
                    onDone(false);
            };
            save.onClick = [this] {
                if (onDone)
                    onDone(true);
            };
        }
        bool keyPressed(const KeyPress &key) override {
            if (key.isKeyCode(KeyPress::escapeKey)) {
                if (onDone)
                    onDone(false);
                return true;
            }
            if (key.isKeyCode(KeyPress::returnKey)) {
                if (onDone)
                    onDone(true);
                return true;
            }
            return false;
        }
        void resized() override {
            auto area = getLocalBounds().reduced(16);
            area.removeFromTop(28); // title
            area.removeFromTop(4);
            warning.setBounds(area.removeFromTop(28));
            area.removeFromTop(8);
            critical.setBounds(area.removeFromTop(28));
            area.removeFromTop(8);
            reserve.setBounds(area.removeFromTop(28));
            area.removeFromTop(16);
            auto row = area.removeFromTop(32);
            save.setBounds(row.removeFromLeft(90));
            row.removeFromLeft(8);
            cancel.setBounds(row.removeFromLeft(90));
        }
        void paint(Graphics &g) override {
            g.fillAll(Colour(0xf0141c1d));
            g.setColour(Colour(0xff435256));
            g.drawRect(getLocalBounds(), 1);
            g.setColour(Colours::white);
            g.setFont(16.f);
            g.drawText("Storage protection", getLocalBounds().removeFromTop(40).reduced(16, 10),
                       Justification::centredLeft);
        }
    };
    std::unique_ptr<StorageSheet> storageSheet;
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
        return mark.isEnabled() && !settingsOpen && hasKeyboardFocus(true) &&
               !getCurrentlyModalComponent() && !dynamic_cast<TextEditor *>(getCurrentlyFocusedComponent());
    }
    bool canMarkWithSpace() const {
        return t.markerSpace && t.isPreviewOnlyPlaying() && canUseMarkerKeys();
    }
    void updateHotkeyButton() {
        const bool assigned = t.markerHotkey.isValid();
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
            const auto cue = playbackCue(target, selection(), frames, t.preview.loop, wave.info.rate);
            if (cue.range.end <= cue.range.first)
                return;
            t.preview.play(t.selected, wave.info, cue.range, cue.start);
        } else {
            t.preview.stop();
            t.preview.position = target;
        }
        wave.refresh();
    }
    // A point left by a click is not a selection. Playing must not pull this
    // destination back to that point when the preview loop is on.
    void returnToStart() {
        std::lock_guard lock(t.controls);
        const Frame frames = wave.info.frames;
        if (frames <= 0)
            return;
        const bool selected = t.range.end > t.range.first;
        const Frame target = returnToStartFrame(t.range, frames);
        if (t.preview.playing && !t.preview.paused) {
            const auto cue = playbackCue(target, selected ? t.range : sketch::Range{}, frames, t.preview.loop,
                                         wave.info.rate);
            if (cue.range.end <= cue.range.first)
                return;
            const Frame start = target >= cue.range.first && target < cue.range.end ? target : cue.range.first;
            t.preview.play(t.selected, wave.info, cue.range, start);
        } else {
            t.preview.stop();
            t.preview.position = target;
        }
        wave.centreOnPlayhead();
        wave.refresh();
    }
    void playFrom(Frame head, bool keepPause) {
        if (!previewRatesMatch(t.getSampleRate(), wave.info.rate)) {
            message = "Preview needs the project sample rate to match this recording.";
            update();
            return;
        }
        const auto cue = playbackCue(head, selection(), wave.info.frames, t.preview.loop, wave.info.rate);
        if (cue.range.end <= cue.range.first)
            return;
        const bool paused = keepPause && t.preview.paused.load();
        t.preview.play(t.selected, wave.info, cue.range, cue.start);
        if (paused)
            t.preview.paused = true;
        update();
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
                const auto cue = playbackCue(target, selection(), frames, looping, wave.info.rate);
                if (cue.range.end > cue.range.first)
                    t.preview.play(t.selected, wave.info, cue.range, cue.start);
            }
        } else {
            const auto chosen = selection();
            const bool outsideLoop = looping && (target < chosen.first || target >= chosen.end);
            t.preview.stop();
            t.preview.position = target;
            if (playing && paused && !outsideLoop) {
                const auto cue = playbackCue(target, chosen, frames, looping, wave.info.rate);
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
        actions.addItem("Add Screenshot / View Images", onMarker([](Editor &editor, const Marker &item, const sketch::Path &) {
            editor.openImages(String(item.uuid));
        }));
        return actions;
    }
    void openImages(const String &marker = {}) {
        String recording;
        try { if (!t.selected.empty()) recording = String(inspect(t.selected).id); } catch (...) {}
        const String project(t.settings.projectId);
        URL url("sketchtape-library://open");
        url = url.withParameter("root", String(t.settings.root.string()))
                 .withParameter("project", project).withParameter("projectName", String(t.settings.sessionLabel))
                 .withParameter("recording", recording)
                 .withParameter("imageTargetType", marker.isNotEmpty() ? "marker" : recording.isNotEmpty() ? "recording" : "project")
                 .withParameter("imageTargetId", marker.isNotEmpty() ? marker : recording.isNotEmpty() ? recording : project);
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
            menu.addSubMenu(String(marker.name) + String::fromUTF8("  ·  ") + timelineTime(marker.frame, wave.info.rate),
                            markerActions(marker, source));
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
    int heldMarkerKey = 0;
    size_t page = 0;
    uint64_t seenMarkerRevision = 0;
    uintmax_t overviewMarkerBytes = 0;
    std::filesystem::file_time_type overviewMarkerMetadata{};
    String message;
    template <class... T> void show(T &...controls) {
        (addAndMakeVisible(controls), ...);
    }
    void invalidate() {
        wave.editMode();
        drag.setButtonText("Drag Audio into Project");
    }
    bool saveDeletePreference(bool skip) {
        PropertiesFile preferences(recordingPreferences());
        preferences.setValue(skipDeleteConfirmation, skip);
        if (preferences.saveIfNeeded())
            return true;
        message = "Could not save the recording deletion preference.";
        return false;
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
            if (const auto frame = t.addMarker())
                message = "Marker saved at " + timelineTime(*frame, wave.info.rate > 0 ? wave.info.rate : t.settings.rate, 3);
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
        if (!saveAs) {
            wave.beginDragMode(r);
            drag.setButtonText("Back to Editing");
        }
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
            }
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
            if (storageView->root != t.settings.root || storageView->project != t.settings.projectId)
                storageStatus.setText("Calculating storage…", dontSendNotification);
            else if (storageView->error.isNotEmpty()) storageStatus.setText("Storage: " + storageView->error, dontSendNotification);
            else {
                String text;
                if(t.recorder.busy()) text="Accepted ~"+size(uint64_t(t.recorder.elapsed())*t.settings.channels*4)+" | Committed "+size(uint64_t(t.recorder.committed())*t.settings.channels*4);
                else text="Tape "+size(stats.currentBytes);
                text+=" | Project "+size(stats.projectBytes)+" | Library "+size(stats.libraryBytes)+" | Free "+size(stats.availableBytes);
                if(stats.availableBytes <= t.settings.criticalSpaceWarning) text="CRITICAL SPACE | "+text;
                else if(stats.availableBytes <= t.settings.lowSpaceWarning) text="LOW SPACE | "+text;
                storageStatus.setText(text,dontSendNotification);
                storageStatus.setColour(Label::textColourId, stats.availableBytes<=t.settings.criticalSpaceWarning?red:stats.availableBytes<=t.settings.lowSpaceWarning?amber:muted);
            }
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
        const bool controlsVisible = !settingsOpen;
        const bool canTrash = controlsVisible && !engaged && !t.selected.empty();
        trash.setVisible(canTrash);
        trash.setEnabled(canTrash && !(job.valid() && preparedSource == t.selected));
        wave.snapshots.clear();
        if (!label.hasKeyboardFocus(true) && t.settings.label.empty())
            label.setText(t.hostName.empty() ? "Track" : String(t.hostName), false);
        if (!session.hasKeyboardFocus(true) && t.settings.sessionLabel.empty())
            session.setText("Untitled Project", false);
        folderPath.setText(String(t.settings.root.string()), dontSendNotification);
        folderPath.setTooltip(String(t.settings.root.string()));
        maximumLength.setEnabled(!active);
        folder.setEnabled(!active);
        mark.setEnabled((t.recorder.capturing() && t.recorder.elapsed() > 0) ||
                        (!t.selected.empty() && wave.info.frames > 0));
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
        const bool layoutChanged = play.isVisible() != showPlayback;
        for (auto *c : std::initializer_list<Component *>{&first, &back, &play, &pause, &stop, &forward, &last,
                                                         &loop, &previousMark, &nextMark, &undo, &redo})
            c->setVisible(showPlayback);
        if (layoutChanged) resized();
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
        time.setText(counter, dontSendNotification);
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
        play.setEnabled(canAudition);
        pause.setEnabled(t.preview.playing && !t.recordingEngaged());
        loop.setEnabled(!t.recordingEngaged());
        stop.setEnabled(t.preview.playing || t.preview.position >= 0);
        if (wave.surface.isVisible() && (t.range.first != selectionAtStart.first ||
                                         t.range.end != selectionAtStart.end || t.pin != preparedPin))
            invalidate();
        drag.setEnabled(wave.surface.isVisible() ||
                        (!pending && !job.valid() && selection().end > selection().first));
        save.setEnabled(!pending && !job.valid() && selection().end > selection().first);
    }

  public:
    explicit Editor(Tape &p) : AudioProcessorEditor(p), t(p), wave(p), meter(p) {
        setLookAndFeel(&theme);
        setWantsKeyboardFocus(true);
        setResizable(true, true);
        setResizeLimits(740, 480, 1280, 860);
        show(wave, title, state, time, track, detail, record, mark, open, first, back,
             play, pause, stop, forward, last, loop, publisher, save, drag, follow, freeRecord, newRecording, panicButton,
             settingsButton, markersButton, label, session, meter, undo, redo, previousMark, nextMark, trash);
        panicButton.setTooltip(String::fromUTF8("Panic — Stop & Reset"));
        panicButton.onClick = [this] {
            t.panic();
            message = "Ready";
            update();
        };
        title.setText(sketch::brand::productName, dontSendNotification);
        title.setFont(FontOptions(24.f, Font::bold));
        mark.setColour(TextButton::buttonColourId, amber);
        mark.setColour(TextButton::textColourOffId, background);
        record.onClick = [this] {
            t.toggleRecording();
            message.clear();
            update();
        };
        newRecording.onClick = [this] {
            t.newRecording();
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
        label.setTextToShowWhenEmpty("Track label override", Colours::grey);
        session.setTextToShowWhenEmpty("Project name", Colours::grey);
        session.setTitle("Project name");
        session.setTooltip("Project name for new recordings and WAV filenames. Resuming keeps the current tape name.");
        label.setTooltip("Track name for new recordings. Resuming keeps the current tape name.");
        label.onTextChange = [this] {
            std::lock_guard lock(t.controls);
            t.settings.label = label.getText().toStdString();
        };
        session.onTextChange = [this] {
            std::lock_guard lock(t.controls);
            t.settings.sessionLabel = session.getText().toStdString();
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
        addAndMakeVisible(storageStatus);
        storageStatus.setFont(FontOptions(11.f));
        storageStatus.setTooltip("Accepted audio is an estimate, not a disk commitment. Project and library totals refresh every five seconds on a worker. Free space is measured on the recording volume.");
        addAndMakeVisible(storageSettings);
        storageSettings.onClick = [this] {
            if (!hasFeature(Feature::StorageProtection)) {
                message = "Storage protection is not available in this edition.";
                return;
            }
            if (storageSheet)
                return;
            constexpr auto bytesPerGiB = 1ull << 30;
            storageSheet = std::make_unique<StorageSheet>();
            auto &sheet = *storageSheet;
            addAndMakeVisible(sheet);
            sheet.setBounds(getLocalBounds().withSizeKeepingCentre(420, 220));
            {
                std::lock_guard lock(t.controls);
                sheet.warning.setText(String(double(t.settings.lowSpaceWarning) / bytesPerGiB), false);
                sheet.critical.setText(String(double(t.settings.criticalSpaceWarning) / bytesPerGiB), false);
                sheet.reserve.setText(String(double(t.settings.reserve) / bytesPerGiB), false);
            }
            sheet.setWantsKeyboardFocus(true);
            sheet.warning.grabKeyboardFocus();
            sheet.onDone = [safe = SafePointer<Editor>(this)](bool save) {
                if (!safe)
                    return;
                auto sheet = std::move(safe->storageSheet);
                if (!sheet)
                    return;
                if (save) {
                    constexpr auto bytesPerGiB = 1ull << 30;
                    const auto warning = sheet->warning.getText().getDoubleValue();
                    const auto critical = sheet->critical.getText().getDoubleValue();
                    const auto reserve = sheet->reserve.getText().getDoubleValue();
                    if (!std::isfinite(warning) || !std::isfinite(critical) || !std::isfinite(reserve) ||
                        reserve < .0625 || warning > 1024 || critical < reserve || warning < critical) {
                        safe->message = "Invalid storage thresholds: warning >= critical >= reserve >= 0.0625 GiB.";
                    } else {
                        std::lock_guard lock(safe->t.controls);
                        safe->t.settings.lowSpaceWarning = uint64_t(warning * bytesPerGiB);
                        safe->t.settings.criticalSpaceWarning = uint64_t(critical * bytesPerGiB);
                        safe->t.settings.reserve = uint64_t(reserve * bytesPerGiB);
                        safe->t.updateHostDisplay();
                    }
                }
                safe->grabKeyboardFocus();
                safe->update();
            };
            sheet.toFront(true);
        };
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
            if (name.isNotEmpty()) { t.settings.sessionLabel = name.toStdString(); session.setText(name, false); }
            message = "Project association saved for new recordings. Existing tapes keep their association.";
            t.updateHostDisplay();
        };
        recordings.onImages = [this] { std::lock_guard lock(t.controls); openImages(); };
        recordings.onLibrary = [this] {
            std::lock_guard lock(t.controls);
            String id;
            try { if (!t.selected.empty()) id = String(inspect(t.selected).id); } catch (...) {}
            URL url("sketchtape-library://open");
            url = url.withParameter("root", String(t.settings.root.string()))
                     .withParameter("project", String(t.settings.projectId)).withParameter("recording", id);
            if (!url.launchInDefaultBrowser())
                message = "Open SketchTape Library.app once from Finder to register it, then try again.";
        };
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
            message = timelineTime(t.range.first, wave.info.rate) + " - " +
                      timelineTime(t.range.end, wave.info.rate) + "  |  " +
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
        play.onClick = [this] {
            const bool looping = t.preview.loop.load();
            const auto cue = playbackCue(t.playhead(), selection(), wave.info.frames, looping, wave.info.rate);
            const bool inside = t.playhead() >= cue.range.first && t.playhead() < cue.range.end;
            if (t.preview.playing && (!looping || inside)) {
                if (!previewRatesMatch(t.getSampleRate(), wave.info.rate)) {
                    message = "Preview needs the project sample rate to match this recording.";
                    update();
                    return;
                }
                t.preview.paused = false;
                update();
                return;
            }
            playFrom(t.playhead(), false);
        };
        pause.onClick = [this] {
            if (t.preview.playing)
                t.preview.paused = !t.preview.paused;
            update();
        };
        stop.onClick = [this] {
            std::lock_guard lock(t.controls);
            const auto head = t.playhead();
            t.preview.stop();
            t.preview.position = head;
            update();
        };
        loop.onClick = [this] {
            t.preview.loop = loop.getToggleState();
            if (t.preview.playing && t.preview.loop)
                playFrom(t.playhead(), true);
        };
        publisher.setText(String(sketch::brand::publisherName).toUpperCase(), dontSendNotification);
        publisher.setColour(Label::textColourId, mint);
        publisher.setFont(FontOptions(12.f, Font::bold));
        auto exportName = [this] {
            auto r = selection();
            return filePrefix(wave.info.project.empty() ? t.settings.sessionLabel : wave.info.project,
                              wave.info.track) +
                   "_" + std::to_string(r.first) + "-" + std::to_string(r.end);
        };
        auto startDrag = [this, exportName] {
            prepare(t.selected / "Exports" / (exportName() + "_" + uuid().substr(0, 8) + ".wav"), false);
        };
        drag.setTooltip("Hold the highlighted selection, or drag it past its edges. "
                        "Drag up or down off the waveform to pick up the current selection.");
        drag.onClick = [this, startDrag] {
            if (wave.surface.isVisible()) {
                invalidate();
                message = "";
                return;
            }
            startDrag();
        };
        wave.armExport = startDrag;
        save.onClick = [this, exportName] {
            picker = std::make_unique<FileChooser>(
                "Save Selection", File(String((t.selected / (exportName() + ".wav")).string())), "*.wav", true,
                false, this);
            picker->launchAsync(
                FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting,
                [safe = Component::SafePointer<Editor>(this)](const FileChooser &c) {
                    if (safe && c.getResult() != File())
                        safe->prepare(c.getResult().withFileExtension("wav").getFullPathName().toStdString(),
                                      true);
                });
        };
        for (auto *field : {&label, &session, &maximumLength}) {
            field->setColour(TextEditor::backgroundColourId, panel);
            field->setColour(TextEditor::outlineColourId, Colour(0xff435256));
        }
        addChildComponent(settingsPage);
        for (Component *c : std::initializer_list<Component *>{&settingsTitle, &originTitle, &originHelp,
                                                               &folderTitle, &folderPath, &folder, &timecode,
                                                               &lengthTitle, &lengthHelp, &maximumLength,
                                                               &triggersTitle, &markerSpace, &markerHotkey,
                                                               &clearHotkey, &markerMidi, &dontAskDelete,
                                                               &licenseTitle, &editionLabel, &licenseKey,
                                                               &activateLicense, &deactivateLicense,
                                                               &revalidateLicense, &purchasePro, &supportLink,
                                                               &licenseStatus, &checkUpdates, &updateStatus,
                                                               &editionOverride})
            settingsPage.addAndMakeVisible(c);
        settingsTitle.setText("Settings", dontSendNotification);
        settingsTitle.setFont(FontOptions(24.f, Font::bold));
        licenseTitle.setText("License", dontSendNotification);
        licenseTitle.setFont(FontOptions(16.f, Font::bold));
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
        originTitle.setFont(FontOptions(16.f, Font::bold));
        originHelp.setText("Match Logic's project start. Recorded host timecode takes priority for export.", dontSendNotification);
        originHelp.setColour(Label::textColourId, muted);
        folderTitle.setText("Recording folder", dontSendNotification);
        folderTitle.setFont(FontOptions(16.f, Font::bold));
        folderPath.setColour(Label::textColourId, muted);
        folderPath.setTooltip(String(t.settings.root.string()));
        folder.setButtonText("Choose Folder...");
        lengthTitle.setText("Maximum recording length", dontSendNotification);
        lengthTitle.setFont(FontOptions(16.f, Font::bold));
        lengthHelp.setText("Whole minutes (0 for unlimited)", dontSendNotification);
        lengthHelp.setColour(Label::textColourId, muted);
        triggersTitle.setText("Marker triggers", dontSendNotification);
        triggersTitle.setFont(FontOptions(16.f, Font::bold));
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
            std::lock_guard lock(t.controls);
            learningHotkey = true;
            markerHotkey.grabKeyboardFocus();
            updateHotkeyButton();
        };
        clearHotkey.onClick = [this] {
            std::lock_guard lock(t.controls);
            t.markerHotkey = {};
            learningHotkey = false;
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
        settingsButton.onClick = [this, commitLength] {
            if (settingsOpen) {
                commitLength();
                learningHotkey = false;
            } else {
                std::lock_guard lock(t.controls);
                maximumLength.setText(String(t.minutes), false);
                markerSpace.setToggleState(t.markerSpace, dontSendNotification);
                dontAskDelete.setToggleState(PropertiesFile(recordingPreferences()).getBoolValue(skipDeleteConfirmation),
                                             dontSendNotification);
                updateHotkeyButton();
                refreshMidiDevices();
                editionLabel.setText(String(FeatureManager::shared().productNameForEdition()),
                                     dontSendNotification);
                licenseStatus.setText(String(LicenseManager::shared().statusMessage()),
                                      dontSendNotification);
            }
            settingsOpen = !settingsOpen;
            for (auto *c : getChildren())
                if (c != &title && c != &publisher && c != &settingsButton && c != &panicButton &&
                    c != &settingsPage && c != &recordings)
                    c->setVisible(!settingsOpen);
            settingsPage.setVisible(settingsOpen);
            settingsButton.setButtonText(settingsOpen ? (returnToRecordings ? "Back to Recordings" : "Back to Tape")
                                                      : "Settings");
            update();
            resized();
            if (!settingsOpen && std::exchange(returnToRecordings, false))
                open.onClick();
        };
        state.setFont(FontOptions(14.f, Font::bold));
        track.setColour(Label::textColourId, muted);
        detail.setColour(Label::textColourId, muted);
        time.setFont(FontOptions(Font::getDefaultMonospacedFontName(), 24.f, Font::bold));
        setSize(960, 600);
        update();
        startTimerHz(5);
    }
    ~Editor() override { setLookAndFeel(nullptr); }
    bool keyPressed(const KeyPress &k) override {
        std::lock_guard lock(t.controls);
        if (learningHotkey && markerHotkey.hasKeyboardFocus(true)) {
            if (k.isKeyCode(KeyPress::spaceKey))
                return true;
            if (!k.isKeyCode(KeyPress::escapeKey))
                t.markerHotkey = KeyPress(k.getKeyCode(), k.getModifiers().withoutMouseButtons(), 0);
            learningHotkey = false;
            updateHotkeyButton();
            return true;
        }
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
    void paint(Graphics &g) override {
        g.fillAll(background);
        if (!settingsOpen) {
            g.setColour(panel);
            g.fillRoundedRectangle(12.f, 98.f, float(getWidth() - 24), 94.f, radius);
        }
    }
    void resized() override {
        auto area = getLocalBounds().reduced(sketch::ui::margin);
        auto row = [&](int h) {
            auto r = area.removeFromTop(h);
            area.removeFromTop(sketch::ui::gap);
            return r;
        };
        auto place = [](auto &r, Component &c, int w) { c.setBounds(r.removeFromLeft(w).reduced(3, 0)); };
        auto r = row(32);
        place(r, title, 150);
        place(r, publisher, 90);
        place(r, track, 100);
        time.setJustificationType(Justification::centredRight);
        settingsButton.setBounds(r.removeFromRight(110).reduced(3, 0));
        panicButton.setBounds(r.removeFromRight(32).reduced(3, 0));
        time.setBounds(r);
        r = row(32);
        place(r, session, 140);
        place(r, label, 150);

        place(r, open, 145);
        place(r, state, 215);
        r = row(38);
        place(r, follow, 140);
        place(r, freeRecord, 105);
        place(r, record, 124);
        place(r, newRecording, 124);
        meter.setBounds(r.removeFromLeft(24).reduced(4, 2));
        place(r, storageSettings, 100);
        r = row(44);
        storageStatus.setBounds(r.removeFromBottom(14));
        mark.setBounds(r.withSizeKeepingCentre((r.getWidth() - 64) / 3 - 6, r.getHeight()));
        if (!t.recordingEngaged()) {
            r = row(32);
            for (auto *button : {&first, &back, &forward, &last, &stop, &play, &pause})
                place(r, *button, 32);
            place(r, loop, 112);
            place(r, undo, 72);
            place(r, redo, 72);
            place(r, trash, 36);
        }

        auto bottom = area.removeFromBottom(80);
        area.removeFromBottom(5);
        wave.setBounds(area.reduced(0, 4));
        r = bottom.removeFromTop(32);
        place(r, markersButton, 83);
        if (!t.recordingEngaged()) {
            place(r, previousMark, 70);
            place(r, nextMark, 56);
        }
        bottom.removeFromTop(12);
        r = bottom.removeFromTop(32);
        place(r, drag, 185);
        place(r, save, 130);
        detail.setBounds(r);
        recordings.setBounds(getLocalBounds().withSizeKeepingCentre(
            std::min(680, getWidth() - 32), std::min(440, getHeight() - 64)));
        settingsPage.setBounds(16, 64, getWidth() - 32, getHeight() - 80);
        auto pageArea = settingsPage.getLocalBounds().reduced(8);
        settingsTitle.setBounds(pageArea.removeFromTop(36));
        pageArea.removeFromTop(8);
        originTitle.setBounds(pageArea.removeFromTop(28));
        originHelp.setBounds(pageArea.removeFromTop(25));
        timecode.setBounds(pageArea.removeFromTop(32).removeFromLeft(240));
        pageArea.removeFromTop(8);
        folderTitle.setBounds(pageArea.removeFromTop(28));
        folderPath.setBounds(pageArea.removeFromTop(25));
        folder.setBounds(pageArea.removeFromTop(32).removeFromLeft(160));
        pageArea.removeFromTop(8);
        lengthTitle.setBounds(pageArea.removeFromTop(28));
        auto lengthRow = pageArea.removeFromTop(32);
        maximumLength.setBounds(lengthRow.removeFromLeft(100));
        lengthHelp.setBounds(lengthRow.withTrimmedLeft(8));
        dontAskDelete.setBounds(pageArea.removeFromTop(32).removeFromLeft(335));
        triggersTitle.setBounds(pageArea.removeFromTop(28));
        auto triggers = pageArea.removeFromTop(32);
        place(triggers, markerSpace, 145);
        place(triggers, markerHotkey, 145);
        place(triggers, clearHotkey, 60);
        place(triggers, markerMidi, 230);
        pageArea.removeFromTop(8);
        licenseTitle.setBounds(pageArea.removeFromTop(28));
        editionLabel.setBounds(pageArea.removeFromTop(22));
        auto licenseRow = pageArea.removeFromTop(32);
        licenseKey.setBounds(licenseRow.removeFromLeft(220));
        licenseRow.removeFromLeft(8);
        place(licenseRow, activateLicense, 90);
        place(licenseRow, deactivateLicense, 100);
        place(licenseRow, revalidateLicense, 100);
        auto linkRow = pageArea.removeFromTop(32);
        place(linkRow, purchasePro, 110);
        place(linkRow, supportLink, 90);
        place(linkRow, checkUpdates, 140);
        place(linkRow, editionOverride, 180);
        licenseStatus.setBounds(pageArea.removeFromTop(22));
        updateStatus.setBounds(pageArea.removeFromTop(22));
        if (storageSheet)
            storageSheet->setBounds(getLocalBounds().withSizeKeepingCentre(420, 220));
    }
};
} // namespace
AudioProcessorEditor *Tape::createEditor() {
    return new Editor(*this);
}
