#include "PluginEditor.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace faust2vst3 {

// ============================================================================
// RadioRowControl — horizontal flat radio-button row for `[values:A|B|C]`
// ============================================================================

RadioRowControl::RadioRowControl(juce::AudioProcessorValueTreeState& state,
                                 const juce::String& pId,
                                 const ParamMeta& m)
    : apvts(state), paramId(pId), meta(m) {
    rawParam = apvts.getRawParameterValue(paramId);

    nameLabel.setText(meta.label, juce::dontSendNotification);
    nameLabel.setFont(juce::Font(juce::FontOptions(13.0f, juce::Font::bold)));
    nameLabel.setColour(juce::Label::textColourId, Palette::textLight);
    nameLabel.setJustificationType(juce::Justification::centredLeft);
    if (!meta.tooltip.empty()) {
        nameLabel.setTooltip(meta.tooltip);
    }
    addAndMakeVisible(nameLabel);

    const int n = static_cast<int>(meta.values.size());
    for (int i = 0; i < n; ++i) {
        auto btn = std::make_unique<juce::TextButton>(meta.values[static_cast<size_t>(i)]);
        btn->setClickingTogglesState(false);
        if (!meta.tooltip.empty()) {
            btn->setTooltip(meta.tooltip);
        }
        const int idx = i;
        btn->onClick = [this, idx, n]() {
            if (auto* p = apvts.getParameter(paramId)) {
                const float norm = (n > 1) ? (static_cast<float>(idx) / static_cast<float>(n - 1)) : 0.0f;
                p->beginChangeGesture();
                p->setValueNotifyingHost(norm);
                p->endChangeGesture();
            }
            syncFromParam();
        };
        addAndMakeVisible(*btn);
        buttons.push_back(std::move(btn));
    }

    syncFromParam();
}

RadioRowControl::~RadioRowControl() = default;

void RadioRowControl::syncFromParam() {
    if (!rawParam) return;
    const float norm = rawParam->load(std::memory_order_relaxed);
    const int activeIdx = meta.discreteIndex(norm);
    for (int i = 0; i < static_cast<int>(buttons.size()); ++i) {
        buttons[static_cast<size_t>(i)]->setToggleState(i == activeIdx, juce::dontSendNotification);
    }
}

void RadioRowControl::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::enclosurePanel);
    g.fillRoundedRectangle(b, 6.0f);
    g.setColour(Palette::enclosureBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 6.0f, 1.0f);
}

void RadioRowControl::resized() {
    auto area = getLocalBounds().reduced(6, 3);
    nameLabel.setBounds(area.removeFromLeft(58));
    area.removeFromLeft(4);

    const int n = static_cast<int>(buttons.size());
    if (n <= 0) return;
    const int gap = 3;
    const int btnW = std::max(24, (area.getWidth() - gap * (n - 1)) / n);
    for (int i = 0; i < n; ++i) {
        auto slot = area.removeFromLeft(i == n - 1 ? area.getWidth() : btnW);
        buttons[static_cast<size_t>(i)]->setBounds(slot);
        if (i < n - 1) area.removeFromLeft(gap);
    }
}

// ============================================================================
// KnobTileControl — flat rotary knob + top label + bottom value/unit pill
// ============================================================================

KnobTileControl::KnobTileControl(juce::AudioProcessorValueTreeState& apvts,
                                 const juce::String& paramId,
                                 const ParamMeta& m)
    : meta(m) {
    nameLabel.setText(meta.label, juce::dontSendNotification);
    nameLabel.setFont(juce::Font(juce::FontOptions(12.5f, juce::Font::bold)));
    nameLabel.setColour(juce::Label::textColourId, Palette::textLight);
    nameLabel.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(nameLabel);

    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    slider.setDoubleClickReturnValue(true, meta.toNormalized(meta.initVal));
    if (!meta.tooltip.empty()) {
        slider.setTooltip(meta.tooltip);
        nameLabel.setTooltip(meta.tooltip);
        valuePill.setTooltip(meta.tooltip);
    }
    slider.onValueChange = [this]() { updateValuePill(); };
    addAndMakeVisible(slider);

    valuePill.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
    valuePill.setColour(juce::Label::textColourId, Palette::accentMint);
    valuePill.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(valuePill);

    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        apvts, paramId, slider);
    updateValuePill();
}

void KnobTileControl::updateValuePill() {
    const float norm = static_cast<float>(slider.getValue());
    valuePill.setText(meta.formatValue(norm), juce::dontSendNotification);
}

void KnobTileControl::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::enclosurePanel);
    g.fillRoundedRectangle(b, 7.0f);
    g.setColour(Palette::enclosureBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 7.0f, 1.0f);

    // Flat charcoal value pill behind valuePill label
    auto pillBounds = valuePill.getBounds().toFloat();
    g.setColour(Palette::charcoalDark);
    g.fillRoundedRectangle(pillBounds, 4.0f);
    g.setColour(Palette::charcoalBorder);
    g.drawRoundedRectangle(pillBounds.reduced(0.5f), 4.0f, 1.0f);
}

void KnobTileControl::resized() {
    auto area = getLocalBounds().reduced(4, 3);
    nameLabel.setBounds(area.removeFromTop(15));
    auto pillArea = area.removeFromBottom(18);
    valuePill.setBounds(pillArea.reduced(3, 0));
    slider.setBounds(area.reduced(1, 0));
}

// ============================================================================
// GainStagingStrip — flat IN/OUT horizontal sliders + LINK + PEDAL + meters
// ============================================================================

GainStagingStrip::GainStagingStrip(MultiFxAudioProcessor& proc) : processor(proc) {
    inLabel.setText("IN", juce::dontSendNotification);
    inLabel.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
    inLabel.setColour(juce::Label::textColourId, Palette::textLight);
    inLabel.setJustificationType(juce::Justification::centredLeft);

    outLabel.setText("OUT", juce::dontSendNotification);
    outLabel.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
    outLabel.setColour(juce::Label::textColourId, Palette::textLight);
    outLabel.setJustificationType(juce::Justification::centredLeft);

    inSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    inSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    inSlider.setDoubleClickReturnValue(true, -12.0);
    inSlider.setTooltip("Pre-DSP Input Gain (-24 to +24 dB). Aim for mint (-18 dBFS) on the DSP IN meter for authentic Zoom pedal saturation.");

    outSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    outSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    outSlider.setDoubleClickReturnValue(true, 12.0);
    outSlider.setTooltip("Post-DSP Output Gain (-24 to +24 dB). Trim down if the OUT LVL meter shows CLIP! (> 0 dBFS).");

    inValLabel.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
    inValLabel.setColour(juce::Label::textColourId, Palette::accentMint);
    inValLabel.setJustificationType(juce::Justification::centred);

    outValLabel.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
    outValLabel.setColour(juce::Label::textColourId, Palette::accentMint);
    outValLabel.setJustificationType(juce::Justification::centred);

    inAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "in_gain", inSlider);
    outAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "out_gain", outSlider);

    linkBtn.setClickingTogglesState(false);
    linkBtn.setTooltip("Inverse-link IN and OUT gains so pushing saturation keeps output loudness constant. Unlink to trim OUT independently.");
    linkBtn.onClick = [this]() {
        processor.setGainLinked(!processor.isGainLinked());
        tickMeters();
    };

    pedalBtn.setClickingTogglesState(false);
    pedalBtn.setTooltip("PEDAL (-12 dB IN / +12 dB OUT): calibrates hot DAW tracks to Zoom's -18 dBFS pedal bus. Click again for RAW (0 / 0 dB).");
    pedalBtn.onClick = [this]() {
        processor.setPedalCalibration(!processor.isPedalCalibrated());
        tickMeters();
    };

    addAndMakeVisible(inLabel);
    addAndMakeVisible(outLabel);
    addAndMakeVisible(inSlider);
    addAndMakeVisible(outSlider);
    addAndMakeVisible(inValLabel);
    addAndMakeVisible(outValLabel);
    addAndMakeVisible(linkBtn);
    addAndMakeVisible(pedalBtn);
    tickMeters();
}

void GainStagingStrip::tickMeters() {
    const float rawIn = processor.consumeDspInPeak();
    const float rawOut = processor.consumePluginOutPeak();

    const float inDb = (rawIn > 1e-5f) ? juce::Decibels::gainToDecibels(rawIn) : -60.0f;
    const float outDb = (rawOut > 1e-5f) ? juce::Decibels::gainToDecibels(rawOut) : -60.0f;

    // Fast attack, smooth release
    smoothedInDb = (inDb > smoothedInDb) ? inDb : (smoothedInDb - 2.2f);
    smoothedOutDb = (outDb > smoothedOutDb) ? outDb : (smoothedOutDb - 2.2f);
    smoothedInDb = std::max(-60.0f, smoothedInDb);
    smoothedOutDb = std::max(-60.0f, smoothedOutDb);

    if (inDb > -6.0f) hotInHoldTicks = 30;
    else if (hotInHoldTicks > 0) --hotInHoldTicks;

    if (outDb > 0.0f) clipOutHoldTicks = 30;
    else if (clipOutHoldTicks > 0) --clipOutHoldTicks;

    linkBtn.setToggleState(processor.isGainLinked(), juce::dontSendNotification);
    pedalBtn.setToggleState(processor.isPedalCalibrated(), juce::dontSendNotification);

    char bufIn[20], bufOut[20];
    std::snprintf(bufIn, sizeof(bufIn), "%+.1f", static_cast<float>(inSlider.getValue()));
    std::snprintf(bufOut, sizeof(bufOut), "%+.1f", static_cast<float>(outSlider.getValue()));
    inValLabel.setText(bufIn, juce::dontSendNotification);
    outValLabel.setText(bufOut, juce::dontSendNotification);

    repaint();
}

void GainStagingStrip::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::enclosurePanel);
    g.fillRoundedRectangle(b, 7.0f);
    g.setColour(Palette::enclosureBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 7.0f, 1.0f);

    // Charcoal value pills behind IN/OUT readouts
    for (auto* lbl : { &inValLabel, &outValLabel }) {
        auto pb = lbl->getBounds().toFloat();
        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(pb, 4.0f);
        g.setColour(Palette::charcoalBorder);
        g.drawRoundedRectangle(pb.reduced(0.5f), 4.0f, 1.0f);
    }

    // Subtle amber cue around PEDAL button when signal into DSP is hot (> -6 dBFS) while PEDAL is off
    if (hotInHoldTicks > 0 && !processor.isPedalCalibrated()) {
        auto pb = pedalBtn.getBounds().toFloat().expanded(1.5f);
        g.setColour(Palette::meterAmber);
        g.drawRoundedRectangle(pb, 6.0f, 1.8f);
    }

    // --- Post-IN DSP Headroom Meter (-48..0 dBFS, sweet spot -24..-12 dBFS centered on -18) ---
    {
        auto m = inMeterBounds.toFloat();
        auto labelRect = m.removeFromLeft(46.0f);
        auto bar = m.reduced(0.0f, 6.0f);

        juce::String cue = "DSP IN";
        juce::Colour cueCol = Palette::textMuted;
        if (smoothedInDb > -3.0f) { cue = "HOT!"; cueCol = Palette::meterCoral; }
        else if (smoothedInDb > -12.0f) { cue = "DRIVE"; cueCol = Palette::meterAmber; }
        else if (smoothedInDb >= -24.0f) { cue = "SWEET"; cueCol = Palette::accentMint; }
        g.setColour(cueCol);
        g.setFont(juce::Font(juce::FontOptions(10.5f, juce::Font::bold)));
        g.drawText(cue, labelRect.toNearestInt(), juce::Justification::centredLeft);

        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(bar, 3.0f);

        const float x24 = bar.getX() + bar.getWidth() * ((-24.0f + 48.0f) / 48.0f);
        const float x12 = bar.getX() + bar.getWidth() * ((-12.0f + 48.0f) / 48.0f);
        g.setColour(Palette::accentMintDim.withAlpha(0.45f));
        g.fillRect(x24, bar.getY(), x12 - x24, bar.getHeight());

        const float norm = std::clamp((smoothedInDb + 48.0f) / 48.0f, 0.0f, 1.0f);
        if (norm > 0.01f) {
            juce::Colour fillCol = Palette::accentMint;
            if (smoothedInDb > -3.0f) fillCol = Palette::meterCoral;
            else if (smoothedInDb > -12.0f) fillCol = Palette::meterAmber;
            g.setColour(fillCol);
            g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * norm), 3.0f);
        }

        const float x18 = bar.getX() + bar.getWidth() * ((-18.0f + 48.0f) / 48.0f);
        g.setColour(Palette::textLight.withAlpha(0.85f));
        g.drawVerticalLine(static_cast<int>(x18), bar.getY() - 1.0f, bar.getBottom() + 1.0f);
    }

    // --- Post-OUT Level / Clip Meter (-48..+6 dBFS, 0 dBFS clip tick) ---
    {
        auto m = outMeterBounds.toFloat();
        auto labelRect = m.removeFromRight(44.0f);
        auto bar = m.reduced(0.0f, 6.0f);

        juce::String cue = (clipOutHoldTicks > 0) ? "CLIP!" : "OUT";
        juce::Colour cueCol = (clipOutHoldTicks > 0) ? Palette::meterCoral : Palette::textMuted;
        g.setColour(cueCol);
        g.setFont(juce::Font(juce::FontOptions(10.5f, juce::Font::bold)));
        g.drawText(cue, labelRect.toNearestInt(), juce::Justification::centredRight);

        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(bar, 3.0f);

        const float norm = std::clamp((smoothedOutDb + 48.0f) / 54.0f, 0.0f, 1.0f);
        if (norm > 0.01f) {
            juce::Colour fillCol = (smoothedOutDb > 0.0f || clipOutHoldTicks > 0)
                ? Palette::meterCoral
                : (smoothedOutDb > -3.0f ? Palette::meterAmber : Palette::accentMint);
            g.setColour(fillCol);
            g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * norm), 3.0f);
        }

        const float x0 = bar.getX() + bar.getWidth() * (48.0f / 54.0f);
        g.setColour(Palette::textLight.withAlpha(0.85f));
        g.drawVerticalLine(static_cast<int>(x0), bar.getY() - 1.0f, bar.getBottom() + 1.0f);
    }
}

void GainStagingStrip::resized() {
    auto area = getLocalBounds().reduced(8, 4);

    // Row 1: Meters + center LINK / PEDAL buttons
    auto topRow = area.removeFromTop(22);
    const int centerW = 112;
    auto center = topRow.withSizeKeepingCentre(centerW, 20);
    linkBtn.setBounds(center.removeFromLeft(50));
    center.removeFromLeft(4);
    pedalBtn.setBounds(center);

    inMeterBounds = juce::Rectangle<int>(topRow.getX(), topRow.getY(),
                                         std::max(10, center.getX() - topRow.getX() - 8),
                                         topRow.getHeight());
    outMeterBounds = juce::Rectangle<int>(center.getRight() + 8, topRow.getY(),
                                          std::max(10, topRow.getRight() - center.getRight() - 8),
                                          topRow.getHeight());

    area.removeFromTop(3);

    // Row 2: Horizontal IN slider + value pill | Horizontal OUT slider + value pill
    const int halfW = (area.getWidth() - 10) / 2;
    auto leftHalf = area.removeFromLeft(halfW);
    area.removeFromLeft(10);
    auto rightHalf = area;

    inLabel.setBounds(leftHalf.removeFromLeft(20));
    inValLabel.setBounds(leftHalf.removeFromRight(44).reduced(0, 1));
    leftHalf.removeFromRight(4);
    inSlider.setBounds(leftHalf);

    outLabel.setBounds(rightHalf.removeFromLeft(30));
    outValLabel.setBounds(rightHalf.removeFromRight(44).reduced(0, 1));
    rightHalf.removeFromRight(4);
    outSlider.setBounds(rightHalf);
}

// ============================================================================
// FootswitchBar — flat ENGAGED / BYPASSED stomp bar with status LED
// ============================================================================

FootswitchBar::FootswitchBar(MultiFxAudioProcessor& proc) : processor(proc) {
    setRepaintsOnMouseActivity(true);
}

void FootswitchBar::paint(juce::Graphics& g) {
    const bool engaged = !processor.isBypassed();
    auto b = getLocalBounds().toFloat().reduced(0.5f);

    juce::Colour bg = pressed ? Palette::charcoalDark
                              : (hovered ? Palette::charcoalLight : Palette::charcoal);
    g.setColour(bg);
    g.fillRoundedRectangle(b, 7.0f);

    g.setColour(engaged ? Palette::accentMint : Palette::charcoalBorder);
    g.drawRoundedRectangle(b, 7.0f, engaged ? 2.0f : 1.5f);

    // Flat circular status LED
    const float ledR = 6.0f;
    const float ledCx = b.getX() + 24.0f;
    const float ledCy = b.getCentreY();
    g.setColour(Palette::charcoalDark);
    g.fillEllipse(ledCx - ledR - 2.0f, ledCy - ledR - 2.0f, (ledR + 2.0f) * 2.0f, (ledR + 2.0f) * 2.0f);
    g.setColour(engaged ? Palette::accentMint : Palette::charcoalLight);
    g.fillEllipse(ledCx - ledR, ledCy - ledR, ledR * 2.0f, ledR * 2.0f);

    // Status label
    g.setColour(engaged ? Palette::accentMint : Palette::textMuted);
    g.setFont(juce::Font(juce::FontOptions(14.0f, juce::Font::bold)));
    g.drawText(engaged ? "ENGAGED" : "BYPASSED",
               getLocalBounds(), juce::Justification::centred);
}

void FootswitchBar::mouseDown(const juce::MouseEvent&) {
    pressed = true;
    const int effIdx = processor.getActiveEffectIndex();
    const auto& eff = processor.getActiveEffect();
    if (eff.zd2Footswitch && processor.isUnlatchMode(effIdx)) {
        processor.setBypassed(false);
    } else {
        processor.setBypassed(!processor.isBypassed());
    }
    repaint();
}

void FootswitchBar::mouseUp(const juce::MouseEvent&) {
    pressed = false;
    const int effIdx = processor.getActiveEffectIndex();
    const auto& eff = processor.getActiveEffect();
    if (eff.zd2Footswitch && processor.isUnlatchMode(effIdx)) {
        processor.setBypassed(true);
    }
    repaint();
}

// ============================================================================
// EffectBrowserOverlay — live search + pedal category grouping
// ============================================================================

EffectBrowserOverlay::ListCanvas::ListCanvas(EffectBrowserOverlay& o) : owner(o) {
    setRepaintsOnMouseActivity(true);
}

int EffectBrowserOverlay::ListCanvas::rowHeight(int idx) const {
    if (idx < 0 || idx >= static_cast<int>(items.size())) return 0;
    return items[static_cast<size_t>(idx)].isHeader ? 24 : 34;
}

int EffectBrowserOverlay::ListCanvas::rowTopY(int idx) const {
    int y = 0;
    for (int i = 0; i < idx && i < static_cast<int>(items.size()); ++i) {
        y += rowHeight(i);
    }
    return y;
}

int EffectBrowserOverlay::ListCanvas::totalHeight() const {
    return rowTopY(static_cast<int>(items.size()));
}

int EffectBrowserOverlay::ListCanvas::rowAtY(int y) const {
    int cur = 0;
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const int h = rowHeight(i);
        if (y >= cur && y < cur + h) return i;
        cur += h;
    }
    return -1;
}

void EffectBrowserOverlay::ListCanvas::mouseMove(const juce::MouseEvent& e) {
    const int idx = rowAtY(e.y);
    if (idx != hoveredRow) {
        hoveredRow = idx;
        repaint();
    }
}

void EffectBrowserOverlay::ListCanvas::mouseExit(const juce::MouseEvent&) {
    if (hoveredRow != -1) {
        hoveredRow = -1;
        repaint();
    }
}

void EffectBrowserOverlay::ListCanvas::mouseUp(const juce::MouseEvent& e) {
    const int idx = rowAtY(e.y);
    if (idx >= 0 && idx < static_cast<int>(items.size())) {
        const auto& item = items[static_cast<size_t>(idx)];
        if (!item.isHeader && item.effectIndex >= 0 && owner.onSelect) {
            owner.onSelect(item.effectIndex);
        }
    }
}

void EffectBrowserOverlay::ListCanvas::paint(juce::Graphics& g) {
    g.fillAll(Palette::charcoalDark);

    if (items.empty()) {
        g.setColour(Palette::textMuted);
        g.setFont(juce::Font(juce::FontOptions(13.0f)));
        g.drawText("No matching effects", getLocalBounds().reduced(12), juce::Justification::centred);
        return;
    }

    const auto& reg = getEffectRegistry();
    const int activeIdx = owner.processor.getActiveEffectIndex();
    const int w = getWidth();
    int y = 0;

    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const auto& item = items[static_cast<size_t>(i)];
        const int h = rowHeight(i);
        juce::Rectangle<int> row(0, y, w, h);

        if (item.isHeader) {
            g.setColour(Palette::enclosureBorder);
            g.fillRect(row);
            g.setColour(Palette::accentMint);
            g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
            g.drawText(item.headerText, row.reduced(10, 0), juce::Justification::centredLeft);
        } else if (item.effectIndex >= 0 && item.effectIndex < static_cast<int>(reg.size())) {
            const auto& eff = reg[static_cast<size_t>(item.effectIndex)];
            const bool isActive = (item.effectIndex == activeIdx);
            const bool isHover = (i == hoveredRow);

            if (isActive) {
                g.setColour(Palette::accentMint);
                g.fillRoundedRectangle(row.reduced(4, 2).toFloat(), 5.0f);
            } else if (isHover) {
                g.setColour(Palette::charcoalLight);
                g.fillRoundedRectangle(row.reduced(4, 2).toFloat(), 5.0f);
            } else {
                g.setColour(Palette::charcoal);
                g.fillRoundedRectangle(row.reduced(4, 2).toFloat(), 5.0f);
            }

            auto inner = row.reduced(10, 4);

            // Badge box
            auto badge = inner.removeFromLeft(28).reduced(0, 2);
            g.setColour(isActive ? Palette::lcdInk : Palette::charcoalDark);
            g.fillRoundedRectangle(badge.toFloat(), 4.0f);
            g.setColour(isActive ? Palette::lcdMintBg : Palette::accentMint);
            g.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
            g.drawText(eff.zd2Badge.empty() ? "FX" : eff.zd2Badge, badge, juce::Justification::centred);

            inner.removeFromLeft(8);

            // Right-aligned filename / category tag
            auto rightMeta = inner.removeFromRight(92);
            g.setColour(isActive ? Palette::lcdInkSubtle : Palette::textMuted);
            g.setFont(juce::Font(juce::FontOptions(10.5f, juce::Font::bold)));
            g.drawFittedText(eff.zd2Filename, rightMeta, juce::Justification::centredRight, 1);

            // Display title + friendly name
            juce::String title = eff.zd2Display.empty() ? juce::String(eff.name) : juce::String(eff.zd2Display);
            if (!eff.name.empty() && !title.equalsIgnoreCase(juce::String(eff.name))) {
                title += "  -  " + juce::String(eff.name);
            }
            g.setColour(isActive ? Palette::lcdInk : Palette::textLight);
            g.setFont(juce::Font(juce::FontOptions(12.5f, juce::Font::bold)));
            g.drawFittedText(title, inner, juce::Justification::centredLeft, 1);
        }

        y += h;
    }
}

EffectBrowserOverlay::EffectBrowserOverlay(MultiFxAudioProcessor& proc,
                                           std::function<void(int)> onSelectEffect,
                                           std::function<void()> onCloseFn)
    : processor(proc),
      onSelect(std::move(onSelectEffect)),
      onClose(std::move(onCloseFn)),
      listCanvas(*this) {
    searchBox.setTextToShowWhenEmpty("Search effects (name, badge, category, description)...",
                                     Palette::textMuted.withAlpha(0.65f));
    searchBox.setColour(juce::TextEditor::backgroundColourId, Palette::charcoal);
    searchBox.setColour(juce::TextEditor::textColourId, Palette::textLight);
    searchBox.setColour(juce::TextEditor::outlineColourId, Palette::accentMint);
    searchBox.setColour(juce::TextEditor::focusedOutlineColourId, Palette::accentMint);
    searchBox.setColour(juce::CaretComponent::caretColourId, Palette::accentMint);
    searchBox.setFont(juce::Font(juce::FontOptions(13.0f)));
    searchBox.addListener(this);
    addAndMakeVisible(searchBox);

    clearBtn.setTooltip("Clear search");
    clearBtn.onClick = [this]() {
        searchBox.clear();
        searchBox.grabKeyboardFocus();
        rebuildFilteredList();
    };
    addAndMakeVisible(clearBtn);

    closeBtn.setTooltip("Close effect browser (Esc)");
    closeBtn.onClick = [this]() {
        if (onClose) onClose();
    };
    addAndMakeVisible(closeBtn);

    // Discover unique pedal categories in pedal category order
    std::map<int, std::string> orderedCats;
    for (const auto& eff : getEffectRegistry()) {
        const std::string cat = eff.category.empty() ? "OTHER" : eff.category;
        if (orderedCats.find(eff.categoryId) == orderedCats.end()) {
            orderedCats[eff.categoryId] = cat;
        }
    }
    categories.push_back("ALL");
    for (const auto& kv : orderedCats) {
        categories.push_back(kv.second);
    }

    for (const auto& cat : categories) {
        auto btn = std::make_unique<juce::TextButton>(cat);
        btn->setClickingTogglesState(false);
        btn->onClick = [this, cat]() {
            selectedCategory = cat;
            updateCategoryButtonStates();
            rebuildFilteredList();
        };
        addAndMakeVisible(*btn);
        categoryButtons.push_back(std::move(btn));
    }

    listViewport.setViewedComponent(&listCanvas, false);
    listViewport.setScrollBarsShown(true, false);
    addAndMakeVisible(listViewport);

    updateCategoryButtonStates();
    rebuildFilteredList();
}

EffectBrowserOverlay::~EffectBrowserOverlay() {
    searchBox.removeListener(this);
}

void EffectBrowserOverlay::openAndFocus() {
    setVisible(true);
    toFront(true);
    rebuildFilteredList();
    searchBox.grabKeyboardFocus();
}

void EffectBrowserOverlay::refreshSelection() {
    listCanvas.repaint();
}

void EffectBrowserOverlay::updateCategoryButtonStates() {
    for (size_t i = 0; i < categoryButtons.size() && i < categories.size(); ++i) {
        categoryButtons[i]->setToggleState(categories[i] == selectedCategory, juce::dontSendNotification);
    }
}

void EffectBrowserOverlay::textEditorTextChanged(juce::TextEditor&) {
    rebuildFilteredList();
}

void EffectBrowserOverlay::textEditorReturnKeyPressed(juce::TextEditor&) {
    for (const auto& item : listCanvas.items) {
        if (!item.isHeader && item.effectIndex >= 0 && onSelect) {
            onSelect(item.effectIndex);
            return;
        }
    }
}

void EffectBrowserOverlay::textEditorEscapeKeyPressed(juce::TextEditor&) {
    if (onClose) onClose();
}

void EffectBrowserOverlay::rebuildFilteredList() {
    const juce::String query = searchBox.getText().trim().toLowerCase();
    clearBtn.setVisible(query.isNotEmpty());

    const auto& reg = getEffectRegistry();

    // Group matching effects by (categoryId, categoryName)
    struct GroupKey {
        int catId;
        std::string catName;
        bool operator<(const GroupKey& o) const {
            if (catId != o.catId) return catId < o.catId;
            return catName < o.catName;
        }
    };
    std::map<GroupKey, std::vector<int>> groups;

    for (int i = 0; i < static_cast<int>(reg.size()); ++i) {
        const auto& e = reg[static_cast<size_t>(i)];
        const std::string cat = e.category.empty() ? "OTHER" : e.category;
        if (selectedCategory != "ALL" && cat != selectedCategory) {
            continue;
        }
        if (query.isNotEmpty()) {
            const juce::String haystack = (juce::String(e.zd2Display) + " "
                + juce::String(e.name) + " "
                + juce::String(e.slug) + " "
                + juce::String(e.zd2Badge) + " "
                + juce::String(e.zd2Filename) + " "
                + juce::String(cat) + " "
                + juce::String(e.description)).toLowerCase();
            if (!haystack.contains(query)) {
                continue;
            }
        }
        groups[{ e.categoryId, cat }].push_back(i);
    }

    listCanvas.items.clear();
    listCanvas.hoveredRow = -1;

    for (const auto& kv : groups) {
        ListItem hdr;
        hdr.isHeader = true;
        hdr.headerText = juce::String(kv.first.catName) + "  (" + juce::String(static_cast<int>(kv.second.size())) + ")";
        listCanvas.items.push_back(std::move(hdr));

        for (int idx : kv.second) {
            ListItem row;
            row.isHeader = false;
            row.effectIndex = idx;
            listCanvas.items.push_back(std::move(row));
        }
    }

    const int viewW = std::max(100, listViewport.getWidth() - 10);
    const int contentH = std::max(listCanvas.totalHeight(), listViewport.getHeight());
    listCanvas.setSize(viewW, contentH);
    listCanvas.repaint();
}

void EffectBrowserOverlay::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::charcoalDark);
    g.fillRoundedRectangle(b, 8.0f);
    g.setColour(Palette::accentMint);
    g.drawRoundedRectangle(b.reduced(1.0f), 8.0f, 1.5f);
}

void EffectBrowserOverlay::resized() {
    auto area = getLocalBounds().reduced(10);

    // Search row
    auto searchRow = area.removeFromTop(28);
    closeBtn.setBounds(searchRow.removeFromRight(56));
    searchRow.removeFromRight(4);
    clearBtn.setBounds(searchRow.removeFromRight(26));
    searchRow.removeFromRight(4);
    searchBox.setBounds(searchRow);

    area.removeFromTop(8);

    // Category pill rows (wrap neatly)
    const int pillH = 22;
    const int gap = 4;
    int x = area.getX();
    int y = area.getY();
    int maxX = area.getRight();

    for (size_t i = 0; i < categoryButtons.size(); ++i) {
        const int labelLen = static_cast<int>(categories[i].size());
        const int pillW = std::clamp(labelLen * 8 + 16, 42, 108);
        if (x + pillW > maxX && x > area.getX()) {
            x = area.getX();
            y += pillH + gap;
        }
        categoryButtons[i]->setBounds(x, y, std::min(pillW, maxX - x), pillH);
        x += pillW + gap;
    }

    const int catBlockH = (y - area.getY()) + pillH;
    area.removeFromTop(catBlockH + 8);

    listViewport.setBounds(area);
    const int viewW = std::max(100, area.getWidth() - 10);
    const int contentH = std::max(listCanvas.totalHeight(), area.getHeight());
    listCanvas.setSize(viewW, contentH);
}

// ============================================================================
// MultiFxAudioProcessorEditor
// ============================================================================

MultiFxAudioProcessorEditor::MultiFxAudioProcessorEditor(MultiFxAudioProcessor& p)
    : AudioProcessorEditor(&p),
      processor(p),
      gainStrip(p),
      footswitchBar(p),
      browserOverlay(
          p,
          [this](int idx) {
              processor.selectEffect(idx);
              toggleBrowser(false);
          },
          [this]() { toggleBrowser(false); }) {
    setLookAndFeel(&lookAndFeel);

    prevBtn.onClick = [this]() { processor.stepEffect(-1); };
    nextBtn.onClick = [this]() { processor.stepEffect(+1); };
    effectMenuBtn.onClick = [this]() { toggleBrowser(!browserOverlay.isVisible()); };
    effectMenuBtn.setTooltip("Open grouped effect browser & search");
    searchBtn.onClick = [this]() { toggleBrowser(!browserOverlay.isVisible()); };
    searchBtn.setTooltip("Search effects by name, category, badge, or description");

    osBtn1x.onClick = [this]() { processor.setOversamplingIndex(0); };
    osBtn2x.onClick = [this]() { processor.setOversamplingIndex(1); };
    osBtn4x.onClick = [this]() { processor.setOversamplingIndex(2); };
    osBtn1x.setTooltip("1x native sample rate (0 samples PDC latency)");
    osBtn2x.setTooltip("2x polyphase IIR oversampling (PDC latency reported to host)");
    osBtn4x.setTooltip("4x polyphase IIR oversampling (PDC latency reported to host)");

    latchBtn.onClick = [this]() {
        processor.setUnlatchMode(processor.getActiveEffectIndex(), false);
        updateHeaderStates();
    };
    unlatchBtn.onClick = [this]() {
        processor.setUnlatchMode(processor.getActiveEffectIndex(), true);
        processor.setBypassed(true);
        updateHeaderStates();
    };
    latchBtn.setTooltip("Latch mode: click footswitch to toggle effect on/off");
    unlatchBtn.setTooltip("Unlatch mode: hold footswitch to momentarily engage effect");

    addAndMakeVisible(prevBtn);
    addAndMakeVisible(nextBtn);
    addAndMakeVisible(effectMenuBtn);
    addAndMakeVisible(searchBtn);
    addAndMakeVisible(osBtn1x);
    addAndMakeVisible(osBtn2x);
    addAndMakeVisible(osBtn4x);
    addAndMakeVisible(gainStrip);

    controlsViewport.setViewedComponent(&controlsContent, false);
    controlsViewport.setScrollBarsShown(true, false);
    addAndMakeVisible(controlsViewport);

    addChildComponent(latchBtn);
    addChildComponent(unlatchBtn);
    addAndMakeVisible(footswitchBar);

    addChildComponent(browserOverlay);

    rebuildControlsForEffect(processor.getActiveEffectIndex());
    startTimerHz(20);
}

MultiFxAudioProcessorEditor::~MultiFxAudioProcessorEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void MultiFxAudioProcessorEditor::toggleBrowser(bool show) {
    if (show) {
        browserOverlay.openAndFocus();
    } else {
        browserOverlay.setVisible(false);
    }
    searchBtn.setToggleState(show, juce::dontSendNotification);
    effectMenuBtn.setToggleState(show, juce::dontSendNotification);
    resized();
}

void MultiFxAudioProcessorEditor::rebuildControlsForEffect(int effectIdx) {
    displayedEffectIndex = effectIdx;

    radioRows.clear();
    knobTiles.clear();
    controlsContent.removeAllChildren();

    const auto& eff = processor.getActiveEffect();
    const int maxSlots = getMaxParamSlots();

    for (size_t i = 0; i < eff.params.size() && i < static_cast<size_t>(maxSlots); ++i) {
        const auto& pm = eff.params[i];
        const juce::String pid = MultiFxAudioProcessor::paramSlotId(static_cast<int>(i));
        // Parameters with 2..9 discrete values render as horizontal radio rows;
        // large discrete tables (e.g. 49-semitone pitch selectors) render as stepped knobs.
        if (pm.isDiscrete() && pm.values.size() <= 9) {
            auto row = std::make_unique<RadioRowControl>(processor.getAPVTS(), pid, pm);
            controlsContent.addAndMakeVisible(*row);
            radioRows.push_back(std::move(row));
        } else {
            auto tile = std::make_unique<KnobTileControl>(processor.getAPVTS(), pid, pm);
            controlsContent.addAndMakeVisible(*tile);
            knobTiles.push_back(std::move(tile));
        }
    }

    latchBtn.setVisible(eff.zd2Footswitch);
    unlatchBtn.setVisible(eff.zd2Footswitch);

    // Fixed compact footprint sized to fit the worst-case effect (3 radios + 6-10 knobs + footswitch)
    // with zero scrolling and zero window jumping when stepping through effects.
    if (getWidth() != 580 || getHeight() != 572) {
        setSize(580, 572);
    }
    updateHeaderStates();
    browserOverlay.refreshSelection();
    resized();
    repaint();
}

void MultiFxAudioProcessorEditor::updateHeaderStates() {
    const int cur = processor.getActiveEffectIndex();
    const int total = processor.getNumEffects();
    effectMenuBtn.setButtonText(
        juce::String(cur + 1).paddedLeft('0', 2) + " / " + juce::String(total).paddedLeft('0', 2));

    const int osIdx = processor.getOversamplingIndex();
    displayedOsIndex = osIdx;
    osBtn1x.setToggleState(osIdx == 0, juce::dontSendNotification);
    osBtn2x.setToggleState(osIdx == 1, juce::dontSendNotification);
    osBtn4x.setToggleState(osIdx == 2, juce::dontSendNotification);

    const bool unlatch = processor.isUnlatchMode(cur);
    latchBtn.setToggleState(!unlatch, juce::dontSendNotification);
    unlatchBtn.setToggleState(unlatch, juce::dontSendNotification);

    displayedBypass = processor.isBypassed();
    footswitchBar.repaint();
}

void MultiFxAudioProcessorEditor::timerCallback() {
    const int curEff = processor.getActiveEffectIndex();
    if (curEff != displayedEffectIndex) {
        rebuildControlsForEffect(curEff);
        return;
    }

    const int curOs = processor.getOversamplingIndex();
    const bool curByp = processor.isBypassed();
    if (curOs != displayedOsIndex || curByp != displayedBypass) {
        updateHeaderStates();
    }

    for (auto& r : radioRows) {
        r->syncFromParam();
    }
    for (auto& k : knobTiles) {
        k->updateValuePill();
    }
    gainStrip.tickMeters();
}

void MultiFxAudioProcessorEditor::paint(juce::Graphics& g) {
    auto full = getLocalBounds().toFloat();

    // Flat blue pedal enclosure (no gradients, no textures)
    g.fillAll(Palette::enclosureBorder);
    g.setColour(Palette::enclosureBlue);
    g.fillRoundedRectangle(full.reduced(4.0f), 10.0f);
    g.setColour(Palette::enclosureBorder);
    g.drawRoundedRectangle(full.reduced(4.0f), 10.0f, 2.0f);

    // Mint-green LCD screen (92px height across 552px width)
    auto lcd = juce::Rectangle<float>(14.0f, 44.0f, static_cast<float>(getWidth() - 28), 92.0f);
    g.setColour(Palette::lcdMintBg);
    g.fillRoundedRectangle(lcd, 6.0f);
    g.setColour(Palette::lcdMintBorder);
    g.drawRoundedRectangle(lcd, 6.0f, 2.0f);

    const auto& eff = processor.getActiveEffect();

    // Badge icon box (top-left of LCD)
    auto inner = lcd.reduced(9.0f, 6.0f);
    auto topRow = inner.removeFromTop(27.0f);
    auto badgeBox = topRow.removeFromLeft(34.0f).withHeight(25.0f);
    g.setColour(Palette::lcdInk);
    g.fillRoundedRectangle(badgeBox, 4.0f);
    g.setColour(Palette::lcdMintBg);
    g.setFont(juce::Font(juce::FontOptions(14.5f, juce::Font::bold)));
    g.drawText(eff.zd2Badge.empty() ? "FX" : eff.zd2Badge,
               badgeBox.toNearestInt(), juce::Justification::centred);

    topRow.removeFromLeft(9.0f);

    // Right-aligned category, zd2_filename & zd2_dspload info
    juce::String infoText;
    if (!eff.category.empty()) {
        infoText += juce::String(eff.category);
    }
    if (!eff.zd2Filename.empty()) {
        if (infoText.isNotEmpty()) infoText += " | ";
        infoText += juce::String(eff.zd2Filename);
    }
    if (!eff.zd2DspLoad.empty()) {
        if (infoText.isNotEmpty()) infoText += " | ";
        infoText += juce::String(eff.zd2DspLoad) + "%";
    }
    auto infoArea = topRow.removeFromRight(230.0f);
    g.setColour(Palette::lcdInkSubtle);
    g.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
    g.drawFittedText(infoText, infoArea.toNearestInt(), juce::Justification::centredRight, 1);

    // Main zd2_display title
    g.setColour(Palette::lcdInk);
    g.setFont(juce::Font(juce::FontOptions(19.5f, juce::Font::bold)));
    g.drawFittedText(eff.zd2Display.empty() ? eff.name : eff.zd2Display,
                     topRow.toNearestInt(), juce::Justification::centredLeft, 1);

    // Subtle LCD divider line
    g.setColour(Palette::lcdInkSubtle.withAlpha(0.35f));
    g.drawHorizontalLine(static_cast<int>(inner.getY() + 1.0f), inner.getX(), inner.getRight());
    inner.removeFromTop(4.0f);

    // Full description text inside LCD
    juce::String descText = eff.description;
    if (descText.isEmpty()) {
        descText = eff.name;
    }
    if (!eff.author.empty() && !descText.containsIgnoreCase(eff.author)) {
        descText += "  [" + juce::String(eff.author) + " v" + juce::String(eff.version) + "]";
    }
    g.setColour(Palette::lcdInk);
    g.setFont(juce::Font(juce::FontOptions(12.2f)));
    g.drawFittedText(descText, inner.toNearestInt(), juce::Justification::topLeft, 4, 0.90f);
}

void MultiFxAudioProcessorEditor::resized() {
    auto area = getLocalBounds().reduced(14, 10);

    // Top navigation & oversampling bar
    auto topBar = area.removeFromTop(28);
    prevBtn.setBounds(topBar.removeFromLeft(30));
    topBar.removeFromLeft(4);
    effectMenuBtn.setBounds(topBar.removeFromLeft(66));
    topBar.removeFromLeft(4);
    nextBtn.setBounds(topBar.removeFromLeft(30));
    topBar.removeFromLeft(6);
    searchBtn.setBounds(topBar.removeFromLeft(52));

    auto osArea = topBar.removeFromRight(136);
    const int osW = 42;
    osBtn1x.setBounds(osArea.removeFromLeft(osW));
    osArea.removeFromLeft(4);
    osBtn2x.setBounds(osArea.removeFromLeft(osW));
    osArea.removeFromLeft(4);
    osBtn4x.setBounds(osArea.removeFromLeft(osW));

    // Reserve space for LCD (painted directly at y=44..136)
    area.removeFromTop(104);

    // Compact Gain Staging Strip directly below LCD
    gainStrip.setBounds(area.removeFromTop(54));
    area.removeFromTop(6);

    // Browser overlay covers everything below the gain strip when open
    browserOverlay.setBounds(area);

    // Bottom footswitch section
    const auto& eff = processor.getActiveEffect();
    if (eff.zd2Footswitch) {
        auto fswArea = area.removeFromBottom(62);
        auto toggleRow = fswArea.removeFromTop(24);
        const int halfW = (toggleRow.getWidth() - 6) / 2;
        latchBtn.setBounds(toggleRow.removeFromLeft(halfW));
        toggleRow.removeFromLeft(6);
        unlatchBtn.setBounds(toggleRow);
        fswArea.removeFromTop(4);
        footswitchBar.setBounds(fswArea);
    } else {
        auto fswArea = area.removeFromBottom(36);
        footswitchBar.setBounds(fswArea);
    }

    area.removeFromBottom(8);

    // Dynamic controls viewport & compact 5-column knob grid (fits up to 10 knobs in 2 rows)
    controlsViewport.setBounds(area);
    const int availW = area.getWidth() - (controlsViewport.isVerticalScrollBarShown() ? 10 : 0);
    int y = 0;

    for (auto& r : radioRows) {
        r->setBounds(0, y, availW, 30);
        y += 34;
    }

    if (!radioRows.empty() && !knobTiles.empty()) {
        y += 4;
    }

    const int cols = 5;
    const int colGap = 6;
    const int colW = (availW - colGap * (cols - 1)) / cols;
    const int tileH = 82;
    const int rowGap = 6;

    for (size_t i = 0; i < knobTiles.size(); ++i) {
        const int col = static_cast<int>(i % cols);
        const int row = static_cast<int>(i / cols);
        const int tx = col * (colW + colGap);
        const int ty = y + row * (tileH + rowGap);
        knobTiles[i]->setBounds(tx, ty, colW, tileH);
    }

    const int knobRows = (static_cast<int>(knobTiles.size()) + cols - 1) / cols;
    const int totalH = y + knobRows * (tileH + rowGap);
    controlsContent.setSize(availW, std::max(totalH, area.getHeight()));
}

} // namespace faust2vst3
