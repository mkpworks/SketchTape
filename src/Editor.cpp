#include "TransportControls.h"
#include "CapturePanel.h"
#include "Theme.h"
#include <future>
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
    bool spaceAvailable = false;
    MarkButton() : TextButton("Mark") {
        setTitle("Mark passage");
        setTooltip("Mark the current playhead position");
    }
    void showSpaceShortcut(bool available) {
        if (spaceAvailable == available)
            return;
        spaceAvailable = available;
        setTooltip(available ? "Mark the current playhead position (Space)"
                             : "Mark the current playhead position");
        repaint();
    }
    void paintButton(Graphics &g, bool hover, bool pressed) override {
        auto bounds = getLocalBounds().toFloat();
        g.setColour((isEnabled() ? amber : amber.withAlpha(.6f))
                        .withMultipliedBrightness(pressed ? .86f
                                                  : hover ? 1.08f
                                                          : 1.f));
        g.fillRoundedRectangle(bounds, 5);
        int left = std::max(8, getWidth() / 2 - 78), mid = getHeight() / 2;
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
        g.setFont(FontOptions(24, Font::bold));
        g.drawText("MARK NOW", left + 25, mid - (spaceAvailable ? 20 : 17), getWidth() - left - 28,
                   spaceAvailable ? 26 : 34, Justification::centredLeft);
        if (spaceAvailable) {
            g.setFont(FontOptions(11.f, Font::bold));
            g.drawText("SPACE", left + 31, mid + 6, 84, 12, Justification::centredLeft);
        }
    }
};
class WaveDragSurface final : public Component, public SettableTooltipClient {
    bool sent = false;

  public:
    File ready;
    sketch::Range range;
    WaveDragSurface() {
        setTitle("Drag selected waveform into project");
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
    void mouseDown(const MouseEvent &) override {
        sent = false;
    }
    void mouseDrag(const MouseEvent &e) override {
        if (!sent && e.getDistanceFromDragStart() > 4 && ready.existsAsFile())
            sent =
                DragAndDropContainer::performExternalDragDropOfFiles({ready.getFullPathName()}, false, this);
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
    std::function<void(Frame)> seek;
    std::function<void(Frame)> jump;
    std::function<void(const Marker &, Point<int>)> markerMenu;
    bool markerGesture = false;
    std::optional<Frame> overviewMarkerClick;
    static constexpr int rulerHeight = 40;
    static constexpr int overviewWaveHeight = 24, overviewRulerHeight = 18;
    int overviewTop() const { return getHeight() - overviewWaveHeight - overviewRulerHeight; }
    bool byMeasure = true;
    struct Tick {
        Frame frame;
        String title, time;
    };
    std::vector<Tick> ticks;
    void setMeasureMode(bool enabled) {
        byMeasure = enabled;
        cachedWidth = -1;
        refresh();
    }
    Frame selectionFrame(Frame position) const {
        if (!byMeasure || position == 0 || position == info.frames)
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
        std::lock_guard lock(tape.controls);
        auto position = frame(mouse.x);
        if (mouse.y < rulerHeight)
            for (const auto &tick : ticks)
                if (mouse.x >= int(x(tick.frame)) && mouse.x < int(x(tick.frame)) + 112)
                    position = tick.frame;
        if (position == detailFrame && tape.selected == detailPath)
            return pointDetails;
        detailFrame = position;
        detailPath = tape.selected;
        auto host = projectFrames(tape.selected, info.rate, {position}).front();
        pointDetails = "Tape " + timelineTime(position, info.rate, 3) + "  |  sample " + String(position);
        if (host != INT64_MIN)
            pointDetails += "\nLogic " + timelineTime(host, info.rate, 3) + "  |  sample " + String(host);
        return pointDetails;
    }
    void centreOnPlayhead() {
        const bool capturing = tape.recorder.busy() && tape.selected == tape.recorder.folder();
        const Frame span = view.end > view.first ? view.end - view.first
            : std::max<Frame>(256, capturing ? Frame(tape.settings.rate * 30) : info.frames);
        // Blank space before/after the tape keeps the head centred even at either endpoint.
        view.first = tape.playhead() - span / 2;
        view.end = view.first + span;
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
        if (overviewMarkerAt(e.getPosition()))
            setMouseCursor(MouseCursor::PointingHandCursor);
        else if (info.frames > 0 && e.y >= overviewTop())
            setMouseCursor(overviewHit(e.position.x) == OverviewDrag::pan
                               ? MouseCursor::DraggingHandCursor : MouseCursor::LeftRightResizeCursor);
        else
            setMouseCursor(markerAt(e.getPosition()) >= 0 ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
    }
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
            std::vector<MeasurePoint> measures(positions.size());
            if (byMeasure)
                measures = nearestMeasures(tape.selected, info.rate, info.frames, positions);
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
        surface.setMouseCursor(MouseCursor::WaitCursor);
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
        surface.repaint();
    }
    void editMode() {
        surface.ready = File{};
        surface.setVisible(false);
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
        for (const auto &tick : ticks) {
            int left = int(x(tick.frame));
            if (left + 90 > getWidth())
                continue;
            g.setColour(ink);
            g.setFont(FontOptions(13.f, Font::bold));
            g.drawText(tick.title, left + 5, tick.time.isEmpty() ? 10 : 1, 108, 19, Justification::left);
            g.setColour(mint.withAlpha(.75f));
            g.setFont(FontOptions(11.f));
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
        const bool navigatingOverview = dragging && navigating;
        const auto head = navigatingOverview ? viewCentre() : tape.playhead();
        const float left = surface.isVisible() && !navigatingOverview ? x(head) : getWidth() / 2.f;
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
    void mouseDown(const MouseEvent &e) override {
        if (!info.frames)
            return;
        std::lock_guard lock(tape.controls);
        markerGesture = false;
        overviewMarkerClick.reset();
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
        navigating = e.y >= overviewTop();
        Frame f = frame(e.x);
        scrubbing = e.y < rulerHeight;
        gestureView = view;
        if (navigating) {
            if (overviewMarker && e.mods.isLeftButtonDown())
                overviewMarkerClick = overviewMarker->frame;
            overviewDrag = overviewHit(e.position.x);
            overviewStartX = e.position.x;
            overviewFrames = info.frames;
            // Clicking the body retains the grab offset; clicking outside pages to that position.
            const auto clicked = Frame(e.position.x * overviewFrames / std::max(1, getWidth()));
            if (!overviewMarkerClick && overviewDrag == OverviewDrag::pan &&
                (clicked < view.first || clicked > view.end)) {
                const auto span = std::min(overviewFrames, view.end - view.first);
                const auto first = std::clamp<Frame>(clicked - span / 2, 0, overviewFrames - span);
                gestureView = view = {first, first + span};
            }
            mouseMove(e);
        }
        if (scrubbing) {
            mouseDrag(e);
            return;
        }
        if (!navigating) {
            if (tape.range.end > tape.range.first && std::abs(x(tape.range.first) - e.x) < 10)
                anchor = tape.range.end;
            else if (tape.range.end > tape.range.first && std::abs(x(tape.range.end) - e.x) < 10)
                anchor = tape.range.first;
            else
                anchor = selectionFrame(f);
            tape.pin = -1;
            const auto head = tape.playhead();
            tape.preview.stop();
            tape.preview.position = tape.recordingEngaged() ? -1 : head;
        }
        mouseDrag(e);
    }
    void mouseDrag(const MouseEvent &e) override {
        if (markerGesture) return;
        std::lock_guard lock(tape.controls);
        if (scrubbing) {
            seek(frameAt(e.x, gestureView));
            return;
        }
        if (navigating) {
            const auto delta = Frame(std::llround((e.position.x - overviewStartX) * overviewFrames /
                                                  std::max(1, getWidth())));
            const auto minimum = std::min<Frame>(overviewFrames,
                                                std::max<Frame>(256, (overviewFrames + 127) / 128));
            if (overviewDrag == OverviewDrag::pan) {
                const auto span = gestureView.end - gestureView.first;
                const auto first = std::clamp<Frame>(gestureView.first + delta,
                    std::min<Frame>(0, gestureView.first), std::max(overviewFrames, gestureView.end) - span);
                view = {first, first + span};
            } else if (delta != 0) {
                if (overviewDrag == OverviewDrag::left) {
                    const auto end = std::clamp<Frame>(gestureView.end, minimum, overviewFrames);
                    view = {std::clamp<Frame>(std::max<Frame>(0, gestureView.first) + delta, 0, end - minimum), end};
                } else {
                    const auto first = std::clamp<Frame>(gestureView.first, 0, overviewFrames - minimum);
                    view = {first, std::clamp<Frame>(std::min(overviewFrames, gestureView.end) + delta,
                                                   first + minimum, overviewFrames)};
                }
            } else {
                view = gestureView;
            }
            refresh();
        } else {
            Frame f = selectionFrame(frame(e.x));
            tape.range = {std::min(f, anchor), std::max(f, anchor)};
            changed();
            repaint();
        }
    }

    void mouseUp(const MouseEvent &e) override {
        if (markerGesture) { markerGesture = false; return; }
        dragging = false;
        const auto clickedMarker = std::exchange(overviewMarkerClick, {});
        if (clickedMarker && !e.mouseWasDraggedSinceMouseDown()) {
            jump(*clickedMarker);
            return;
        }
        if (navigating)
            seek(viewCentre());
        else
            refresh();
    }

  private:
    sketch::Range gestureView;
    OverviewDrag overviewDrag = OverviewDrag::pan;
    float overviewStartX = 0;
    Frame overviewFrames = 0;
    bool navigating = false, scrubbing = false;
    Frame anchor = 0, detailFrame = -1;
    sketch::Path detailPath;
    String pointDetails;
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
        String project, track, date, duration;
        double seconds = 0;
        Time created;
        std::optional<Idea> idea;
        String search;
    };
    std::vector<Row> rows, allRows;
    TextEditor search;
    ToggleButton favorites{"Favorites"};
    bool shelfMode = false;
    sketch::Path current;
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
        const auto &text = column == 1 ? item.project : column == 2 ? item.track : column == 3 ? item.date : item.duration;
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
                if (safe && safe->isVisible() && !safe->shelfMode)
                    safe->onDelete(path, description);
            });
        };
        return button;
    }
    void sortOrderChanged(int column, bool forwards) override {
        std::sort(rows.begin(), rows.end(), [=](const Row &a, const Row &b) {
            const int order = column == 1 ? a.project.compareNatural(b.project)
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
        if (item.idea) onIdea(item.path, *item.idea); else onSelect(item.path);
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
    std::function<void()> onFinder, onSettings;
    std::function<void(const sketch::Path &, const Idea &)> onIdea;
    void filter() {
        rows.clear();
        const auto query = search.getText().trim();
        for (const auto &row : allRows)
            if ((!shelfMode || !favorites.getToggleState() || (row.idea && row.idea->favorite)) &&
                (!shelfMode || query.isEmpty() || row.search.containsIgnoreCase(query)))
                rows.push_back(row);
        auto &header = table.getHeader();
        sortOrderChanged(header.getSortColumnId(), header.isSortedForwards());
        empty.setText(shelfMode ? "No matching ideas" : "No stored recordings", dontSendNotification);
        empty.setVisible(rows.empty());
    }
    RecordingsTable() {
        addAndMakeVisible(heading);
        addAndMakeVisible(table);
        addAndMakeVisible(finder);
        addAndMakeVisible(preferences);
        addAndMakeVisible(closeButton);
        addChildComponent(empty);
        addChildComponent(search);
        addChildComponent(favorites);
        addChildComponent(error);
        error.setColour(Label::textColourId, red);
        error.setFont(FontOptions(fontSize));
        search.setTextToShowWhenEmpty("Search titles, tags, projects, tracks and capture sources", muted);
        search.onTextChange = [this] { filter(); };
        favorites.onClick = [this] { filter(); };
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
        header.setStretchToFitActive(true);
        header.setSortColumnId(3, false);
        finder.onClick = [this] { dismiss(); onFinder(); };
        preferences.onClick = [this] { dismiss(); onSettings(); };
        closeButton.onClick = [this] { dismiss(); };
        setAlwaysOnTop(true);
    }
    void open(const sketch::Path &root, const sketch::Path &selected, bool ideas = false) {
        current = selected;
        shelfMode = ideas;
        showError({});
        heading.setText(ideas ? "Infinity Shelf" : "Stored Recordings", dontSendNotification);
        search.setVisible(ideas);
        favorites.setVisible(ideas);
        preferences.setVisible(!ideas);
        auto &header = table.getHeader();
        header.setColumnVisible(deleteColumn, !ideas);
        header.setColumnName(1, ideas ? "Idea" : "Project");
        header.setColumnName(2, ideas ? "Project / Track" : "Track");
        allRows.clear();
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
                const auto info = inspect(path);
                if (info.rate > 0) {
                    row.seconds = double(info.frames) / info.rate;
                    row.duration = clockTime(info.frames, info.rate);
                }
                if (!info.project.empty())
                    row.project = String(info.project);
                if (!info.track.empty())
                    row.track = String(info.track);
                if (!info.createdUTC.empty())
                    row.created = Time::fromISO8601(String(info.createdUTC));
            } catch (const std::exception &) {
                // Keep the row selectable so the tape can report a damaged recording.
            }
            if (row.created == Time{})
                row.created = File(String(path.string())).getCreationTime();
            if (row.created != Time{})
                row.date = row.created.formatted("%Y-%m-%d  %H:%M:%S");
            if (!ideas) {
                allRows.push_back(std::move(row));
                continue;
            }
            try {
                const auto info = inspect(path);
                const File mediaRoot = File(String(path.string())).getChildFile("Media");
                for (const auto &idea : readIdeas(path)) {
                    auto entry = row;
                    entry.idea = idea;
                    entry.project = (idea.favorite ? String::fromUTF8("★ ") : "") + String(idea.title);
                    entry.track = row.project + " / " + row.track;
                    entry.seconds = double(idea.range.end - idea.range.first) / info.rate;
                    entry.duration = clockTime(idea.range.end - idea.range.first, info.rate);
                    entry.search = entry.project + " " + entry.track + " " + String(idea.tags);
                    for (const auto &f : mediaRoot.findChildFiles(File::findFiles, false, "*.json")) {
                        auto meta = JSON::parse(f);
                        const auto frame = Frame(meta.getProperty("frame", meta.getProperty("requestFrame", -1)));
                        if ((frame >= idea.range.first && frame < idea.range.end) ||
                            std::find(idea.assets.begin(), idea.assets.end(), meta["id"].toString().toStdString()) != idea.assets.end())
                            entry.search += " " + meta["source"].toString() + " " + meta["application"].toString();
                    }
                    allRows.push_back(std::move(entry));
                }
            } catch (const std::exception &) {}
        }
        filter();
        resized();
        enterModalState(false);
        toFront(false);
        if (shelfMode) search.grabKeyboardFocus(); else table.grabKeyboardFocus();
    }
    void dismiss() {
        setVisible(false);
        exitModalState(0);
    }
    void recordingDeleted(const sketch::Path &path, const sketch::Path &selected) {
        current = selected;
        std::erase_if(allRows, [&](const Row &row) { return row.path == path; });
        showError({});
        filter();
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
        if (!shelfMode) {
            top.removeFromRight(8);
            preferences.setBounds(top.removeFromRight(82));
        }
        heading.setBounds(top);
        area.removeFromTop(8);
        if (shelfMode) {
            auto filters = area.removeFromTop(34);
            favorites.setBounds(filters.removeFromRight(105));
            search.setBounds(filters.reduced(3));
            area.removeFromTop(8);
        }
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
    TextButton markBack{"MARK -10"}, markAhead{"MARK +2"}, backConfig{String::fromUTF8("▾")}, aheadConfig{String::fromUTF8("▾")};
    TextButton undo{"Undo"}, redo{"Redo"}, previousMark{"Previous"}, nextMark{"Next"}, previewMark{"Preview Mark"};
    TextButton idea{"Save as Idea"}, shelf{"Infinity Shelf"}, editIdeaButton{"Edit Idea"};
    std::optional<Idea> currentIdea;
    CapturePanel capture;
    TextButton snapshotButton{"SNAPSHOT"}, captureDisclosure{String::fromUTF8("▸ Video & Capture")};
    Label captureStatus;
    bool captureOpen = false;
    bool expandedHeight = false;
    int beforeCaptureHeight = 600;
    Label markCount;
    std::vector<Marker> scheduled;
    bool refreshEdits = true;
    TextButton folder{"Folder..."}, open{"Stored Recordings"}, save{"Save Selection"};
    TextButton drag{"Drag Audio into Project"}, timecode{"Default start 01:00:00"};
    TextButton freeRecord{"Free Record"}, captureAction{"Arm"}, newRecording{"New Recording"};
    TrashButton trash;
    TextButton follow{"Follow Transport"}, settingsButton{"Settings"}, markersButton{"Markers"};
    std::unique_ptr<AlertWindow> markerDialog;
    ToggleButton dontAskAgain{"Don't ask me again"};
    std::unique_ptr<AlertWindow> deleteDialog;
    SettingsPage settingsPage;
    RecordingsTable recordings;
    Label settingsTitle, originTitle, originHelp, folderTitle, folderPath, lengthTitle, lengthHelp;
    Label triggersTitle;
    ToggleButton markerSpace{"Space in preview"};
    ToggleButton dontAskDelete{"Don't ask before deleting recordings"};
    TextButton markerHotkey{String::fromUTF8("Assign hotkey…")}, clearHotkey{"Clear"};
    ComboBox markerMidi;
    Array<MidiDeviceInfo> midiDevices;
    bool learningHotkey = false;
    bool settingsOpen = false;
    bool returnToRecordings = false;
    ComboBox selectionMode;
    TooltipWindow tooltips{this};
    TextEditor label, session, maximumLength;
    Slider gain;
    Label title, state, time, musical, track, detail, gainText, recordingRemaining;
    InputMeter meter;
    TransportButton record{TransportKey::record, "Record"}, first{TransportKey::first, "Selection start"},
        back{TransportKey::back, "Back 5 seconds"}, play{TransportKey::play, "Play selection"},
        pause{TransportKey::pause, "Pause preview"}, stop{TransportKey::stop, "Stop"},
        forward{TransportKey::forward, "Forward 5 seconds"}, last{TransportKey::last, "Selection end"};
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
        auto r = selection();
        if (r.end <= r.first)
            return;
        target = std::clamp(target, r.first, r.end);
        bool resume = t.preview.playing && !t.preview.paused;
        if (resume && target < r.end)
            t.preview.play(t.selected, wave.info, r, target);
        else {
            t.preview.stop();
            t.preview.position = target;
        }
        wave.refresh();
    }
    sketch::Range previewRangeAt(Frame target) const {
        const auto r = selection();
        return target >= 0 && (target < r.first || target >= r.end)
                   ? sketch::Range{0, wave.info.frames} : r;
    }
    void cueTape(Frame target) {
        std::lock_guard lock(t.controls);
        target = std::clamp<Frame>(target, 0, wave.info.frames);
        const auto r = previewRangeAt(target);
        if (t.preview.playing && target < r.end) {
            const bool paused = t.preview.paused;
            t.preview.play(t.selected, wave.info, r, target);
            t.preview.paused = paused;
        } else {
            t.preview.stop();
            t.preview.position = target;
        }
        invalidate();
        wave.centreOnPlayhead();
        wave.refresh();
    }
    void jumpToMarker(Frame target) {
        std::lock_guard lock(t.controls);
        target = std::clamp<Frame>(target, 0, wave.info.frames);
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
        actions.addItem("Preview passage", onMarker([](Editor &editor, const Marker &item, const sketch::Path &) {
            editor.previewPassage(item.frame);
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
        return actions;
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
        for (const auto &marker : scheduled) {
            const auto status = MarkState(marker.status);
            const auto title = String(marker.name) + (status == MarkState::pending ? String::fromUTF8(" · Pending at ") +
                timelineTime(marker.frame, wave.info.rate) : status == MarkState::unresolved ?
                String::fromUTF8(" · Target not reached") : String::fromUTF8(" · Canceled"));
            if (status == MarkState::pending) {
                menu.addItem(title + " (Cancel)", [safe = Component::SafePointer<Editor>(this), source, id = marker.id] {
                    if (!safe) return;
                    try {
                        cancelMarker(source, id);
                        safe->refreshEdits = true;
                        safe->message = "Scheduled marker canceled";
                    } catch (const std::exception &e) { safe->message = e.what(); }
                    safe->update();
                });
            } else menu.addItem(title, false, false, nullptr);
        }
        if (wave.visibleMarks.empty() && scheduled.empty()) menu.addItem("No markers", false, false, nullptr);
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
    void markNow(int measures = 0) {
        try {
            if (const auto result = t.addShiftedMarker(measures)) {
                message = result->state == MarkState::pending ? "Pending at ~" : "Marker saved at ";
                message += timelineTime(result->frame, wave.info.rate > 0 ? wave.info.rate : t.settings.rate, 3);
                if (result->clamped) message += String::fromUTF8(" · Start of tape");
                if (measures && result->source != TimingSource::host) message += String::fromUTF8(" · Estimated timing");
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
    void configureOffset(bool positive) {
        PopupMenu menu;
        for (int n : {1, 2, 3, 4, 6, 8, 10, 12, 16, 24, 32, 64})
            menu.addItem(n, String(n) + (n == 1 ? " measure" : " measures"), true,
                         n == (positive ? t.forwardMeasures : t.backwardMeasures));
        auto *button = positive ? &aheadConfig : &backConfig;
        menu.addSeparator();
        menu.addItem(100, String::fromUTF8("Fallback tempo and meter…"));
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(button).withParentComponent(this),
            [safe = Component::SafePointer<Editor>(this), positive](int n) {
                if (!safe || !n) return;
                if (n == 100) { safe->editFallback(); return; }
                std::lock_guard lock(safe->t.controls);
                (positive ? safe->t.forwardMeasures : safe->t.backwardMeasures) = n;
                safe->update();
            });
    }
    void editFallback() {
        if (markerDialog) return;
        markerDialog = std::make_unique<AlertWindow>("Fallback tempo and meter",
            "Used for new tapes when Logic has no musical timing.", MessageBoxIconType::NoIcon);
        auto *dialog = markerDialog.get();
        addChildComponent(*dialog);
        dialog->addTextEditor("bpm", String(t.settings.fallbackTempo, 2), "BPM");
        dialog->addTextEditor("meter", String(t.settings.fallbackNumerator) + "/" +
                              String(t.settings.fallbackDenominator), "Time signature");
        dialog->addButton("Save", 1, KeyPress(KeyPress::returnKey));
        dialog->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
        dialog->setCentrePosition(getLocalBounds().getCentre());
        dialog->enterModalState(false, ModalCallbackFunction::create(
            [safe = Component::SafePointer<Editor>(this)](int result) {
                if (!safe) return;
                auto dismissed = std::move(safe->markerDialog);
                if (result != 1) return;
                const auto text = dismissed->getTextEditorContents("bpm").trim();
                const auto meter = StringArray::fromTokens(dismissed->getTextEditorContents("meter").trim(), "/", "");
                const auto bpm = text.getDoubleValue();
                const auto n = meter.size() == 2 ? meter[0].getIntValue() : 0;
                const auto d = meter.size() == 2 ? meter[1].getIntValue() : 0;
                if (!(bpm >= 20 && bpm <= 400) || !text.containsOnly("0123456789.") ||
                    n < 1 || n > 32 || d < 1 || d > 32 || (d & (d - 1))) {
                    safe->message = String::fromUTF8("Use 20–400 BPM and a meter such as 4/4 or 6/8");
                } else {
                    safe->t.settings.fallbackTempo = bpm;
                    safe->t.settings.fallbackNumerator = n;
                    safe->t.settings.fallbackDenominator = d;
                    safe->message = "Fallback timing saved for new tapes";
                }
                safe->update();
            }));
        dialog->getTextEditor("bpm")->grabKeyboardFocus();
    }
    void navigateMarker(bool forward) {
        const auto cursor = t.playhead();
        Frame nearest = forward ? INT64_MAX : -1;
        for (const auto &m : wave.overviewMarks)
            if (forward ? m.frame > cursor && m.frame < nearest : m.frame < cursor && m.frame > nearest)
                nearest = m.frame;
        if (nearest != -1 && nearest != INT64_MAX) jumpToMarker(nearest);
    }
    void previewPassage(Frame at) {
        if (t.recordingEngaged() || wave.info.rate != t.getSampleRate() || wave.info.frames <= 0) return;
        const auto cycle = passage(loaded, at, false);
        if (cycle.cycle && !cycle.pending && cycle.range.end > cycle.range.first)
            t.range = cycle.range;
        else {
            auto map = readMusicalMap(loaded);
            t.range = {shiftMeasures(map, wave.info.rate, at, -2).frame,
                       std::min(wave.info.frames, shiftMeasures(map, wave.info.rate, at, 2).frame)};
        }
        if (t.range.end <= t.range.first) return;
        t.pin = -1;
        invalidate();
        t.preview.play(loaded, wave.info, t.range, t.range.first);
        message = "Marker preview";
        update();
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
    void editIdea(std::optional<Idea> existing = {}) {
        if (markerDialog || loaded.empty()) return;
        const auto range = selection();
        if (range.end <= range.first) return;
        markerDialog = std::make_unique<AlertWindow>(existing ? "Edit Idea" : "Save as Idea",
            "Save the selected range as a reference to the original tape.", MessageBoxIconType::NoIcon);
        auto *dialog = markerDialog.get();
        addChildComponent(*dialog);
        dialog->addTextEditor("title", existing ? String(existing->title) : "", "Title");
        dialog->addTextEditor("tags", existing ? String(existing->tags) : "", "Tags (comma separated)");
        dialog->addComboBox("favorite", {"No", "Yes"}, "Favorite");
        dialog->getComboBoxComponent("favorite")->setSelectedId(existing && existing->favorite ? 2 : 1);
        dialog->addButton("Save", 1, KeyPress(KeyPress::returnKey));
        dialog->addButton("Cancel", 0, KeyPress(KeyPress::escapeKey));
        dialog->setCentrePosition(getLocalBounds().getCentre());
        dialog->enterModalState(false, ModalCallbackFunction::create(
            [safe = Component::SafePointer<Editor>(this), path = loaded, range, existing](int result) {
                if (!safe) return;
                auto dismissed = std::move(safe->markerDialog);
                if (result != 1) return;
                try {
                    saveIdea(path, range, dismissed->getTextEditorContents("title").trim().toStdString(),
                             dismissed->getTextEditorContents("tags").trim().toStdString(),
                             dismissed->getComboBoxComponent("favorite")->getSelectedId() == 2,
                             existing ? existing->id : std::string{});
                    safe->message = "Idea saved";
                    safe->refreshEdits = true;
                } catch (const std::exception &e) { safe->message = e.what(); }
                safe->update();
            }));
        dialog->getTextEditor("title")->grabKeyboardFocus();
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
        auto st = t.recorder.status();
        static const char *names[] = {"Stopped", "Armed", "Recording", "Waiting", "Error"};
        const bool audition = !t.recordingEngaged() && t.preview.playing;
        state.setText(audition ? (t.preview.paused ? "Paused" : "Playing") : names[int(st)], dontSendNotification);
        state.setColour(Label::textColourId, st == Status::error ? red : audition ? blue
                                            : st == Status::recording || st == Status::waiting ? amber : mint);
        record.setToggleState(t.recordingEngaged(), dontSendNotification);
        record.setTooltip(t.recordingEngaged() ? (t.settings.follow ? "Disarm Recording" : "Stop recording")
                          : t.settings.follow ? "Arm capture"
                                              : "Start capture");

        bool active = t.recorder.busy();
        const bool engaged = t.recordingEngaged();
        follow.setEnabled(!engaged);
        freeRecord.setEnabled(!engaged);
        follow.setToggleState(t.settings.follow, dontSendNotification);
        freeRecord.setToggleState(!t.settings.follow, dontSendNotification);
        captureAction.setButtonText(engaged ? (t.settings.follow ? "Disarm Recording" : "Stop")
                                           : (t.settings.follow ? "Arm" : "Record"));
        captureAction.setTooltip(engaged ? "Stop capturing; keep this tape ready to resume"
                                        : "Continue this tape, or start recording if there is no current tape");
        newRecording.setTooltip("Start a new tape with the current recording mode");
        const bool controlsVisible = !settingsOpen;
        const bool canTrash = controlsVisible && !engaged && !t.selected.empty();
        trash.setVisible(canTrash);
        trash.setEnabled(canTrash && !(job.valid() && preparedSource == t.selected));
        capture.setVisible(controlsVisible && captureOpen);
        capture.selectIdea(currentIdea);
        capture.tick();
        wave.snapshots = capture.snapshotPositions();
        captureStatus.setText(captureOpen ? String() : capture.compactStatus(), dontSendNotification);
        captureStatus.setTooltip(capture.compactStatus());
        snapshotButton.setEnabled(!t.selected.empty());
        bool layoutChanged = follow.isVisible() != (controlsVisible && !engaged);
        follow.setVisible(controlsVisible && !engaged);
        freeRecord.setVisible(controlsVisible && !engaged);
        if (!label.hasKeyboardFocus(true) && t.settings.label.empty())
            label.setText(t.hostName.empty() ? "Track" : String(t.hostName), false);
        if (!session.hasKeyboardFocus(true) && t.settings.sessionLabel.empty())
            session.setText("Untitled Project", false);
        if (layoutChanged) resized();
        folderPath.setText(String(t.settings.root.string()), dontSendNotification);
        folderPath.setTooltip(String(t.settings.root.string()));
        maximumLength.setEnabled(!active);
        folder.setEnabled(!active);
        mark.setEnabled((t.recorder.capturing() && t.recorder.elapsed() > 0) ||
                        (!t.selected.empty() && wave.info.frames > 0));
        mark.showSpaceShortcut(canMarkWithSpace());
        play.setToggleState(t.preview.playing && !t.preview.paused, dontSendNotification);
        pause.setToggleState(t.preview.playing && t.preview.paused, dontSendNotification);
        loop.setToggleState(t.preview.loop, dontSendNotification);
        track.setText(t.hostName.empty() ? "Track" : String(t.hostName), dontSendNotification);
        if (t.selected != loaded) {
            loaded = t.selected;
            currentIdea.reset();
            page = 0;
            wave.info = {};
            wave.view = {};
            wave.visibleMarks.clear();
            wave.overviewMarks.clear();
            overviewMarkerBytes = 0;
            refreshEdits = true;
            scheduled.clear();
            try { if (!loaded.empty()) recoverPendingMarks(loaded); } catch (const std::exception &) {}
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
                    scheduled = pendingMarkers(loaded);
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
            wave.refresh();
        } catch (const std::exception &e) {
            if (!active)
                message = String(e.what()) + "  |  Choose the recording folder in Settings, then select a Stored Recording";
        }
        const bool hasTape = !loaded.empty() && wave.info.frames > 0;
        markBack.setEnabled(mark.isEnabled());
        markAhead.setEnabled(engaged && t.selected == t.recorder.folder() && t.recorder.elapsed() > 0);
        markBack.setButtonText("MARK -" + String(t.backwardMeasures));
        markAhead.setButtonText("MARK +" + String(t.forwardMeasures));
        undo.setButtonText(engaged ? "Undo Last Mark" : "Undo");
        for (auto *c : std::initializer_list<Component *>{&first, &back, &play, &pause, &forward, &last,
                                                         &loop, &gain, &gainText, &previousMark, &nextMark, &previewMark,
                                                         &redo, &idea, &editIdeaButton})
            c->setVisible(controlsVisible && !engaged);
        if (!hasTape) { undo.setEnabled(false); redo.setEnabled(false); }
        previousMark.setEnabled(!wave.overviewMarks.empty());
        nextMark.setEnabled(!wave.overviewMarks.empty());
        previewMark.setEnabled(hasTape);
        idea.setEnabled(selection().end > selection().first);
        editIdeaButton.setEnabled(currentIdea.has_value() && idea.isEnabled());
        int waiting = 0, unresolved = 0;
        for (const auto &m : scheduled) {
            waiting += m.status == int(MarkState::pending);
            unresolved += m.status == int(MarkState::unresolved);
        }
        markCount.setText(String(wave.overviewMarks.size()) + " marks" +
                          (waiting ? String::fromUTF8(" · ") + String(waiting) + " pending" : "") +
                          (unresolved ? String::fromUTF8(" · ") + String(unresolved) + " not reached" : ""), dontSendNotification);
        timecode.setButtonText("Default start " + originLabel(t.timecodeOrigin));
        timecode.setEnabled(!job.valid());
        auto rate = wave.info.rate;
        auto frames = active ? t.recorder.elapsed() : wave.info.frames;
        String counter = clockTime(frames, active ? t.settings.rate : rate);
        String remaining;
        if (active && t.minutes > 0)
            remaining = clockTime(std::max<Frame>(0, std::llround(t.minutes * 60 * t.settings.rate) - frames),
                                  t.settings.rate) + " left";
        recordingRemaining.setText(remaining, dontSendNotification);
        time.setText(counter, dontSendNotification);
        double ppq = t.beat.load(), down = t.bar.load();
        int den = t.meterDen.load();
        musical.setText(
            std::isfinite(ppq)
                ? ("PPQ " + String(ppq, 2) +
                   (std::isfinite(down) && den > 0 ? "   Beat " + String(1 + (ppq - down) * den / 4, 2) : ""))
                : "",
            dontSendNotification);
        detail.setText(st == Status::error    ? String(t.recorder.error())
                       : !t.markerError.empty() ? String(t.markerError)
                       : t.preview.readFailed ? "Preview read failed"
                                              : message,
                       dontSendNotification);
        bool playable = selection().end > selection().first && wave.info.rate == t.getSampleRate();
        for (auto *button : {&first, &back, &play, &forward, &last})
            button->setEnabled(playable && !t.recordingEngaged());
        pause.setEnabled(t.preview.playing && !t.recordingEngaged());
        loop.setEnabled(!t.recordingEngaged());
        gain.setEnabled(!t.recordingEngaged());
        stop.setEnabled(t.recordingEngaged() || t.preview.playing || t.preview.position >= 0);
        if (wave.surface.isVisible() && (t.range.first != selectionAtStart.first ||
                                         t.range.end != selectionAtStart.end || t.pin != preparedPin))
            invalidate();
        drag.setEnabled(wave.surface.isVisible() ||
                        (!pending && !job.valid() && selection().end > selection().first));
        save.setEnabled(!pending && !job.valid() && selection().end > selection().first);
    }

  public:
    explicit Editor(Tape &p) : AudioProcessorEditor(p), t(p), wave(p), capture(p), meter(p) {
        setLookAndFeel(&theme);
        setWantsKeyboardFocus(true);
        setResizable(true, true);
        setResizeLimits(740, 480, 1280, 860);
        show(wave, title, state, time, musical, track, detail, record, mark, open, first, back,
             play, pause, stop, forward, last, loop, publisher, save, drag, follow, freeRecord, captureAction, newRecording, settingsButton,
             markersButton, label, session, gain, meter, gainText, selectionMode,
             recordingRemaining, markBack, markAhead, backConfig, aheadConfig, undo, redo, previousMark,
             nextMark, previewMark, markCount, idea, shelf, editIdeaButton, snapshotButton,
             captureDisclosure, captureStatus, trash);
        addChildComponent(capture);
        captureStatus.setColour(Label::textColourId, muted);
        captureStatus.setFont(FontOptions(13.f));
        snapshotButton.setTooltip("Save a desktop, region, or window screenshot to this tape");
        snapshotButton.onClick = [this] { capture.snapshot(); update(); };
        captureDisclosure.onClick = [this] {
            captureOpen = !captureOpen;
            capture.expanded(captureOpen);
            captureDisclosure.setButtonText(String::fromUTF8(captureOpen ? "▾ Video & Capture" : "▸ Video & Capture"));
            if (captureOpen && getHeight() < 720) {
                beforeCaptureHeight = getHeight();
                setSize(getWidth(), std::min(860, getHeight() + 185));
                expandedHeight = true;
            } else if (!captureOpen && expandedHeight) {
                setSize(getWidth(), beforeCaptureHeight);
                expandedHeight = false;
            }
            resized();
            update();
        };
        gainText.setText("Level", dontSendNotification);
        title.setText("Sketch Tape", dontSendNotification);
        title.setFont(FontOptions(24.f, Font::bold));
        time.setFont(FontOptions(Font::getDefaultMonospacedFontName(), 22.f, Font::plain));
        mark.setColour(TextButton::buttonColourId, amber);
        mark.setColour(TextButton::textColourOffId, background);
        record.onClick = [this] {
            t.toggleRecording();
            message.clear();
            update();
        };
        captureAction.onClick = record.onClick;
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
        captureAction.setTitle("Recording action");
        newRecording.setTitle("New Recording");
        mark.onClick = [this] { markNow(); };
        markBack.setTitle("Backward marker");
        markAhead.setTitle("Forward marker");
        markBack.onClick = [this] { markNow(-t.backwardMeasures); };
        markAhead.onClick = [this] { markNow(t.forwardMeasures); };
        backConfig.onClick = [this] { configureOffset(false); };
        aheadConfig.onClick = [this] { configureOffset(true); };
        backConfig.setTooltip("Set backward offset in measures");
        aheadConfig.setTooltip("Set forward offset in measures");
        undo.onClick = [this] { history(false); };
        redo.onClick = [this] { history(true); };
        previousMark.onClick = [this] { navigateMarker(false); };
        nextMark.onClick = [this] { navigateMarker(true); };
        previewMark.onClick = [this] { previewPassage(t.playhead()); };
        idea.onClick = [this] { editIdea(); };
        editIdeaButton.onClick = [this] {
            if (!currentIdea) return;
            try {
                for (const auto &item : readIdeas(loaded)) {
                    if (item.id != currentIdea->id) continue;
                    editIdea(item);
                    return;
                }
                currentIdea.reset();
                message = "This Idea is no longer saved";
                update();
            } catch (const std::exception &e) { message = e.what(); update(); }
        };
        shelf.onClick = [this] { recordings.open(t.settings.root, t.selected, true); };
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
        addChildComponent(recordings);
        open.onClick = [this] {
            sketch::Path root, selected;
            {
                std::lock_guard lock(t.controls);
                root = t.settings.root;
                selected = t.selected;
            }
            recordings.open(root, selected);
        };
        recordings.onSelect = [this](const sketch::Path &path) {
            std::lock_guard lock(t.controls);
            t.preview.stop();
            t.selected = path;
            currentIdea.reset();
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
        recordings.onIdea = [this](const sketch::Path &path, const Idea &item) {
            std::lock_guard lock(t.controls);
            try {
                t.preview.stop();
                t.selected = path;
                t.range = item.range;
                t.pin = -1;
                invalidate();
                update();
                currentIdea = item;
                t.preview.position = item.range.first;
                if (!t.recordingEngaged() && wave.info.rate == t.getSampleRate())
                    t.preview.play(path, wave.info, item.range, item.range.first);
                message = String(item.title);
            } catch (const std::exception &e) { message = e.what(); }
            update();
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
        gain.setRange(0, 1, .01);
        gain.setValue(t.preview.gain.load());
        gain.setTitle("Preview level");
        gain.setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
        gain.onValueChange = [this] { t.preview.gain = float(gain.getValue()); };

        selectionMode.addItem("Measures", 1);
        selectionMode.addItem("Time", 2);
        selectionMode.setSelectedId(1, dontSendNotification);
        selectionMode.setTitle("Waveform selection units");
        selectionMode.setTooltip("Measures snaps selection edges to available measure starts.\n"
                                 "~ indicates an estimated measure number. Time shows elapsed tape time and "
                                 "allows free selection.");
        selectionMode.onChange = [this] { wave.setMeasureMode(selectionMode.getSelectedId() == 1); };
        wave.changed = [this] {
            invalidate();
            message = timelineTime(t.range.first, wave.info.rate) + " - " +
                      timelineTime(t.range.end, wave.info.rate) + "  |  " +
                      timelineTime(t.range.end - t.range.first, wave.info.rate);
        };
        wave.seek = [this](Frame f) { cueTape(f); };
        wave.jump = [this](Frame frame) { jumpToMarker(frame); };
        wave.showSnapshot = [this](const String &id) {
            if (!captureOpen) captureDisclosure.onClick();
            capture.showSnapshot(id);
            update();
        };
        wave.markerMenu = [this](const Marker &marker, Point<int> position) { showMarkerMenu(marker, position); };
        markersButton.onClick = [this] { showMarkers(); };
        first.onClick = [this] { seekTo(selection().first); };
        last.onClick = [this] { seekTo(selection().end); };
        auto skip = [this](int direction) {
            seekTo(std::max(selection().first, t.preview.position.load()) +
                   std::llround(direction * 5 * wave.info.rate));
        };
        back.onClick = [skip] { skip(-1); };
        forward.onClick = [skip] { skip(1); };
        play.onClick = [this] {
            if (t.preview.playing)
                t.preview.paused = false;
            else if (t.preview.position < wave.info.frames)
                t.preview.play(t.selected, wave.info, previewRangeAt(t.playhead()), t.playhead());
            update();
        };
        pause.onClick = [this] {
            if (t.preview.playing)
                t.preview.paused = !t.preview.paused;
            update();
        };
        stop.onClick = [this] {
            std::lock_guard lock(t.controls);
            const auto head = t.playhead();
            if (t.recordingEngaged())
                t.toggleRecording();
            t.preview.stop();
            t.preview.position = head;
            update();
        };
        loop.onClick = [this] { t.preview.loop = loop.getToggleState(); };
        publisher.setText("MKP WORKS", dontSendNotification);
        publisher.setColour(Label::textColourId, mint);
        publisher.setFont(FontOptions(12.f, Font::bold));
        auto exportName = [this] {
            auto r = selection();
            return filePrefix(wave.info.project.empty() ? t.settings.sessionLabel : wave.info.project,
                              wave.info.track) +
                   "_" + std::to_string(r.first) + "-" + std::to_string(r.end);
        };
        drag.onClick = [this, exportName] {
            if (wave.surface.isVisible()) {
                invalidate();
                message = "";
                return;
            }
            prepare(t.selected / "Exports" / (exportName() + "_" + uuid().substr(0, 8) + ".wav"), false);
        };
        save.onClick = [this, exportName] {
            picker = std::make_unique<FileChooser>(
                "Save Selection", File(String((t.selected / (exportName() + ".wav")).string())), "*.wav");
            picker->launchAsync(
                FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting,
                [safe = Component::SafePointer<Editor>(this)](const FileChooser &c) {
                    if (safe && c.getResult() != File())
                        safe->prepare(c.getResult().withFileExtension("wav").getFullPathName().toStdString(),
                                      true);
                });
        };
        gain.setColour(Slider::thumbColourId, mint);
        gain.setColour(Slider::trackColourId, mint.darker(.45f));
        for (auto *field : {&label, &session, &maximumLength}) {
            field->setColour(TextEditor::backgroundColourId, panel);
            field->setColour(TextEditor::outlineColourId, Colour(0xff435256));
        }
        addChildComponent(settingsPage);
        for (Component *c : std::initializer_list<Component *>{&settingsTitle, &originTitle, &originHelp,
                                                               &folderTitle, &folderPath, &folder, &timecode,
                                                               &lengthTitle, &lengthHelp, &maximumLength,
                                                               &triggersTitle, &markerSpace, &markerHotkey,
                                                               &clearHotkey, &markerMidi, &dontAskDelete})
            settingsPage.addAndMakeVisible(c);
        settingsTitle.setText("Settings", dontSendNotification);
        settingsTitle.setFont(FontOptions(24.f, Font::bold));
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
        markerHotkey.setTooltip("Assign a marker shortcut for when Sketch Tape has keyboard focus");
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
            }
            settingsOpen = !settingsOpen;
            for (auto *c : getChildren())
                if (c != &title && c != &publisher && c != &settingsButton &&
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
        recordingRemaining.setColour(Label::textColourId, muted);
        state.setFont(FontOptions(14.f, Font::bold));
        track.setColour(Label::textColourId, muted);
        musical.setColour(Label::textColourId, muted);
        detail.setColour(Label::textColourId, muted);
        time.setFont(FontOptions(Font::getDefaultMonospacedFontName(), 20.f, Font::plain));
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
        if (hasKeyboardFocus(true) && !settingsOpen && !getCurrentlyModalComponent() &&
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
            g.fillRoundedRectangle(12.f, 98.f, float(getWidth() - 24), 88.f, radius);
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
        place(r, state, 85);
        time.setJustificationType(Justification::centredRight);
        settingsButton.setBounds(r.removeFromRight(110).reduced(3, 0));
        time.setBounds(r);
        r = row(32);
        place(r, session, 140);
        place(r, label, 150);

        place(r, open, 145);
        musical.setJustificationType(Justification::centredRight);
        musical.setBounds(r);
        r = row(32);
        if (!t.recordingEngaged()) {
            place(r, follow, 140);
            place(r, freeRecord, 105);
        }
        place(r, captureAction, 110);
        place(r, newRecording, 124);
        meter.setBounds(r.removeFromLeft(24).reduced(4, 2));
        place(r, markCount, 215);
        recordingRemaining.setBounds(r);
        r = row(44);
        const int pad = (r.getWidth() - 64) / 3;
        place(r, markBack, pad);
        place(r, backConfig, 32);
        place(r, mark, pad);
        place(r, markAhead, pad);
        place(r, aheadConfig, 32);
        r = row(32);
        if (t.recordingEngaged()) {
            place(r, undo, 132);
            place(r, record, 36);
            place(r, stop, 36);
        } else {
            for (auto *button : {&first, &back, &forward, &last, &stop, &play, &record, &pause})
                place(r, *button, 32);
            place(r, loop, 112);
            place(r, gainText, 42);
            place(r, gain, 70);
            place(r, undo, 72);
            place(r, redo, 72);
            place(r, trash, 36);
        }

        auto bottom = area.removeFromBottom(80);
        area.removeFromBottom(5);
        if (captureOpen) {
            const auto height = std::clamp(area.getHeight() - 130, 90, 185);
            capture.setBounds(area.removeFromBottom(height).reduced(0, 3));
        }
        auto captureRow = area.removeFromBottom(30);
        place(captureRow, snapshotButton, 122);
        place(captureRow, captureDisclosure, 157);
        captureStatus.setBounds(captureRow);
        wave.setBounds(area.reduced(0, 4));
        r = bottom.removeFromTop(32);
        place(r, selectionMode, 106);
        place(r, markersButton, 83);
        if (!t.recordingEngaged()) {
            place(r, previousMark, 70);
            place(r, nextMark, 56);
            place(r, previewMark, 100);
            place(r, idea, 100);
        }
        place(r, shelf, 107);
        if (!t.recordingEngaged()) place(r, editIdeaButton, 85);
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
    }
};
} // namespace
AudioProcessorEditor *Tape::createEditor() {
    return new Editor(*this);
}
