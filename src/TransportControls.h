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
    void resized() override { repaint(); }
    void paint(juce::Graphics &g) override {
        g.fillAll(juce::Colour(0xff101819));
        int channels = std::clamp(tape.getTotalNumInputChannels(), 1, 2);
        const int insetX = std::max(1, juce::roundToInt(getWidth() * 0.08f));
        const int insetY = std::max(1, juce::roundToInt(getHeight() * 0.06f));
        int w = std::max(1, (getWidth() - insetX) / channels);
        const int gap = std::max(1, juce::roundToInt(getWidth() * 0.04f));
        const int band = std::max(1, (getHeight() - insetY * 2) / 16);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < 16; ++i) {
                float threshold = -60.f + (i + 1) * 3.75f;
                auto colour = i == 15   ? juce::Colour(0xfffa6659)
                              : i >= 13 ? juce::Colour(0xffe5be60)
                                        : juce::Colour(0xff68d58b);
                g.setColour((i == 15 ? clip[c] > 0 : db[c] >= threshold) ? colour : colour.withAlpha(.13f));
                int y = insetY + (15 - i) * band;
                g.fillRect(insetX / 2 + c * w, y, std::max(1, w - gap), std::max(1, band - gap));
            }
    }
};
enum class TransportKey { first, back, play, pause, stop, record, forward, last, siren };
class TransportButton final : public juce::TextButton {
    TransportKey key;
    sketch::RecordIndicator indicator = sketch::RecordIndicator::idle;
    bool flashOn = false;
    juce::Colour actionColour{sketch::ui::ink};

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
    void setActionColour(juce::Colour colour) {
        if (actionColour == colour) return;
        actionColour = colour;
        repaint();
    }
    void resized() override { repaint(); }
    void paintButton(juce::Graphics &g, bool hover, bool down) override {
        auto r = getLocalBounds().toFloat();
        const float corner = r.getHeight() * 0.16f;
        r = r.reduced(r.getHeight() * 0.04f);
        g.setColour(getToggleState() ? (key == TransportKey::record ? juce::Colour(0xff71333b)
                                                                 : juce::Colour(0xff2f665a))
                                    : down ? sketch::ui::border : hover ? sketch::ui::hover : sketch::ui::control);
        g.fillRoundedRectangle(r, corner);
        if (hasKeyboardFocus(true)) {
            g.setColour(sketch::ui::mint);
            g.drawRoundedRectangle(r, corner, std::max(1.f, getHeight() * 0.045f));
        }
        if (key == TransportKey::record) {
            paintRecord(g);
            return;
        }
        g.setColour(!isEnabled()       ? juce::Colour(0xff687375)
                    : getToggleState() ? juce::Colour(0xffa5e6bf)
                                       : juce::Colour(0xffdee7e5));
        juce::Graphics::ScopedSaveState save(g);
        const float icon = getHeight() / 32.f;
        g.addTransform(juce::AffineTransform::scale(icon, icon).translated(r.getCentreX(), r.getCentreY()));
        auto triangle = [&](float x, bool right) {
            juce::Path p;
            float d = right ? 1 : -1;
            p.addTriangle(x - 4 * d, -6, x + 5 * d, 0, x - 4 * d, 6);
            g.fillPath(p);
        };
        switch (key) {
        case TransportKey::record:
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
        case TransportKey::siren: {
            g.setColour(sketch::ui::red);
            g.fillRoundedRectangle(-6.5f, 2.6f, 13.f, 4.2f, 1.f);
            juce::Path dome;
            dome.startNewSubPath(-6.f, 3.f);
            dome.quadraticTo(-6.f, -7.2f, 0.f, -7.2f);
            dome.quadraticTo(6.f, -7.2f, 6.f, 3.f);
            dome.closeSubPath();
            g.fillPath(dome);
            g.setColour(juce::Colour(0xffffe4e6));
            g.fillEllipse(-1.7f, -3.4f, 3.4f, 2.5f);
            g.setColour(sketch::ui::red);
            g.drawLine(-8.2f, -1.2f, -6.3f, 1.1f, 1.3f);
            g.drawLine(6.3f, 1.1f, 8.2f, -1.2f, 1.3f);
            break;
        }
        }
    }

  private:
    void paintRecord(juce::Graphics &g) const {
        auto bounds = getLocalBounds().toFloat().reduced(getWidth() * 0.06f, 0);
        const float cy = bounds.getCentreY();
        const float diameter = getHeight() * 0.42f;
        juce::Rectangle<float> circle(bounds.getX(), cy - diameter * 0.5f, diameter, diameter);
        g.setColour(sketch::ui::red);
        const float stroke = std::max(1.f, getHeight() * 0.045f);
        if (indicator == sketch::RecordIndicator::recording ||
            (indicator == sketch::RecordIndicator::waiting && flashOn))
            g.fillEllipse(circle);
        else
            g.drawEllipse(circle, stroke);
        if (getToggleState())
            g.drawEllipse(circle.expanded(getHeight() * 0.08f), stroke);
        g.setColour(actionColour);
        g.setFont(juce::FontOptions(sketch::ui::scaledText(float(getHeight()), 0.42f), juce::Font::bold));
        const float gap = getWidth() * 0.04f;
        g.drawFittedText(getButtonText(), juce::roundToInt(circle.getRight() + gap), juce::roundToInt(bounds.getY()),
                         juce::roundToInt(bounds.getRight() - circle.getRight() - gap), juce::roundToInt(bounds.getHeight()),
                         juce::Justification::centredLeft, 1);
    }
};
} // namespace
