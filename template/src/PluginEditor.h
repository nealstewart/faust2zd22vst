#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "PedalLookAndFeel.h"
#include "PluginProcessor.h"

#include <memory>
#include <vector>

namespace faust2vst3 {

class RadioRowControl : public juce::Component {
public:
    RadioRowControl(juce::AudioProcessorValueTreeState& apvts,
                    const juce::String& paramId,
                    const ParamMeta& meta);
    ~RadioRowControl() override;

    void resized() override;
    void paint(juce::Graphics& g) override;
    void syncFromParam();

private:
    juce::AudioProcessorValueTreeState& apvts;
    juce::String paramId;
    ParamMeta meta;
    juce::Label nameLabel;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    std::atomic<float>* rawParam = nullptr;
};

class KnobTileControl : public juce::Component {
public:
    KnobTileControl(juce::AudioProcessorValueTreeState& apvts,
                    const juce::String& paramId,
                    const ParamMeta& meta);
    ~KnobTileControl() override = default;

    void resized() override;
    void paint(juce::Graphics& g) override;
    void updateValuePill();

private:
    ParamMeta meta;
    juce::Label nameLabel;
    juce::Slider slider;
    juce::Label valuePill;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

class FootswitchBar : public juce::Component {
public:
    explicit FootswitchBar(MultiFxAudioProcessor& proc);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseEnter(const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override { hovered = false; repaint(); }

private:
    MultiFxAudioProcessor& processor;
    bool hovered = false;
    bool pressed = false;
};

class MultiFxAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer {
public:
    explicit MultiFxAudioProcessorEditor(MultiFxAudioProcessor& processor);
    ~MultiFxAudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void rebuildControlsForEffect(int effectIdx);
    void updateHeaderStates();
    void showEffectPopupMenu();

    MultiFxAudioProcessor& processor;
    PedalLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 350 };

    // Header controls
    juce::TextButton prevBtn { "<" };
    juce::TextButton nextBtn { ">" };
    juce::TextButton effectMenuBtn;

    juce::TextButton osBtn1x { "1x" };
    juce::TextButton osBtn2x { "2x" };
    juce::TextButton osBtn4x { "4x" };

    // Dynamic control area inside a flat viewport (only scrolls if >10 params)
    juce::Viewport controlsViewport;
    juce::Component controlsContent;
    std::vector<std::unique_ptr<RadioRowControl>> radioRows;
    std::vector<std::unique_ptr<KnobTileControl>> knobTiles;

    // Footswitch section
    juce::TextButton latchBtn { "LATCH" };
    juce::TextButton unlatchBtn { "UNLATCH" };
    FootswitchBar footswitchBar;

    int displayedEffectIndex = -1;
    bool displayedBypass = false;
    int displayedOsIndex = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MultiFxAudioProcessorEditor)
};

} // namespace faust2vst3
