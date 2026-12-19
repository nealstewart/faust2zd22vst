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
    nameLabel.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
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
    if (activeIdx == lastActiveIdx) return;
    lastActiveIdx = activeIdx;
    for (int i = 0; i < static_cast<int>(buttons.size()); ++i) {
        buttons[static_cast<size_t>(i)]->setToggleState(i == activeIdx, juce::dontSendNotification);
    }
}

void RadioRowControl::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::charcoalDark);
    g.fillRoundedRectangle(b, 5.0f);
    g.setColour(Palette::charcoalBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 5.0f, 1.0f);
}

void RadioRowControl::resized() {
    auto area = getLocalBounds().reduced(5, 2);
    const int labelW = getWidth() < 360 ? 46 : 54;
    nameLabel.setBounds(area.removeFromLeft(labelW));
    area.removeFromLeft(4);

    const int n = static_cast<int>(buttons.size());
    if (n <= 0) return;
    const int gap = 3;
    const int btnW = std::max(20, (area.getWidth() - gap * (n - 1)) / n);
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
    nameLabel.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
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

    valuePill.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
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
    g.setColour(Palette::charcoal);
    g.fillRoundedRectangle(b, 6.0f);
    g.setColour(Palette::charcoalBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 6.0f, 1.0f);

    auto pillBounds = valuePill.getBounds().toFloat();
    g.setColour(Palette::charcoalDark);
    g.fillRoundedRectangle(pillBounds, 4.0f);
    g.setColour(Palette::charcoalBorder);
    g.drawRoundedRectangle(pillBounds.reduced(0.5f), 4.0f, 1.0f);
}

void KnobTileControl::resized() {
    auto area = getLocalBounds().reduced(4, 3);
    nameLabel.setBounds(area.removeFromTop(14));
    auto pillArea = area.removeFromBottom(17);
    valuePill.setBounds(pillArea.reduced(2, 0));
    slider.setBounds(area.reduced(1, 0));
}

// ============================================================================
// GainStagingStrip — compact shared I/O gain + live headroom/clip meters
// ============================================================================

GainStagingStrip::GainStagingStrip(MultiFxAudioProcessor& proc) : processor(proc) {
    titleLabel.setText("I/O GAIN", juce::dontSendNotification);
    titleLabel.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    titleLabel.setColour(juce::Label::textColourId, Palette::textMuted);
    titleLabel.setJustificationType(juce::Justification::centredLeft);

    inLabel.setText("IN", juce::dontSendNotification);
    inLabel.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    inLabel.setColour(juce::Label::textColourId, Palette::textLight);
    inLabel.setJustificationType(juce::Justification::centredLeft);

    outLabel.setText("OUT", juce::dontSendNotification);
    outLabel.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    outLabel.setColour(juce::Label::textColourId, Palette::textLight);
    outLabel.setJustificationType(juce::Justification::centredLeft);

    inSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    inSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    inSlider.setDoubleClickReturnValue(true, -12.0);
    inSlider.setTooltip("Shared Pre-Chain Input Gain (-24 to +24 dB). Aim for mint (-18 dBFS) for authentic Zoom pedal saturation.");

    outSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    outSlider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    outSlider.setDoubleClickReturnValue(true, 12.0);
    outSlider.setTooltip("Shared Post-Chain Output Gain (-24 to +24 dB). Trim down if the OUT meter turns coral (> 0 dBFS).");

    inValLabel.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    inValLabel.setColour(juce::Label::textColourId, Palette::accentMint);
    inValLabel.setJustificationType(juce::Justification::centred);

    outValLabel.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    outValLabel.setColour(juce::Label::textColourId, Palette::accentMint);
    outValLabel.setJustificationType(juce::Justification::centred);

    inAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "in_gain", inSlider);
    outAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.getAPVTS(), "out_gain", outSlider);

    linkBtn.setClickingTogglesState(false);
    linkBtn.setTooltip("Inverse-link IN and OUT gains so pushing saturation keeps output loudness constant.");
    linkBtn.onClick = [this]() {
        processor.setGainLinked(!processor.isGainLinked());
        tickMeters();
    };

    pedalBtn.setClickingTogglesState(false);
    pedalBtn.setTooltip("PEDAL (-12 dB IN / +12 dB OUT): calibrates DAW level to Zoom's -18 dBFS pedal bus. Click again for RAW (0/0 dB).");
    pedalBtn.onClick = [this]() {
        processor.setPedalCalibration(!processor.isPedalCalibrated());
        tickMeters();
    };

    addAndMakeVisible(titleLabel);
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

    const float nextIn = std::max(-60.0f, (inDb > smoothedInDb) ? inDb : (smoothedInDb - 2.2f));
    const float nextOut = std::max(-60.0f, (outDb > smoothedOutDb) ? outDb : (smoothedOutDb - 2.2f));

    const int nextHot = (inDb > -6.0f) ? 30 : std::max(0, hotInHoldTicks - 1);
    const int nextClip = (outDb > 0.0f) ? 30 : std::max(0, clipOutHoldTicks - 1);

    const bool curLink = processor.isGainLinked();
    const bool curPedal = processor.isPedalCalibrated();
    const float curInVal = static_cast<float>(inSlider.getValue());
    const float curOutVal = static_cast<float>(outSlider.getValue());

    const bool changed = std::fabs(nextIn - smoothedInDb) > 0.05f
                      || std::fabs(nextOut - smoothedOutDb) > 0.05f
                      || nextHot != hotInHoldTicks
                      || nextClip != clipOutHoldTicks
                      || curLink != lastLinkState
                      || curPedal != lastPedalState
                      || std::fabs(curInVal - lastShownInVal) > 0.01f
                      || std::fabs(curOutVal - lastShownOutVal) > 0.01f;

    if (!changed) return;

    smoothedInDb = nextIn;
    smoothedOutDb = nextOut;
    hotInHoldTicks = nextHot;
    clipOutHoldTicks = nextClip;
    lastLinkState = curLink;
    lastPedalState = curPedal;

    linkBtn.setToggleState(curLink, juce::dontSendNotification);
    pedalBtn.setToggleState(curPedal, juce::dontSendNotification);

    if (std::fabs(curInVal - lastShownInVal) > 0.01f) {
        lastShownInVal = curInVal;
        char bufIn[20];
        std::snprintf(bufIn, sizeof(bufIn), "%+.0f", curInVal);
        inValLabel.setText(bufIn, juce::dontSendNotification);
    }
    if (std::fabs(curOutVal - lastShownOutVal) > 0.01f) {
        lastShownOutVal = curOutVal;
        char bufOut[20];
        std::snprintf(bufOut, sizeof(bufOut), "%+.0f", curOutVal);
        outValLabel.setText(bufOut, juce::dontSendNotification);
    }

    repaint();
}

void GainStagingStrip::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::charcoal);
    g.fillRoundedRectangle(b, 6.0f);
    g.setColour(Palette::charcoalBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 6.0f, 1.0f);

    for (auto* lbl : { &inValLabel, &outValLabel }) {
        auto pb = lbl->getBounds().toFloat();
        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(pb, 4.0f);
        g.setColour(Palette::charcoalBorder);
        g.drawRoundedRectangle(pb.reduced(0.5f), 4.0f, 1.0f);
    }

    if (hotInHoldTicks > 0 && !processor.isPedalCalibrated()) {
        auto pb = pedalBtn.getBounds().toFloat().expanded(1.2f);
        g.setColour(Palette::meterAmber);
        g.drawRoundedRectangle(pb, 5.0f, 1.5f);
    }

    // Thin live meter bar under IN slider
    if (!inMeterBounds.isEmpty()) {
        auto bar = inMeterBounds.toFloat();
        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(bar, 1.5f);
        const float norm = std::clamp((smoothedInDb + 48.0f) / 48.0f, 0.0f, 1.0f);
        if (norm > 0.01f) {
            juce::Colour fillCol = Palette::accentMint;
            if (smoothedInDb > -3.0f) fillCol = Palette::meterCoral;
            else if (smoothedInDb > -12.0f) fillCol = Palette::meterAmber;
            g.setColour(fillCol);
            g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * norm), 1.5f);
        }
    }

    // Thin live meter bar under OUT slider
    if (!outMeterBounds.isEmpty()) {
        auto bar = outMeterBounds.toFloat();
        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(bar, 1.5f);
        const float norm = std::clamp((smoothedOutDb + 48.0f) / 54.0f, 0.0f, 1.0f);
        if (norm > 0.01f) {
            juce::Colour fillCol = (smoothedOutDb > 0.0f || clipOutHoldTicks > 0)
                ? Palette::meterCoral
                : (smoothedOutDb > -3.0f ? Palette::meterAmber : Palette::accentMint);
            g.setColour(fillCol);
            g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * norm), 1.5f);
        }
    }
}

void GainStagingStrip::resized() {
    auto area = getLocalBounds().reduced(7, 5);

    auto topRow = area.removeFromTop(18);
    pedalBtn.setBounds(topRow.removeFromRight(46));
    topRow.removeFromRight(4);
    linkBtn.setBounds(topRow.removeFromRight(42));
    titleLabel.setBounds(topRow);

    area.removeFromTop(3);

    auto inRow = area.removeFromTop(21);
    inLabel.setBounds(inRow.removeFromLeft(24));
    inValLabel.setBounds(inRow.removeFromRight(36).reduced(0, 1));
    inRow.removeFromRight(4);
    inMeterBounds = inRow.removeFromBottom(3);
    inSlider.setBounds(inRow);

    area.removeFromTop(3);

    auto outRow = area.removeFromTop(21);
    outLabel.setBounds(outRow.removeFromLeft(24));
    outValLabel.setBounds(outRow.removeFromRight(36).reduced(0, 1));
    outRow.removeFromRight(4);
    outMeterBounds = outRow.removeFromBottom(3);
    outSlider.setBounds(outRow);
}

// ============================================================================
// FootswitchBar — controls focused slot engage/bypass (latch or momentary)
// ============================================================================

FootswitchBar::FootswitchBar(MultiFxAudioProcessor& proc) : processor(proc) {
    setRepaintsOnMouseActivity(true);
}

void FootswitchBar::paint(juce::Graphics& g) {
    const int slotIdx = processor.getFocusedSlotIndex();
    const bool hasFx = processor.hasFocusedEffect();
    const bool engaged = hasFx && !processor.isSlotBypassed(slotIdx);
    auto b = getLocalBounds().toFloat().reduced(0.5f);

    juce::Colour bg;
    if (!hasFx) {
        bg = Palette::charcoalDark;
    } else if (engaged) {
        bg = pressed ? Palette::lcdMintBg : (hovered ? Palette::lcdMintBg : Palette::accentMint);
    } else {
        bg = pressed ? Palette::charcoalDark : (hovered ? Palette::charcoalLight : Palette::charcoal);
    }

    g.setColour(bg);
    g.fillRoundedRectangle(b, 6.0f);
    g.setColour(engaged ? Palette::lcdInk : Palette::charcoalBorder);
    g.drawRoundedRectangle(b, 6.0f, engaged ? 1.8f : 1.2f);

    const float ledR = 5.0f;
    const float ledCx = b.getX() + 20.0f;
    const float ledCy = b.getCentreY();
    g.setColour(engaged ? Palette::lcdInk : Palette::charcoalLight);
    g.fillEllipse(ledCx - ledR, ledCy - ledR, ledR * 2.0f, ledR * 2.0f);

    juce::String text = "SLOT " + juce::String(slotIdx + 1);
    if (!hasFx) text += " EMPTY";
    else text += engaged ? " ENGAGED" : " BYPASSED";

    g.setColour(engaged ? Palette::lcdInk : Palette::textMuted);
    g.setFont(juce::Font(juce::FontOptions(12.5f, juce::Font::bold)));
    g.drawText(text, getLocalBounds(), juce::Justification::centred);
}

void FootswitchBar::mouseDown(const juce::MouseEvent&) {
    const int slotIdx = processor.getFocusedSlotIndex();
    const auto* eff = processor.getFocusedEffect();
    if (!eff) return;

    pressed = true;
    if (eff->zd2Footswitch && processor.isSlotUnlatchMode(slotIdx)) {
        processor.setSlotBypassed(slotIdx, false);
    } else {
        processor.setSlotBypassed(slotIdx, !processor.isSlotBypassed(slotIdx));
    }
    repaint();
}

void FootswitchBar::mouseUp(const juce::MouseEvent&) {
    pressed = false;
    const int slotIdx = processor.getFocusedSlotIndex();
    const auto* eff = processor.getFocusedEffect();
    if (eff && eff->zd2Footswitch && processor.isSlotUnlatchMode(slotIdx)) {
        processor.setSlotBypassed(slotIdx, true);
    }
    repaint();
}

// ============================================================================
// ChainStrip — 6-slot drag-and-drop signal chain (IN -> OUT)
// ============================================================================

ChainStrip::ChainStrip(MultiFxAudioProcessor& proc, std::function<void()> onOpenLib)
    : processor(proc), onRequestOpenLibrary(std::move(onOpenLib)) {
    setRepaintsOnMouseActivity(true);
    setTooltip("Signal flows left to right. Drop effects from the Library, drag slots to reorder, click to edit.");
}

juce::Rectangle<int> ChainStrip::slotBounds(int slotIdx) const {
    constexpr int n = MultiFxAudioProcessor::kMaxChainSlots;
    auto area = getLocalBounds().reduced(6, 5);
    const int arrowW = 12;
    const int totalArrows = arrowW * (n - 1);
    const int cardW = std::max(40, (area.getWidth() - totalArrows) / n);
    const int x = area.getX() + slotIdx * (cardW + arrowW);
    const int w = (slotIdx == n - 1) ? (area.getRight() - x) : cardW;
    return { x, area.getY(), w, area.getHeight() };
}

juce::Rectangle<int> ChainStrip::ledHitBounds(const juce::Rectangle<int>& card) const {
    return { card.getX() + 2, card.getY() + 2, 18, 18 };
}

juce::Rectangle<int> ChainStrip::clearHitBounds(const juce::Rectangle<int>& card) const {
    return { card.getRight() - 20, card.getY() + 2, 18, 18 };
}

int ChainStrip::slotAtPoint(juce::Point<int> pt) const {
    for (int s = 0; s < MultiFxAudioProcessor::kMaxChainSlots; ++s) {
        if (slotBounds(s).contains(pt)) return s;
    }
    return -1;
}

void ChainStrip::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::enclosurePanel);
    g.fillRoundedRectangle(b, 7.0f);
    g.setColour(Palette::enclosureBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 7.0f, 1.0f);

    const auto& reg = getEffectRegistry();
    const int focused = processor.getFocusedSlotIndex();

    for (int s = 0; s < MultiFxAudioProcessor::kMaxChainSlots; ++s) {
        const auto card = slotBounds(s);
        const auto cardF = card.toFloat();

        if (s > 0) {
            const auto prevCard = slotBounds(s - 1);
            juce::Rectangle<int> arrowRect(prevCard.getRight(), card.getY(), card.getX() - prevCard.getRight(), card.getHeight());
            g.setColour(Palette::accentMint.withAlpha(0.75f));
            g.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
            g.drawText(">", arrowRect, juce::Justification::centred);
        }

        const int effIdx = processor.getSlotEffectIndex(s);
        const bool hasFx = (effIdx >= 0 && effIdx < static_cast<int>(reg.size()));
        const bool bypassed = processor.isSlotBypassed(s);
        const bool isFocused = (s == focused);
        const bool isDropTarget = (s == dragTargetSlot);
        const bool isHover = (s == hoveredSlot);

        juce::Colour bg = hasFx
            ? (isFocused ? Palette::charcoal : (isHover ? Palette::charcoalLight : Palette::charcoalDark))
            : (isHover ? Palette::enclosureBlue : juce::Colour(0xff1d4482));
        g.setColour(bg);
        g.fillRoundedRectangle(cardF, 6.0f);

        juce::Colour borderCol = isDropTarget ? Palette::meterAmber
                               : (isFocused ? Palette::accentMint
                               : (hasFx ? Palette::charcoalBorder : juce::Colour(0xff3b6db8)));
        g.setColour(borderCol);
        g.drawRoundedRectangle(cardF.reduced(0.75f), 6.0f, (isFocused || isDropTarget) ? 2.0f : 1.0f);

        if (hasFx) {
            const auto& eff = reg[static_cast<size_t>(effIdx)];

            // Bypass LED
            const auto ledR = ledHitBounds(card).toFloat().withSizeKeepingCentre(9.0f, 9.0f);
            g.setColour(bypassed ? Palette::charcoalLight : Palette::accentMint);
            g.fillEllipse(ledR);
            g.setColour(Palette::charcoalBorder);
            g.drawEllipse(ledR, 1.0f);

            // Badge pill
            juce::Rectangle<float> badgeR(ledR.getRight() + 4.0f, cardF.getY() + 4.0f, 30.0f, 15.0f);
            g.setColour(Palette::enclosureBlue);
            g.fillRoundedRectangle(badgeR, 3.0f);
            g.setColour(Palette::textLight);
            g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
            g.drawText(eff.zd2Badge.empty() ? "FX" : eff.zd2Badge, badgeR.toNearestInt(), juce::Justification::centred);

            // Clear 'x' button
            const auto clr = clearHitBounds(card);
            g.setColour(Palette::textMuted.withAlpha(0.8f));
            g.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
            g.drawText("x", clr, juce::Justification::centred);

            // Effect title on bottom row
            auto titleR = card.reduced(5, 3);
            titleR.removeFromTop(18);
            g.setColour(bypassed ? Palette::textMuted.withAlpha(0.55f) : Palette::textLight);
            g.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
            const juce::String name = eff.zd2Display.empty() ? juce::String(eff.name) : juce::String(eff.zd2Display);
            g.drawFittedText(name, titleR, juce::Justification::centredLeft, 1);
        } else {
            auto inner = card.reduced(6, 4);
            auto top = inner.removeFromTop(16);
            g.setColour(Palette::lcdMintBg.withAlpha(0.75f));
            g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
            g.drawText("SLOT " + juce::String(s + 1), top, juce::Justification::centredLeft);

            g.setColour(Palette::textMuted.withAlpha(0.75f));
            g.setFont(juce::Font(juce::FontOptions(11.0f)));
            g.drawText("+ Drop", inner, juce::Justification::centredLeft);
        }
    }
}

void ChainStrip::mouseMove(const juce::MouseEvent& e) {
    const int s = slotAtPoint(e.getPosition());
    if (s != hoveredSlot) {
        hoveredSlot = s;
        repaint();
    }
}

void ChainStrip::mouseExit(const juce::MouseEvent&) {
    if (hoveredSlot != -1) {
        hoveredSlot = -1;
        repaint();
    }
}

void ChainStrip::mouseDown(const juce::MouseEvent& e) {
    mouseDownSlot = slotAtPoint(e.getPosition());
    dragStarted = false;
}

void ChainStrip::mouseDrag(const juce::MouseEvent& e) {
    if (dragStarted || mouseDownSlot < 0) return;
    if (processor.getSlotEffectIndex(mouseDownSlot) < 0) return;
    if (e.getDistanceFromDragStart() < 5) return;

    if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this)) {
        dragStarted = true;
        const auto card = slotBounds(mouseDownSlot);
        auto snap = createComponentSnapshot(card, true, 1.0f);
        const juce::Point<int> offset = card.getTopLeft() - e.getMouseDownPosition();
        container->startDragging("slot:" + juce::String(mouseDownSlot),
                                 this,
                                 juce::ScaledImage(snap),
                                 false,
                                 &offset);
    }
}

void ChainStrip::mouseUp(const juce::MouseEvent& e) {
    if (dragStarted) {
        dragStarted = false;
        mouseDownSlot = -1;
        return;
    }

    const int s = slotAtPoint(e.getPosition());
    mouseDownSlot = -1;
    if (s < 0) return;

    const auto card = slotBounds(s);
    const bool hasFx = processor.getSlotEffectIndex(s) >= 0;

    if (hasFx && ledHitBounds(card).contains(e.getPosition())) {
        processor.setSlotBypassed(s, !processor.isSlotBypassed(s));
        repaint();
        return;
    }
    if (hasFx && clearHitBounds(card).contains(e.getPosition())) {
        processor.clearSlot(s);
        repaint();
        return;
    }

    processor.selectSlot(s);
    if (!hasFx && onRequestOpenLibrary) {
        onRequestOpenLibrary();
    }
    repaint();
}

bool ChainStrip::isInterestedInDragSource(const SourceDetails& details) {
    const juce::String desc = details.description.toString();
    return desc.startsWith("fx:") || desc.startsWith("slot:");
}

void ChainStrip::itemDragEnter(const SourceDetails& details) {
    itemDragMove(details);
}

void ChainStrip::itemDragMove(const SourceDetails& details) {
    const int s = slotAtPoint(details.localPosition);
    if (s != dragTargetSlot) {
        dragTargetSlot = s;
        repaint();
    }
}

void ChainStrip::itemDragExit(const SourceDetails&) {
    if (dragTargetSlot != -1) {
        dragTargetSlot = -1;
        repaint();
    }
}

void ChainStrip::itemDropped(const SourceDetails& details) {
    const int target = slotAtPoint(details.localPosition);
    dragTargetSlot = -1;
    repaint();
    if (target < 0) return;

    const juce::String desc = details.description.toString();
    if (desc.startsWith("fx:")) {
        const int effIdx = desc.substring(3).getIntValue();
        processor.setSlotEffect(target, effIdx);
        processor.selectSlot(target);
    } else if (desc.startsWith("slot:")) {
        const int fromSlot = desc.substring(5).getIntValue();
        processor.swapSlots(fromSlot, target);
    }
}

// ============================================================================
// EffectLibraryPanel — docked right-hand searchable + draggable effect library
// ============================================================================

EffectLibraryPanel::ListCanvas::ListCanvas(EffectLibraryPanel& o) : owner(o) {
    setRepaintsOnMouseActivity(true);
    setTooltip("Drag any effect into a Signal Chain slot, or double-click to load into the focused slot.");
}

int EffectLibraryPanel::ListCanvas::rowHeight(int idx) const {
    if (idx < 0 || idx >= static_cast<int>(items.size())) return 0;
    return items[static_cast<size_t>(idx)].isHeader ? 21 : 32;
}

int EffectLibraryPanel::ListCanvas::rowTopY(int idx) const {
    int y = 0;
    for (int i = 0; i < idx && i < static_cast<int>(items.size()); ++i) {
        y += rowHeight(i);
    }
    return y;
}

int EffectLibraryPanel::ListCanvas::totalHeight() const {
    return rowTopY(static_cast<int>(items.size()));
}

int EffectLibraryPanel::ListCanvas::rowAtY(int y) const {
    int cur = 0;
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        const int h = rowHeight(i);
        if (y >= cur && y < cur + h) return i;
        cur += h;
    }
    return -1;
}

void EffectLibraryPanel::ListCanvas::mouseMove(const juce::MouseEvent& e) {
    const int idx = rowAtY(e.y);
    if (idx != hoveredRow) {
        hoveredRow = idx;
        repaint();
    }
}

void EffectLibraryPanel::ListCanvas::mouseExit(const juce::MouseEvent&) {
    if (hoveredRow != -1) {
        hoveredRow = -1;
        repaint();
    }
}

void EffectLibraryPanel::ListCanvas::mouseDown(const juce::MouseEvent& e) {
    mouseDownRow = rowAtY(e.y);
    dragStarted = false;
}

void EffectLibraryPanel::ListCanvas::mouseDrag(const juce::MouseEvent& e) {
    if (dragStarted || mouseDownRow < 0 || mouseDownRow >= static_cast<int>(items.size())) return;
    if (e.getDistanceFromDragStart() < 5) return;

    const auto& item = items[static_cast<size_t>(mouseDownRow)];
    if (item.isHeader || item.effectIndex < 0) return;

    if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this)) {
        dragStarted = true;
        const juce::Rectangle<int> rowRect(0, rowTopY(mouseDownRow), getWidth(), rowHeight(mouseDownRow));
        auto snap = createComponentSnapshot(rowRect, true, 1.0f);
        const juce::Point<int> offset = rowRect.getTopLeft() - e.getMouseDownPosition();
        container->startDragging("fx:" + juce::String(item.effectIndex),
                                 this,
                                 juce::ScaledImage(snap),
                                 false,
                                 &offset);
    }
}

void EffectLibraryPanel::ListCanvas::mouseDoubleClick(const juce::MouseEvent& e) {
    const int idx = rowAtY(e.y);
    if (idx >= 0 && idx < static_cast<int>(items.size())) {
        const auto& item = items[static_cast<size_t>(idx)];
        if (!item.isHeader && item.effectIndex >= 0 && owner.onLoad) {
            owner.onLoad(item.effectIndex);
        }
    }
}

void EffectLibraryPanel::ListCanvas::paint(juce::Graphics& g) {
    g.fillAll(Palette::charcoal);

    if (items.empty()) {
        g.setColour(Palette::textMuted);
        g.setFont(juce::Font(juce::FontOptions(12.0f)));
        g.drawText("No matching effects", getLocalBounds().reduced(10), juce::Justification::centred);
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
            g.fillRoundedRectangle(row.reduced(2, 2).toFloat(), 4.0f);
            g.setColour(Palette::accentMint);
            g.setFont(juce::Font(juce::FontOptions(10.5f, juce::Font::bold)));
            g.drawText(item.headerText, row.reduced(8, 0), juce::Justification::centredLeft);
        } else if (item.effectIndex >= 0 && item.effectIndex < static_cast<int>(reg.size())) {
            const auto& eff = reg[static_cast<size_t>(item.effectIndex)];
            const bool isActive = (item.effectIndex == activeIdx);
            const bool isHover = (i == hoveredRow);

            juce::Colour bg = isActive ? Palette::accentMint
                            : (isHover ? Palette::charcoalLight : Palette::charcoalDark);
            g.setColour(bg);
            g.fillRoundedRectangle(row.reduced(2, 2).toFloat(), 5.0f);
            g.setColour(isHover && !isActive ? Palette::accentMint : Palette::charcoalBorder);
            g.drawRoundedRectangle(row.reduced(2, 2).toFloat(), 5.0f, 1.0f);

            auto inner = row.reduced(7, 4);

            auto badge = inner.removeFromLeft(28).reduced(0, 2);
            g.setColour(isActive ? Palette::lcdInk : Palette::enclosureBlue);
            g.fillRoundedRectangle(badge.toFloat(), 3.0f);
            g.setColour(isActive ? Palette::lcdMintBg : Palette::textLight);
            g.setFont(juce::Font(juce::FontOptions(10.5f, juce::Font::bold)));
            g.drawText(eff.zd2Badge.empty() ? "FX" : eff.zd2Badge, badge, juce::Justification::centred);

            inner.removeFromLeft(6);

            // Drag handle indicator on right
            auto grip = inner.removeFromRight(14);
            g.setColour(isActive ? Palette::lcdInkSubtle : Palette::accentMint.withAlpha(0.65f));
            g.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
            g.drawText("::", grip, juce::Justification::centred);

            const juce::String title = eff.zd2Display.empty() ? juce::String(eff.name) : juce::String(eff.zd2Display);
            g.setColour(isActive ? Palette::lcdInk : Palette::textLight);
            g.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
            g.drawFittedText(title, inner, juce::Justification::centredLeft, 1);
        }

        y += h;
    }
}

EffectLibraryPanel::EffectLibraryPanel(MultiFxAudioProcessor& proc,
                                       std::function<void(int)> onLoadIntoFocused)
    : processor(proc),
      onLoad(std::move(onLoadIntoFocused)),
      listCanvas(*this) {
    headerLabel.setText("LIBRARY", juce::dontSendNotification);
    headerLabel.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
    headerLabel.setColour(juce::Label::textColourId, Palette::accentMint);
    headerLabel.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(headerLabel);

    searchBox.setTextToShowWhenEmpty("Search effects...", Palette::textMuted.withAlpha(0.65f));
    searchBox.setColour(juce::TextEditor::backgroundColourId, Palette::charcoalDark);
    searchBox.setColour(juce::TextEditor::textColourId, Palette::textLight);
    searchBox.setColour(juce::TextEditor::outlineColourId, Palette::charcoalBorder);
    searchBox.setColour(juce::TextEditor::focusedOutlineColourId, Palette::accentMint);
    searchBox.setColour(juce::CaretComponent::caretColourId, Palette::accentMint);
    searchBox.setFont(juce::Font(juce::FontOptions(12.0f)));
    searchBox.addListener(this);
    addAndMakeVisible(searchBox);

    clearBtn.setTooltip("Clear search");
    clearBtn.onClick = [this]() {
        searchBox.clear();
        searchBox.grabKeyboardFocus();
        rebuildFilteredList();
        resized();
    };
    addChildComponent(clearBtn);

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

EffectLibraryPanel::~EffectLibraryPanel() {
    searchBox.removeListener(this);
}

void EffectLibraryPanel::refreshSelection() {
    listCanvas.repaint();
}

void EffectLibraryPanel::focusSearch() {
    searchBox.grabKeyboardFocus();
}

void EffectLibraryPanel::updateCategoryButtonStates() {
    for (size_t i = 0; i < categoryButtons.size() && i < categories.size(); ++i) {
        categoryButtons[i]->setToggleState(categories[i] == selectedCategory, juce::dontSendNotification);
    }
}

void EffectLibraryPanel::textEditorTextChanged(juce::TextEditor&) {
    rebuildFilteredList();
    resized();
}

void EffectLibraryPanel::textEditorReturnKeyPressed(juce::TextEditor&) {
    for (const auto& item : listCanvas.items) {
        if (!item.isHeader && item.effectIndex >= 0 && onLoad) {
            onLoad(item.effectIndex);
            return;
        }
    }
}

void EffectLibraryPanel::textEditorEscapeKeyPressed(juce::TextEditor&) {
    if (searchBox.getText().isNotEmpty()) {
        searchBox.clear();
        rebuildFilteredList();
        resized();
    }
}

void EffectLibraryPanel::rebuildFilteredList() {
    const juce::String query = searchBox.getText().trim().toLowerCase();
    clearBtn.setVisible(query.isNotEmpty());

    const auto& reg = getEffectRegistry();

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

void EffectLibraryPanel::paint(juce::Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(Palette::charcoal);
    g.fillRoundedRectangle(b, 7.0f);
    g.setColour(Palette::charcoalBorder);
    g.drawRoundedRectangle(b.reduced(0.5f), 7.0f, 1.0f);
}

void EffectLibraryPanel::resized() {
    auto area = getLocalBounds().reduced(8);

    headerLabel.setBounds(area.removeFromTop(18));
    area.removeFromTop(4);

    auto searchRow = area.removeFromTop(24);
    if (clearBtn.isVisible()) {
        clearBtn.setBounds(searchRow.removeFromRight(24));
        searchRow.removeFromRight(4);
    }
    searchBox.setBounds(searchRow);
    area.removeFromTop(6);

    // Compact wrapped category pills
    const int pillH = 20;
    const int gap = 3;
    int x = area.getX();
    int y = area.getY();
    const int maxX = area.getRight();

    for (size_t i = 0; i < categoryButtons.size(); ++i) {
        const int labelLen = static_cast<int>(categories[i].size());
        const int pillW = std::clamp(labelLen * 7 + 14, 36, 92);
        if (x + pillW > maxX && x > area.getX()) {
            x = area.getX();
            y += pillH + gap;
        }
        categoryButtons[i]->setBounds(x, y, std::min(pillW, maxX - x), pillH);
        x += pillW + gap;
    }

    const int catBlockH = (y - area.getY()) + pillH;
    area.removeFromTop(catBlockH + 6);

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
      chainStrip(p, [this]() {
          if (!libraryOpen) setLibraryVisible(true);
          libraryPanel.focusSearch();
      }),
      gainStrip(p),
      footswitchBar(p),
      libraryPanel(p, [this](int effIdx) {
          processor.setSlotEffect(processor.getFocusedSlotIndex(), effIdx);
      }) {
    setLookAndFeel(&lookAndFeel);

    osBtn1x.onClick = [this]() { processor.setOversamplingIndex(0); };
    osBtn2x.onClick = [this]() { processor.setOversamplingIndex(1); };
    osBtn4x.onClick = [this]() { processor.setOversamplingIndex(2); };
    osBtn1x.setTooltip("1x native sample rate (0 samples PDC latency)");
    osBtn2x.setTooltip("2x shared polyphase IIR oversampling across the chain");
    osBtn4x.setTooltip("4x shared polyphase IIR oversampling across the chain");

    masterBypassBtn.setClickingTogglesState(false);
    masterBypassBtn.setTooltip("Master bypass for the entire signal chain");
    masterBypassBtn.onClick = [this]() {
        processor.setBypassed(!processor.isBypassed());
        updateHeaderStates();
    };

    libraryToggleBtn.setClickingTogglesState(false);
    libraryToggleBtn.setTooltip("Show or hide the Effect Library drawer");
    libraryToggleBtn.onClick = [this]() {
        setLibraryVisible(!libraryOpen);
    };

    latchBtn.onClick = [this]() {
        processor.setSlotUnlatchMode(processor.getFocusedSlotIndex(), false);
        updateHeaderStates();
    };
    unlatchBtn.onClick = [this]() {
        const int s = processor.getFocusedSlotIndex();
        processor.setSlotUnlatchMode(s, true);
        processor.setSlotBypassed(s, true);
        updateHeaderStates();
    };
    latchBtn.setTooltip("Latch mode: click footswitch to toggle focused slot on/off");
    unlatchBtn.setTooltip("Unlatch mode: hold footswitch to momentarily engage focused slot");

    addAndMakeVisible(osBtn1x);
    addAndMakeVisible(osBtn2x);
    addAndMakeVisible(osBtn4x);
    addAndMakeVisible(masterBypassBtn);
    addAndMakeVisible(libraryToggleBtn);
    addAndMakeVisible(chainStrip);
    addAndMakeVisible(gainStrip);

    controlsViewport.setViewedComponent(&controlsContent, false);
    controlsViewport.setScrollBarsShown(true, false);
    addAndMakeVisible(controlsViewport);

    addChildComponent(latchBtn);
    addChildComponent(unlatchBtn);
    addAndMakeVisible(footswitchBar);

    addChildComponent(libraryPanel);

    libraryOpen = processor.isLibraryOpen();
    libraryPanel.setVisible(libraryOpen);
    setSize(libraryOpen ? kExpandedWidth : kCollapsedWidth, kWindowHeight);

    rebuildControlsForFocusedSlot();
    lastUiStateVersion = processor.getUiStateVersion();
    startTimerHz(20);
}

MultiFxAudioProcessorEditor::~MultiFxAudioProcessorEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void MultiFxAudioProcessorEditor::setLibraryVisible(bool open) {
    libraryOpen = open;
    processor.setLibraryOpen(open);
    libraryPanel.setVisible(open);
    updateHeaderStates();
    setSize(open ? kExpandedWidth : kCollapsedWidth, kWindowHeight);
    resized();
    repaint();
}

void MultiFxAudioProcessorEditor::rebuildControlsForFocusedSlot() {
    const int slotIdx = processor.getFocusedSlotIndex();
    const int effIdx = processor.getSlotEffectIndex(slotIdx);
    displayedSlotIndex = slotIdx;
    displayedEffectIndex = effIdx;

    radioRows.clear();
    knobTiles.clear();
    controlsContent.removeAllChildren();

    const auto* eff = processor.getFocusedEffect();
    if (eff != nullptr) {
        const int maxSlots = std::min(getMaxParamSlots(), MultiFxAudioProcessor::kMaxSlotParams);
        for (size_t i = 0; i < eff->params.size() && i < static_cast<size_t>(maxSlots); ++i) {
            const auto& pm = eff->params[i];
            const juce::String pid = MultiFxAudioProcessor::slotParamId(slotIdx, static_cast<int>(i));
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
        latchBtn.setVisible(eff->zd2Footswitch);
        unlatchBtn.setVisible(eff->zd2Footswitch);
    } else {
        latchBtn.setVisible(false);
        unlatchBtn.setVisible(false);
    }

    updateHeaderStates();
    chainStrip.repaint();
    libraryPanel.refreshSelection();
    resized();
    repaint();
}

void MultiFxAudioProcessorEditor::updateHeaderStates() {
    const int osIdx = processor.getOversamplingIndex();
    displayedOsIndex = osIdx;
    osBtn1x.setToggleState(osIdx == 0, juce::dontSendNotification);
    osBtn2x.setToggleState(osIdx == 1, juce::dontSendNotification);
    osBtn4x.setToggleState(osIdx == 2, juce::dontSendNotification);

    const bool masterByp = processor.isBypassed();
    displayedMasterBypass = masterByp;
    masterBypassBtn.setButtonText(masterByp ? "BYPASSED" : "CHAIN ON");
    masterBypassBtn.setToggleState(!masterByp, juce::dontSendNotification);

    libraryToggleBtn.setButtonText(libraryOpen ? "LIBRARY <" : "LIBRARY >");
    libraryToggleBtn.setToggleState(libraryOpen, juce::dontSendNotification);

    const int slotIdx = processor.getFocusedSlotIndex();
    const bool unlatch = processor.isSlotUnlatchMode(slotIdx);
    latchBtn.setToggleState(!unlatch, juce::dontSendNotification);
    unlatchBtn.setToggleState(unlatch, juce::dontSendNotification);

    footswitchBar.repaint();
}

void MultiFxAudioProcessorEditor::timerCallback() {
    const uint32_t ver = processor.getUiStateVersion();
    const int curSlot = processor.getFocusedSlotIndex();
    const int curEff = processor.getSlotEffectIndex(curSlot);

    if (ver != lastUiStateVersion) {
        lastUiStateVersion = ver;
        if (curSlot != displayedSlotIndex || curEff != displayedEffectIndex) {
            rebuildControlsForFocusedSlot();
        } else {
            updateHeaderStates();
            chainStrip.repaint();
            repaint();
        }
    } else {
        const int curOs = processor.getOversamplingIndex();
        const bool curByp = processor.isBypassed();
        if (curOs != displayedOsIndex || curByp != displayedMasterBypass) {
            updateHeaderStates();
        }
    }

    for (auto& r : radioRows) {
        r->syncFromParam();
    }
    gainStrip.tickMeters();
}

void MultiFxAudioProcessorEditor::paint(juce::Graphics& g) {
    auto full = getLocalBounds().toFloat();

    // Flat blue pedalboard enclosure
    g.fillAll(Palette::enclosureBorder);
    g.setColour(Palette::enclosureBlue);
    g.fillRoundedRectangle(full.reduced(3.0f), 10.0f);
    g.setColour(Palette::enclosureBorder);
    g.drawRoundedRectangle(full.reduced(3.0f), 10.0f, 2.0f);

    // Header title + active slot count badge
    if (!headerRect.isEmpty()) {
        auto h = headerRect;
        g.setColour(Palette::textLight);
        g.setFont(juce::Font(juce::FontOptions(14.0f, juce::Font::bold)));
        const juce::String title = juce::String(getPluginDisplayName()).toUpperCase();
        const int titleW = std::min(180, static_cast<int>(title.length()) * 9 + 8);
        auto titleArea = h.removeFromLeft(titleW);
        g.drawFittedText(title, titleArea, juce::Justification::centredLeft, 1);

        h.removeFromLeft(6);
        auto pill = h.removeFromLeft(36).reduced(0, 2).toFloat();
        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(pill, 4.0f);
        g.setColour(Palette::charcoalBorder);
        g.drawRoundedRectangle(pill, 4.0f, 1.0f);
        g.setColour(Palette::accentMint);
        g.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
        g.drawText(juce::String(processor.getActiveSlotCount()) + "/" + juce::String(MultiFxAudioProcessor::kMaxChainSlots),
                   pill.toNearestInt(), juce::Justification::centred);

        // "OS" label just left of osBtn1x
        juce::Rectangle<int> osLbl(osBtn1x.getX() - 24, headerRect.getY(), 22, headerRect.getHeight());
        g.setColour(Palette::textMuted);
        g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
        g.drawText("OS", osLbl, juce::Justification::centredRight);
    }

    // Editor panel background
    if (!editorPanelRect.isEmpty()) {
        auto ep = editorPanelRect.toFloat();
        g.setColour(Palette::enclosurePanel);
        g.fillRoundedRectangle(ep, 7.0f);
        g.setColour(Palette::enclosureBorder);
        g.drawRoundedRectangle(ep.reduced(0.5f), 7.0f, 1.0f);
    }

    // Mint-green LCD screen
    if (!lcdRect.isEmpty()) {
        auto lcd = lcdRect.toFloat();
        g.setColour(Palette::lcdMintBg);
        g.fillRoundedRectangle(lcd, 6.0f);
        g.setColour(Palette::lcdMintBorder);
        g.drawRoundedRectangle(lcd, 6.0f, 2.0f);

        auto inner = lcd.reduced(8.0f, 5.0f);
        auto topRow = inner.removeFromTop(23.0f);
        auto badgeBox = topRow.removeFromLeft(30.0f).withHeight(21.0f);

        const int slotIdx = processor.getFocusedSlotIndex();
        const auto* eff = processor.getFocusedEffect();

        g.setColour(Palette::lcdInk);
        g.fillRoundedRectangle(badgeBox, 4.0f);
        g.setColour(Palette::lcdMintBg);
        g.setFont(juce::Font(juce::FontOptions(12.5f, juce::Font::bold)));
        g.drawText(eff ? (eff->zd2Badge.empty() ? "FX" : eff->zd2Badge) : "---",
                   badgeBox.toNearestInt(), juce::Justification::centred);

        topRow.removeFromLeft(7.0f);

        juce::String metaText = "SLOT " + juce::String(slotIdx + 1);
        if (eff && !eff->category.empty()) {
            metaText += " | " + juce::String(eff->category);
        }
        auto infoArea = topRow.removeFromRight(140.0f);
        g.setColour(Palette::lcdInkSubtle);
        g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
        g.drawFittedText(metaText, infoArea.toNearestInt(), juce::Justification::centredRight, 1);

        g.setColour(Palette::lcdInk);
        g.setFont(juce::Font(juce::FontOptions(16.5f, juce::Font::bold)));
        const juce::String lcdTitle = eff
            ? (eff->zd2Display.empty() ? juce::String(eff->name) : juce::String(eff->zd2Display))
            : "Empty Slot";
        g.drawFittedText(lcdTitle, topRow.toNearestInt(), juce::Justification::centredLeft, 1);

        g.setColour(Palette::lcdInkSubtle.withAlpha(0.35f));
        g.drawHorizontalLine(static_cast<int>(inner.getY() + 1.0f), inner.getX(), inner.getRight());
        inner.removeFromTop(3.0f);

        juce::String descText;
        if (eff) {
            descText = eff->description.empty() ? juce::String(eff->name) : juce::String(eff->description);
        } else {
            descText = "Drag an effect from the Library onto this slot, or double-click any effect.";
        }
        g.setColour(Palette::lcdInk);
        g.setFont(juce::Font(juce::FontOptions(11.5f)));
        g.drawFittedText(descText, inner.toNearestInt(), juce::Justification::topLeft, 3, 0.90f);
    }

    // Empty-slot cue inside controls area when focused slot has no effect
    if (!processor.hasFocusedEffect() && !controlsViewport.getBounds().isEmpty()) {
        auto cb = controlsViewport.getBounds().toFloat().reduced(2.0f);
        g.setColour(Palette::charcoalDark);
        g.fillRoundedRectangle(cb, 6.0f);
        g.setColour(juce::Colour(0xff3b6db8));
        g.drawRoundedRectangle(cb, 6.0f, 1.5f);
        g.setColour(Palette::textMuted);
        g.setFont(juce::Font(juce::FontOptions(12.5f, juce::Font::bold)));
        g.drawText("Slot " + juce::String(processor.getFocusedSlotIndex() + 1)
                       + " is empty  -  drag an effect from the Library or double-click one",
                   cb.toNearestInt(), juce::Justification::centred);
    }
}

void MultiFxAudioProcessorEditor::resized() {
    auto area = getLocalBounds().reduced(kOuterPad, 11);

    // Fixed-width main pedalboard column on the left (stays anchored when Library toggles)
    auto mainCol = area.removeFromLeft(kMainColumnWidth);

    if (libraryOpen) {
        area.removeFromLeft(kColumnGap);
        libraryPanel.setBounds(area);
    }

    // 1. Compact Global Header (26px)
    headerRect = mainCol.removeFromTop(26);
    auto hRight = headerRect;
    libraryToggleBtn.setBounds(hRight.removeFromRight(84));
    hRight.removeFromRight(6);
    masterBypassBtn.setBounds(hRight.removeFromRight(76));
    hRight.removeFromRight(8);
    osBtn4x.setBounds(hRight.removeFromRight(30));
    hRight.removeFromRight(3);
    osBtn2x.setBounds(hRight.removeFromRight(30));
    hRight.removeFromRight(3);
    osBtn1x.setBounds(hRight.removeFromRight(30));

    mainCol.removeFromTop(8);

    // 2. Signal Chain Strip (58px)
    chainStrip.setBounds(mainCol.removeFromTop(58));
    mainCol.removeFromTop(8);

    // 3. Focused Pedal Editor panel
    editorPanelRect = mainCol;
    auto ed = editorPanelRect.reduced(10, 9);

    // Top row: LCD (left) + Shared Gain Staging (right, 220px)
    auto topRow = ed.removeFromTop(76);
    gainStrip.setBounds(topRow.removeFromRight(220));
    topRow.removeFromRight(8);
    lcdRect = topRow;

    ed.removeFromTop(8);

    // Bottom row: inline LATCH/UNLATCH + Footswitch bar (32px)
    auto fswRow = ed.removeFromBottom(32);
    const auto* eff = processor.getFocusedEffect();
    if (eff && eff->zd2Footswitch) {
        latchBtn.setBounds(fswRow.removeFromLeft(56));
        fswRow.removeFromLeft(4);
        unlatchBtn.setBounds(fswRow.removeFromLeft(68));
        fswRow.removeFromLeft(6);
    }
    footswitchBar.setBounds(fswRow);

    ed.removeFromBottom(8);

    // Middle: Controls viewport (~256px tall -> fits all 60 Hverv effects with 0 scroll!)
    controlsViewport.setBounds(ed);
    const int availW = ed.getWidth() - (controlsViewport.isVerticalScrollBarShown() ? 10 : 0);
    int y = 0;

    // Pack consecutive compact radio rows (<= 4 options) 2-up per row; wide radios full width
    const int radioH = 28;
    const int radioGap = 5;
    size_t ri = 0;
    while (ri < radioRows.size()) {
        const bool curCompact = radioRows[ri]->numOptions() <= 4;
        const bool nextCompact = (ri + 1 < radioRows.size()) && (radioRows[ri + 1]->numOptions() <= 4);
        if (curCompact && nextCompact) {
            const int halfW = (availW - 6) / 2;
            radioRows[ri]->setBounds(0, y, halfW, radioH);
            radioRows[ri + 1]->setBounds(halfW + 6, y, availW - halfW - 6, radioH);
            ri += 2;
        } else {
            radioRows[ri]->setBounds(0, y, availW, radioH);
            ri += 1;
        }
        y += radioH + radioGap;
    }

    if (!radioRows.empty() && !knobTiles.empty()) {
        y += 2;
    }

    // 6-column knob grid (78px tile height)
    const int cols = 6;
    const int colGap = 6;
    const int colW = (availW - colGap * (cols - 1)) / cols;
    const int tileH = 78;
    const int rowGap = 6;

    for (size_t i = 0; i < knobTiles.size(); ++i) {
        const int col = static_cast<int>(i % cols);
        const int row = static_cast<int>(i / cols);
        const int tx = col * (colW + colGap);
        const int ty = y + row * (tileH + rowGap);
        knobTiles[i]->setBounds(tx, ty, colW, tileH);
    }

    const int knobRows = (static_cast<int>(knobTiles.size()) + cols - 1) / cols;
    const int totalH = y + (knobRows > 0 ? (knobRows * tileH + (knobRows - 1) * rowGap) : 0);
    controlsContent.setSize(availW, std::max(totalH, ed.getHeight()));
}

} // namespace faust2vst3
