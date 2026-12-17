#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "PedalLookAndFeel.h"
#include "PluginProcessor.h"

#include <functional>
#include <memory>
#include <string>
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

class GainStagingStrip : public juce::Component {
public:
    explicit GainStagingStrip(MultiFxAudioProcessor& proc);
    ~GainStagingStrip() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void tickMeters();

private:
    class DragDbPill : public juce::Slider {
    public:
        DragDbPill(const juce::String& prefixText);
        void paint(juce::Graphics& g) override;
    private:
        juce::String prefix;
    };

    MultiFxAudioProcessor& processor;
    DragDbPill inSlider { "IN" };
    DragDbPill outSlider { "OUT" };
    juce::TextButton linkBtn { "LINK" };
    juce::TextButton pedalBtn { "PEDAL" };

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outAttach;

    float smoothedInDb = -60.0f;
    float smoothedOutDb = -60.0f;
    int hotInHoldTicks = 0;
    int clipOutHoldTicks = 0;

    juce::Rectangle<int> inMeterBounds;
    juce::Rectangle<int> outMeterBounds;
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

class EffectBrowserOverlay : public juce::Component,
                             private juce::TextEditor::Listener {
public:
    EffectBrowserOverlay(MultiFxAudioProcessor& proc,
                         std::function<void(int)> onSelectEffect,
                         std::function<void()> onClose);
    ~EffectBrowserOverlay() override;

    void openAndFocus();
    void refreshSelection();

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    struct ListItem {
        bool isHeader = false;
        int effectIndex = -1;
        juce::String headerText;
    };

    class ListCanvas : public juce::Component {
    public:
        ListCanvas(EffectBrowserOverlay& owner);
        void paint(juce::Graphics& g) override;
        void mouseMove(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent&) override;
        void mouseUp(const juce::MouseEvent& e) override;

        int rowAtY(int y) const;
        int rowTopY(int idx) const;
        int rowHeight(int idx) const;
        int totalHeight() const;

        std::vector<ListItem> items;
        int hoveredRow = -1;

    private:
        EffectBrowserOverlay& owner;
    };

    void textEditorTextChanged(juce::TextEditor&) override;
    void textEditorReturnKeyPressed(juce::TextEditor&) override;
    void textEditorEscapeKeyPressed(juce::TextEditor&) override;

    void rebuildFilteredList();
    void updateCategoryButtonStates();

    MultiFxAudioProcessor& processor;
    std::function<void(int)> onSelect;
    std::function<void()> onClose;

    juce::TextEditor searchBox;
    juce::TextButton clearBtn { "X" };
    juce::TextButton closeBtn { "CLOSE" };

    std::vector<std::string> categories; // "ALL", then pedal categories in order
    std::string selectedCategory = "ALL";
    std::vector<std::unique_ptr<juce::TextButton>> categoryButtons;

    juce::Viewport listViewport;
    ListCanvas listCanvas;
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
    void toggleBrowser(bool show);

    MultiFxAudioProcessor& processor;
    PedalLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 350 };

    // Header controls
    juce::TextButton prevBtn { "<" };
    juce::TextButton nextBtn { ">" };
    juce::TextButton effectMenuBtn;
    juce::TextButton searchBtn { "FIND" };

    juce::TextButton osBtn1x { "1x" };
    juce::TextButton osBtn2x { "2x" };
    juce::TextButton osBtn4x { "4x" };

    // Gain-staging strip with live DSP headroom & clip cues
    GainStagingStrip gainStrip;

    // Dynamic control area inside a flat viewport (only scrolls if >10 params)
    juce::Viewport controlsViewport;
    juce::Component controlsContent;
    std::vector<std::unique_ptr<RadioRowControl>> radioRows;
    std::vector<std::unique_ptr<KnobTileControl>> knobTiles;

    // Footswitch section
    juce::TextButton latchBtn { "LATCH" };
    juce::TextButton unlatchBtn { "UNLATCH" };
    FootswitchBar footswitchBar;

    // In-plugin grouped & searchable effect browser overlay
    EffectBrowserOverlay browserOverlay;

    int displayedEffectIndex = -1;
    bool displayedBypass = false;
    int displayedOsIndex = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MultiFxAudioProcessorEditor)
};

} // namespace faust2vst3
