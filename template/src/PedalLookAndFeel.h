#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace faust2vst3 {

namespace Palette {
    // Flat-vector pedal palette (zero gradients, zero textures)
    inline const juce::Colour enclosureBlue      { 0xff275dad };
    inline const juce::Colour enclosureBorder    { 0xff16386b };
    inline const juce::Colour enclosurePanel     { 0xff204e94 };

    inline const juce::Colour charcoalDark       { 0xff181d23 };
    inline const juce::Colour charcoal           { 0xff232a33 };
    inline const juce::Colour charcoalLight      { 0xff313a46 };
    inline const juce::Colour charcoalBorder     { 0xff11151a };

    inline const juce::Colour lcdMintBg          { 0xff9eebc4 };
    inline const juce::Colour lcdMintBorder      { 0xff143025 };
    inline const juce::Colour lcdInk             { 0xff0d2219 };
    inline const juce::Colour lcdInkSubtle       { 0xff224a3a };

    inline const juce::Colour accentMint         { 0xff6ee7b7 };
    inline const juce::Colour accentMintDim      { 0xff2c5e4b };
    inline const juce::Colour meterAmber         { 0xfffbbf24 };
    inline const juce::Colour meterCoral         { 0xfff87171 };

    inline const juce::Colour textLight          { 0xfff1f5f9 };
    inline const juce::Colour textMuted          { 0xffcbd5e1 };
}

class PedalLookAndFeel : public juce::LookAndFeel_V4 {
public:
    PedalLookAndFeel() {
        setColour(juce::TooltipWindow::backgroundColourId, Palette::charcoalDark);
        setColour(juce::TooltipWindow::textColourId, Palette::textLight);
        setColour(juce::TooltipWindow::outlineColourId, Palette::accentMint);

        setColour(juce::PopupMenu::backgroundColourId, Palette::charcoalDark);
        setColour(juce::PopupMenu::textColourId, Palette::textLight);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, Palette::accentMint);
        setColour(juce::PopupMenu::highlightedTextColourId, Palette::lcdInk);
    }

    void drawRotarySlider(juce::Graphics& g,
                          int x, int y, int width, int height,
                          float sliderPosProportional,
                          float rotaryStartAngle,
                          float rotaryEndAngle,
                          juce::Slider& slider) override {
        const float size = static_cast<float>(juce::jmin(width, height)) - 4.0f;
        const float radius = size * 0.5f;
        const float cx = static_cast<float>(x) + static_cast<float>(width) * 0.5f;
        const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
        const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);

        // Outer track arc (charcoal dark)
        const float arcRadius = radius - 1.5f;
        juce::Path bgArc;
        bgArc.addCentredArc(cx, cy, arcRadius, arcRadius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
        g.setColour(Palette::charcoalDark);
        g.strokePath(bgArc, juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Active value arc (flat mint green)
        if (sliderPosProportional > 0.001f) {
            juce::Path valArc;
            valArc.addCentredArc(cx, cy, arcRadius, arcRadius, 0.0f, rotaryStartAngle, angle, true);
            g.setColour(slider.isEnabled() ? Palette::accentMint : Palette::accentMintDim);
            g.strokePath(valArc, juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Flat charcoal knob body
        const float knobR = std::max(6.0f, radius - 6.0f);
        g.setColour(Palette::charcoal);
        g.fillEllipse(cx - knobR, cy - knobR, knobR * 2.0f, knobR * 2.0f);
        g.setColour(Palette::charcoalBorder);
        g.drawEllipse(cx - knobR, cy - knobR, knobR * 2.0f, knobR * 2.0f, 1.2f);

        // Flat mint pointer line
        const float pInner = knobR * 0.25f;
        const float pOuter = knobR - 2.5f;
        const float sinA = std::sin(angle);
        const float cosA = -std::cos(angle);
        g.setColour(Palette::accentMint);
        g.drawLine(cx + sinA * pInner, cy + cosA * pInner,
                   cx + sinA * pOuter, cy + cosA * pOuter, 2.2f);
    }

    void drawLinearSlider(juce::Graphics& g,
                          int x, int y, int width, int height,
                          float sliderPos,
                          float /*minSliderPos*/,
                          float /*maxSliderPos*/,
                          juce::Slider::SliderStyle style,
                          juce::Slider& slider) override {
        if (style != juce::Slider::LinearHorizontal) {
            LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, sliderPos, 0.0f, 0.0f, style, slider);
            return;
        }
        const float trackH = 6.0f;
        const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
        juce::Rectangle<float> track(static_cast<float>(x), cy - trackH * 0.5f,
                                     static_cast<float>(width), trackH);

        // Flat charcoal track
        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(track, 3.0f);
        g.setColour(Palette::charcoalBorder);
        g.drawRoundedRectangle(track, 3.0f, 1.0f);

        // Center 0 dB tick
        const float cx = track.getCentreX();
        g.setColour(Palette::textMuted.withAlpha(0.5f));
        g.drawVerticalLine(static_cast<int>(cx), track.getY() - 2.0f, track.getBottom() + 2.0f);

        // Mint fill from center (0 dB) to thumb
        const float fillLeft = std::min(cx, sliderPos);
        const float fillRight = std::max(cx, sliderPos);
        if (fillRight - fillLeft > 1.0f) {
            g.setColour(Palette::accentMint);
            g.fillRoundedRectangle(fillLeft, track.getY(), fillRight - fillLeft, trackH, 2.5f);
        }

        // Flat charcoal/mint thumb
        const float thumbW = 10.0f;
        const float thumbH = 16.0f;
        juce::Rectangle<float> thumb(sliderPos - thumbW * 0.5f, cy - thumbH * 0.5f, thumbW, thumbH);
        g.setColour(slider.isMouseOverOrDragging() ? Palette::lcdMintBg : Palette::accentMint);
        g.fillRoundedRectangle(thumb, 3.0f);
        g.setColour(Palette::lcdInk);
        g.drawRoundedRectangle(thumb, 3.0f, 1.2f);
    }

    void drawButtonBackground(juce::Graphics& g,
                              juce::Button& button,
                              const juce::Colour&,
                              bool isMouseOver,
                              bool isButtonDown) override {
        auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
        const bool toggled = button.getToggleState();

        juce::Colour bg = toggled ? Palette::accentMint : Palette::charcoal;
        if (!toggled && isMouseOver) bg = Palette::charcoalLight;
        if (isButtonDown) bg = toggled ? Palette::lcdMintBg : Palette::charcoalDark;

        g.setColour(bg);
        g.fillRoundedRectangle(bounds, 5.0f);

        g.setColour(toggled ? Palette::lcdInk : Palette::charcoalBorder);
        g.drawRoundedRectangle(bounds, 5.0f, 1.2f);
    }

    void drawButtonText(juce::Graphics& g,
                        juce::TextButton& button,
                        bool, bool) override {
        const bool toggled = button.getToggleState();
        g.setColour(toggled ? Palette::lcdInk : Palette::textLight);
        g.setFont(juce::Font(juce::FontOptions(13.0f, juce::Font::bold)));
        g.drawFittedText(button.getButtonText(),
                         button.getLocalBounds().reduced(3, 1),
                         juce::Justification::centred, 1);
    }
};

} // namespace faust2vst3
