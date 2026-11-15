#pragma once
#include "Plugin.h"
#include "Theme.h"
#include "RecordingState.h"
namespace {
class InputMeter final : public juce::Component, private juce::Timer {
    Tape &tape;
    std::array<float, 2> db{-60, -60};
    std::array<int, 2> clip{};
    void timerCallback() override {
        for (int c = 0; c < 2; ++c) {
            float peak = tape.recorder.takePeak(c);
            db[c] = std::max(db[c] - 1.25f, juce::Decibels::gainToDecibels(peak, -60.f));
            clip[c] = peak >= 1.f ? 15 : std::max(0, clip[c] - 1);
        }
        repaint();
    }

  public:
    InputMeter(Tape &processor) : tape(processor) {
        setTitle("Input level");
        startTimerHz(30);
    }
    void paint(juce::Graphics &g) override {
        g.fillAll(juce::Colour(0xff101819));
        int channels = std::clamp(tape.getTotalNumInputChannels(), 1, 2);
        int w = (getWidth() - 5) / channels;
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < 16; ++i) {
                float threshold = -60.f + (i + 1) * 3.75f;
                auto colour = i == 15   ? juce::Colour(0xfffa6659)
                              : i >= 13 ? juce::Colour(0xffe5be60)
                                        : juce::Colour(0xff68d58b);
                g.setColour((i == 15 ? clip[c] > 0 : db[c] >= threshold) ? colour : colour.withAlpha(.13f));
                int y = (15 - i) * (getHeight() - 4) / 16 + 2;
                g.fillRect(2 + c * w, y, w - 1, std::max(1, (getHeight() - 4) / 16 - 1));
            }
    }
};
enum class TransportKey { first, back, play, pause, stop, record, forward, last };
class TransportButton final : public juce::TextButton {
    TransportKey key;
    sketch::RecordIndicator indicator = sketch::RecordIndicator::idle;
    bool flashOn = false;

  public:
    TransportButton(TransportKey k, const char *name) : TextButton(name), key(k) {
        setTitle(name);
        setTooltip(name);
    }
    void setRecordIndicator(sketch::RecordIndicator value, bool phase) {
        if (indicator == value && flashOn == phase) return;
        indicator = value;
        flashOn = phase;
        repaint();
    }
    void paintButton(juce::Graphics &g, bool hover, bool down) override {
        auto r = getLocalBounds().toFloat().reduced(1);
        g.setColour(getToggleState() ? (key == TransportKey::record ? juce::Colour(0xff71333b)
                                                                 : juce::Colour(0xff2f665a))
                                    : down ? sketch::ui::border : hover ? sketch::ui::hover : sketch::ui::control);
        g.fillRoundedRectangle(r, sketch::ui::radius);
        if (hasKeyboardFocus(true)) {
            g.setColour(sketch::ui::mint);
            g.drawRoundedRectangle(r, sketch::ui::radius, 1.5f);
        }
        g.setColour(!isEnabled()       ? juce::Colour(0xff687375)
                    : getToggleState() ? juce::Colour(0xffa5e6bf)
                                       : juce::Colour(0xffdee7e5));
        juce::Graphics::ScopedSaveState save(g);
        g.addTransform(juce::AffineTransform::translation(r.getCentreX(), r.getCentreY()));
        auto triangle = [&](float x, bool right) {
            juce::Path p;
            float d = right ? 1 : -1;
            p.addTriangle(x - 4 * d, -6, x + 5 * d, 0, x - 4 * d, 6);
            g.fillPath(p);
        };
        switch (key) {
        case TransportKey::record:
            g.setColour(sketch::ui::red);
            if (indicator == sketch::RecordIndicator::recording ||
                (indicator == sketch::RecordIndicator::waiting && flashOn))
                g.fillEllipse(-8, -8, 16, 16);
            else
                g.drawEllipse(-8, -8, 16, 16, 1.5f);
            if (getToggleState())
                g.drawEllipse(-11, -11, 22, 22, 1.5f);
            break;
        case TransportKey::play:
            triangle(0, true);
            break;
        case TransportKey::stop:
            g.fillRoundedRectangle(-5, -5, 10, 10, 1);
            break;
        case TransportKey::pause:
            g.fillRect(-5, -6, 3, 12);
            g.fillRect(2, -6, 3, 12);
            break;
        case TransportKey::first:
            g.fillRect(-7, -6, 2, 12);
            triangle(1, false);
            break;
        case TransportKey::last:
            g.fillRect(5, -6, 2, 12);
            triangle(-1, true);
            break;
        case TransportKey::back:
            triangle(-4, false);
            triangle(4, false);
            break;
        case TransportKey::forward:
            triangle(-4, true);
            triangle(4, true);
            break;
        }
    }
};
} // namespace
