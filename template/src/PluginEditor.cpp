#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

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
    nameLabel.setFont(juce::Font(juce::FontOptions(12.5f, juce::Font::bold)));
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
    auto area = getLocalBounds().reduced(8, 6);
    nameLabel.setBounds(area.removeFromLeft(74));
    area.removeFromLeft(6);

    const int n = static_cast<int>(buttons.size());
    if (n <= 0) return;
    const int gap = 4;
    const int btnW = std::max(28, (area.getWidth() - gap * (n - 1)) / n);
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
    auto area = getLocalBounds().reduced(8, 6);
    nameLabel.setBounds(area.removeFromTop(18));
    auto pillArea = area.removeFromBottom(22);
    valuePill.setBounds(pillArea.reduced(14, 0));
    slider.setBounds(area.reduced(2, 1));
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
        // Momentary UNLATCH: engage while held
        processor.setBypassed(false);
    } else {
        // Standard LATCH: toggle on press
        processor.setBypassed(!processor.isBypassed());
    }
    repaint();
}

void FootswitchBar::mouseUp(const juce::MouseEvent&) {
    pressed = false;
    const int effIdx = processor.getActiveEffectIndex();
    const auto& eff = processor.getActiveEffect();
    if (eff.zd2Footswitch && processor.isUnlatchMode(effIdx)) {
        // Momentary UNLATCH: disengage on release
        processor.setBypassed(true);
    }
    repaint();
}

// ============================================================================
// MultiFxAudioProcessorEditor
// ============================================================================

MultiFxAudioProcessorEditor::MultiFxAudioProcessorEditor(MultiFxAudioProcessor& p)
    : AudioProcessorEditor(&p),
      processor(p),
      footswitchBar(p) {
    setLookAndFeel(&lookAndFeel);

    prevBtn.onClick = [this]() { processor.stepEffect(-1); };
    nextBtn.onClick = [this]() { processor.stepEffect(+1); };
    effectMenuBtn.onClick = [this]() { showEffectPopupMenu(); };
    effectMenuBtn.setTooltip("Click to pick any effect from the full list");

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
    addAndMakeVisible(osBtn1x);
    addAndMakeVisible(osBtn2x);
    addAndMakeVisible(osBtn4x);

    controlsViewport.setViewedComponent(&controlsContent, false);
    controlsViewport.setScrollBarsShown(true, false);
    addAndMakeVisible(controlsViewport);

    addChildComponent(latchBtn);
    addChildComponent(unlatchBtn);
    addAndMakeVisible(footswitchBar);

    rebuildControlsForEffect(processor.getActiveEffectIndex());
    startTimerHz(20);
}

MultiFxAudioProcessorEditor::~MultiFxAudioProcessorEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void MultiFxAudioProcessorEditor::showEffectPopupMenu() {
    juce::PopupMenu menu;
    const auto& reg = getEffectRegistry();
    const int cur = processor.getActiveEffectIndex();
    for (int i = 0; i < static_cast<int>(reg.size()); ++i) {
        const auto& e = reg[static_cast<size_t>(i)];
        juce::String label = juce::String(i + 1).paddedLeft('0', 2) + "  "
            + juce::String(e.zd2Display) + "  (" + juce::String(e.name) + ")";
        menu.addItem(i + 1, label, true, i == cur);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&effectMenuBtn),
                       [this](int result) {
                           if (result > 0) {
                               processor.selectEffect(result - 1);
                           }
                       });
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
        if (pm.isDiscrete()) {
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

    // Compute clean dynamic height so all controls fit without unnecessary scrolling
    const int radioH = static_cast<int>(radioRows.size()) * 44;
    const int knobRows = (static_cast<int>(knobTiles.size()) + 1) / 2;
    const int knobsH = knobRows * 108;
    const int contentH = radioH + knobsH + (radioRows.empty() || knobTiles.empty() ? 0 : 8) + 8;
    const int fswH = eff.zd2Footswitch ? 82 : 48;
    const int headerAndLcdH = 186;
    const int desiredH = std::clamp(headerAndLcdH + contentH + fswH + 24, 480, 820);

    setSize(468, desiredH);
    updateHeaderStates();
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
}

void MultiFxAudioProcessorEditor::paint(juce::Graphics& g) {
    auto full = getLocalBounds().toFloat();

    // Flat blue pedal enclosure (no gradients, no textures)
    g.fillAll(Palette::enclosureBorder);
    g.setColour(Palette::enclosureBlue);
    g.fillRoundedRectangle(full.reduced(4.0f), 10.0f);
    g.setColour(Palette::enclosureBorder);
    g.drawRoundedRectangle(full.reduced(4.0f), 10.0f, 2.0f);

    // Mint-green LCD screen
    auto lcd = juce::Rectangle<float>(16.0f, 52.0f, static_cast<float>(getWidth() - 32), 124.0f);
    g.setColour(Palette::lcdMintBg);
    g.fillRoundedRectangle(lcd, 7.0f);
    g.setColour(Palette::lcdMintBorder);
    g.drawRoundedRectangle(lcd, 7.0f, 2.5f);

    const auto& eff = processor.getActiveEffect();

    // Badge icon box (top-left of LCD)
    auto inner = lcd.reduced(10.0f, 8.0f);
    auto topRow = inner.removeFromTop(34.0f);
    auto badgeBox = topRow.removeFromLeft(36.0f).withHeight(30.0f);
    g.setColour(Palette::lcdInk);
    g.fillRoundedRectangle(badgeBox, 5.0f);
    g.setColour(Palette::lcdMintBg);
    g.setFont(juce::Font(juce::FontOptions(15.0f, juce::Font::bold)));
    g.drawText(eff.zd2Badge.empty() ? "FX" : eff.zd2Badge,
               badgeBox.toNearestInt(), juce::Justification::centred);

    topRow.removeFromLeft(10.0f);

    // Right-aligned zd2_filename & zd2_dspload info
    juce::String infoText = eff.zd2Filename;
    if (!eff.zd2DspLoad.empty()) {
        if (infoText.isNotEmpty()) infoText += "  |  ";
        infoText += "DSP " + juce::String(eff.zd2DspLoad) + "%";
    }
    auto infoArea = topRow.removeFromRight(155.0f);
    g.setColour(Palette::lcdInkSubtle);
    g.setFont(juce::Font(juce::FontOptions(11.5f, juce::Font::bold)));
    g.drawFittedText(infoText, infoArea.toNearestInt(), juce::Justification::centredRight, 1);

    // Main zd2_display title
    g.setColour(Palette::lcdInk);
    g.setFont(juce::Font(juce::FontOptions(20.0f, juce::Font::bold)));
    g.drawFittedText(eff.zd2Display.empty() ? eff.name : eff.zd2Display,
                     topRow.toNearestInt(), juce::Justification::centredLeft, 1);

    // Subtle LCD divider line
    g.setColour(Palette::lcdInkSubtle.withAlpha(0.35f));
    g.drawHorizontalLine(static_cast<int>(inner.getY() + 1.0f), inner.getX(), inner.getRight());
    inner.removeFromTop(5.0f);

    // Full description text inside LCD
    juce::String descText = eff.description;
    if (descText.isEmpty()) {
        descText = eff.name;
    }
    if (!eff.author.empty() && !descText.containsIgnoreCase(eff.author)) {
        descText += "  [" + juce::String(eff.author) + " v" + juce::String(eff.version) + "]";
    }
    g.setColour(Palette::lcdInk);
    g.setFont(juce::Font(juce::FontOptions(11.5f)));
    g.drawFittedText(descText, inner.toNearestInt(), juce::Justification::topLeft, 5, 0.92f);
}

void MultiFxAudioProcessorEditor::resized() {
    auto area = getLocalBounds().reduced(16, 12);

    // Top navigation & oversampling bar
    auto topBar = area.removeFromTop(30);
    prevBtn.setBounds(topBar.removeFromLeft(34));
    topBar.removeFromLeft(4);
    effectMenuBtn.setBounds(topBar.removeFromLeft(74));
    topBar.removeFromLeft(4);
    nextBtn.setBounds(topBar.removeFromLeft(34));

    auto osArea = topBar.removeFromRight(136);
    const int osW = 42;
    osBtn1x.setBounds(osArea.removeFromLeft(osW));
    osArea.removeFromLeft(4);
    osBtn2x.setBounds(osArea.removeFromLeft(osW));
    osArea.removeFromLeft(4);
    osBtn4x.setBounds(osArea.removeFromLeft(osW));

    // Reserve space for LCD (painted directly at y=52..176)
    area.removeFromTop(144);

    // Bottom footswitch section
    const auto& eff = processor.getActiveEffect();
    if (eff.zd2Footswitch) {
        auto fswArea = area.removeFromBottom(76);
        auto toggleRow = fswArea.removeFromTop(26);
        const int halfW = (toggleRow.getWidth() - 8) / 2;
        latchBtn.setBounds(toggleRow.removeFromLeft(halfW));
        toggleRow.removeFromLeft(8);
        unlatchBtn.setBounds(toggleRow);
        fswArea.removeFromTop(6);
        footswitchBar.setBounds(fswArea);
    } else {
        auto fswArea = area.removeFromBottom(44);
        footswitchBar.setBounds(fswArea);
    }

    area.removeFromBottom(10);

    // Dynamic controls viewport & layout
    controlsViewport.setBounds(area);
    const int availW = area.getWidth() - (controlsViewport.isVerticalScrollBarShown() ? 10 : 0);
    int y = 0;

    for (auto& r : radioRows) {
        r->setBounds(0, y, availW, 38);
        y += 44;
    }

    if (!radioRows.empty() && !knobTiles.empty()) {
        y += 4;
    }

    const int colGap = 8;
    const int colW = (availW - colGap) / 2;
    const int tileH = 100;
    const int rowGap = 8;

    for (size_t i = 0; i < knobTiles.size(); ++i) {
        const int col = static_cast<int>(i % 2);
        const int row = static_cast<int>(i / 2);
        const int tx = col * (colW + colGap);
        const int ty = y + row * (tileH + rowGap);
        knobTiles[i]->setBounds(tx, ty, colW, tileH);
    }

    const int knobRows = (static_cast<int>(knobTiles.size()) + 1) / 2;
    const int totalH = y + knobRows * (tileH + rowGap);
    controlsContent.setSize(availW, std::max(totalH, area.getHeight()));
}

} // namespace faust2vst3
