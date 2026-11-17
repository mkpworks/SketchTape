#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
namespace sketch::ui {
inline const juce::Colour background{0xff141a1f}, panel{0xff253139}, leader{0xff1a140f}, control{0xff34444e},
    hover{0xff435965}, border{0xff4b5560}, ink{0xffedf0f3}, muted{0xffa8b2bd},
    mint{0xff9ad5bc}, amber{0xfff5c77f}, blue{0xff70d8ff}, red{0xffff6268};
inline constexpr float waveRulerPortion = 0.14f, waveOverviewPortion = 0.085f, waveOverviewRulerPortion = 0.06f;
inline int scaledBand(int length, float portion) {
    return std::max(1, juce::roundToInt(float(length) * portion));
}
inline int waveRuler(int height) { return scaledBand(height, waveRulerPortion); }
inline int waveOverview(int height) { return scaledBand(height, waveOverviewPortion); }
inline int waveOverviewRuler(int height) { return scaledBand(height, waveOverviewRulerPortion); }
inline int waveOverviewTop(int height) { return height - waveOverview(height) - waveOverviewRuler(height); }
inline int wavePlayheadSampleY(int height) {
    const int top = waveRuler(height);
    const int bottom = waveOverviewTop(height);
    return top + std::max(1, (bottom - top) / 5);
}
inline int waveOverviewHitY(int height) {
    return waveOverviewTop(height) + std::max(1, waveOverview(height) / 2);
}
inline int waveOverviewBorderY(int height) { return waveOverviewTop(height) + 1; }
inline int waveOverviewTickY(int height) {
    const int top = waveOverviewTop(height) + waveOverview(height);
    return top + std::max(1, waveOverviewRuler(height) / 6);
}
inline float scaledText(float height, float portion = 0.62f) {
    return std::max(1.f, height * portion);
}

/// Window-driven type scale. Control fonts may still use local height; menus, alerts, and other
/// detached surfaces must use these sizes so they track the editor window, not a tall child view.
struct TypeScale {
    float windowWidth = 960.f;
    float windowHeight = 600.f;

    float reference() const {
        // Prefer height; clamp so tiny/huge windows stay readable.
        return std::clamp(windowHeight, 420.f, 1600.f);
    }
    float body() const { return scaledText(reference(), 0.022f); }
    float menu() const { return scaledText(reference(), 0.024f); }
    float title() const { return scaledText(reference(), 0.028f); }
    float alertMessage() const { return scaledText(reference(), 0.020f); }
    float alertTitle() const { return scaledText(reference(), 0.026f); }
    int alertButtonHeight() const { return scaledBand(int(reference()), 0.045f); }
    int menuItemHeight() const { return juce::roundToInt(menu() * 1.85f); }

    void setWindowSize(int width, int height) {
        windowWidth = float(std::max(1, width));
        windowHeight = float(std::max(1, height));
    }
};

class Theme final : public juce::LookAndFeel_V4 {
  public:
    TypeScale type;

    Theme() {
        setColour(juce::Label::textColourId, ink);
        setColour(juce::TextButton::textColourOffId, ink);
        setColour(juce::TextButton::textColourOnId, mint);
        setColour(juce::ComboBox::textColourId, ink);
        setColour(juce::ComboBox::backgroundColourId, control);
        setColour(juce::ComboBox::outlineColourId, border);
        setColour(juce::PopupMenu::backgroundColourId, panel);
        setColour(juce::PopupMenu::textColourId, ink);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, hover);
        setColour(juce::PopupMenu::highlightedTextColourId, ink);
        setColour(juce::ToggleButton::textColourId, ink);
        setColour(juce::ToggleButton::tickColourId, mint);
        setColour(juce::ToggleButton::tickDisabledColourId, border);
        setColour(juce::TextEditor::textColourId, ink);
        setColour(juce::TextEditor::focusedOutlineColourId, mint);
        setColour(juce::Slider::backgroundColourId, control);
        setColour(juce::TooltipWindow::backgroundColourId, control);
        setColour(juce::TooltipWindow::textColourId, ink);
    }

    void setWindowSize(int width, int height) { type.setWindowSize(width, height); }

    juce::Font getTextButtonFont(juce::TextButton &b, int buttonHeight) override {
        const float h = buttonHeight > 0 ? float(buttonHeight) : float(b.getHeight());
        return juce::FontOptions(scaledText(h, 0.42f), juce::Font::bold);
    }
    juce::Font getComboBoxFont(juce::ComboBox &box) override {
        return juce::FontOptions(scaledText(float(box.getHeight()), 0.48f));
    }
    juce::Font getLabelFont(juce::Label &l) override { return l.getFont(); }
    juce::Font getPopupMenuFont() override {
        // Never key off the focused child (e.g. the tall waveform). Menus follow the editor window.
        return juce::FontOptions(type.menu());
    }
    void getIdealPopupMenuItemSize(const juce::String &text, bool isSeparator, int,
                                   int &idealWidth, int &idealHeight) override {
        if (isSeparator) {
            idealWidth = 50;
            idealHeight = juce::roundToInt(type.menu() * 0.55f);
            return;
        }
        const auto font = getPopupMenuFont();
        idealHeight = type.menuItemHeight();
        idealWidth = juce::GlyphArrangement::getStringWidthInt(font, text) + juce::roundToInt(type.menu() * 2.4f);
    }
    juce::Font getAlertWindowTitleFont() override {
        return juce::FontOptions(type.alertTitle(), juce::Font::bold);
    }
    juce::Font getAlertWindowMessageFont() override {
        return juce::FontOptions(type.alertMessage(), juce::Font::plain);
    }
    juce::Font getAlertWindowFont() override {
        return juce::FontOptions(type.alertMessage(), juce::Font::plain);
    }
    int getAlertWindowButtonHeight() override { return type.alertButtonHeight(); }
    void drawToggleButton(juce::Graphics &g, juce::ToggleButton &button, bool highlighted, bool down) override {
        const float fontSize = scaledText(float(button.getHeight()), 0.62f);
        const float tick = fontSize * 1.05f;
        const float x = float(button.getHeight()) * 0.12f;
        drawTickBox(g, button, x, (float(button.getHeight()) - tick) * 0.5f, tick, tick, button.getToggleState(),
                    button.isEnabled(), highlighted, down);
        g.setColour(button.findColour(juce::ToggleButton::textColourId));
        g.setFont(juce::FontOptions(fontSize));
        if (!button.isEnabled())
            g.setOpacity(0.5f);
        g.drawFittedText(button.getButtonText(),
                         button.getLocalBounds().withTrimmedLeft(juce::roundToInt(x + tick + x)).withTrimmedRight(juce::roundToInt(x)),
                         juce::Justification::centredLeft, 2);
    }
    void drawButtonBackground(juce::Graphics &g, juce::Button &b, const juce::Colour &, bool over,
                              bool down) override {
        auto r = b.getLocalBounds().toFloat();
        r = r.reduced(r.getHeight() * 0.02f);
        const float corner = r.getHeight() * 0.16f;
        auto fill = down ? border : over ? hover : control;
        if (b.getTitle() == "Recording mode" || b.getTitle() == "Free recording mode")
            fill = b.getToggleState() ? juce::Colour(0xff2f665a) : control;
        g.setColour(fill.withAlpha(b.isEnabled() ? 1.f : .55f));
        g.fillRoundedRectangle(r, corner);
        if (b.hasKeyboardFocus(true)) {
            g.setColour(mint);
            g.drawRoundedRectangle(r, corner, std::max(1.f, r.getHeight() * 0.045f));
        }
    }
    void drawComboBox(juce::Graphics &g, int w, int h, bool down, int, int, int, int,
                      juce::ComboBox &box) override {
        auto r = box.getLocalBounds().toFloat().reduced(float(h) * 0.02f);
        const float corner = r.getHeight() * 0.16f;
        g.setColour(down || box.isMouseOver() ? hover : control);
        g.fillRoundedRectangle(r, corner);
        if (box.hasKeyboardFocus(true)) {
            g.setColour(mint);
            g.drawRoundedRectangle(r, corner, std::max(1.f, r.getHeight() * 0.045f));
        }
        g.setColour(box.isEnabled() ? ink : muted);
        const float inset = float(w) * 0.04f;
        const float mid = float(h) * 0.5f;
        const float rise = float(h) * 0.08f;
        juce::Path arrow;
        arrow.startNewSubPath(float(w) - inset * 1.8f, mid - rise);
        arrow.lineTo(float(w) - inset * 1.2f, mid + rise);
        arrow.lineTo(float(w) - inset * 0.6f, mid - rise);
        g.strokePath(arrow, juce::PathStrokeType(std::max(1.f, float(h) * 0.06f)));
    }
};
}
