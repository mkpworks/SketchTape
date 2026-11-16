#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
namespace sketch::ui {
inline const juce::Colour background{0xff141a1f}, panel{0xff253139}, leader{0xff1a140f}, control{0xff34444e},
    hover{0xff435965}, border{0xff4b5560}, ink{0xffedf0f3}, muted{0xffa8b2bd},
    mint{0xff9ad5bc}, amber{0xfff5c77f}, blue{0xff70d8ff}, red{0xffff6268};
inline constexpr int margin = 16, gap = 8, height = 32;
inline constexpr float radius = 5.f, fontSize = 14.f;
class Theme final : public juce::LookAndFeel_V4 {
  public:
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
    juce::Font getTextButtonFont(juce::TextButton &b, int) override {
        if (b.getTitle() == "Backward marker" || b.getTitle() == "Forward marker")
            return juce::FontOptions(20.f, juce::Font::bold);
        return juce::FontOptions(b.getTitle() == "Recording action" ? 19.f : fontSize);
    }
    juce::Font getComboBoxFont(juce::ComboBox &) override { return juce::FontOptions(fontSize); }
    juce::Font getLabelFont(juce::Label &l) override { return l.getFont(); }
    void drawButtonBackground(juce::Graphics &g, juce::Button &b, const juce::Colour &, bool over,
                              bool down) override {
        auto r = b.getLocalBounds().toFloat().reduced(.5f);
        auto fill = down ? border : over ? hover : control;
        if (b.getTitle() == "Recording mode" || b.getTitle() == "Free recording mode")
            fill = b.getToggleState() ? juce::Colour(0xff2f665a) : control;
        g.setColour(fill.withAlpha(b.isEnabled() ? 1.f : .55f));
        g.fillRoundedRectangle(r, radius);
        if (b.hasKeyboardFocus(true)) {
            g.setColour(mint);
            g.drawRoundedRectangle(r, radius, 1.5f);
        }
    }
    void drawComboBox(juce::Graphics &g, int w, int h, bool down, int, int, int, int,
                      juce::ComboBox &box) override {
        auto r = box.getLocalBounds().toFloat().reduced(.5f);
        g.setColour(down || box.isMouseOver() ? hover : control);
        g.fillRoundedRectangle(r, radius);
        if (box.hasKeyboardFocus(true)) {
            g.setColour(mint);
            g.drawRoundedRectangle(r, radius, 1.5f);
        }
        g.setColour(box.isEnabled() ? ink : muted);
        juce::Path arrow;
        arrow.startNewSubPath(float(w - 18), h / 2.f - 2);
        arrow.lineTo(float(w - 14), h / 2.f + 2);
        arrow.lineTo(float(w - 10), h / 2.f - 2);
        g.strokePath(arrow, juce::PathStrokeType(1.5f));
    }
};
}
