#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "PedalLookAndFeel.h"
#include "PluginProcessor.h"

#include <cstdint>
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
    int numOptions() const { return static_cast<int>(meta.values.size()); }

private:
    juce::AudioProcessorValueTreeState& apvts;
    juce::String paramId;
    ParamMeta meta;
    juce::Label nameLabel;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    std::atomic<float>* rawParam = nullptr;
    int lastActiveIdx = -1;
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
    MultiFxAudioProcessor& processor;
    juce::Label titleLabel;
    juce::Label inLabel;
    juce::Label outLabel;
    juce::Slider inSlider;
    juce::Slider outSlider;
    juce::Label inValLabel;
    juce::Label outValLabel;
    juce::TextButton linkBtn { "LINK" };
    juce::TextButton pedalBtn { "PEDAL" };

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outAttach;

    float smoothedInDb = -60.0f;
    float smoothedOutDb = -60.0f;
    int hotInHoldTicks = 0;
    int clipOutHoldTicks = 0;
    float lastShownInVal = -999.0f;
    float lastShownOutVal = -999.0f;
    bool lastLinkState = false;
    bool lastPedalState = false;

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

class ChainStrip : public juce::Component,
                   public juce::DragAndDropTarget,
                   public juce::SettableTooltipClient {
public:
    ChainStrip(MultiFxAudioProcessor& proc, std::function<void()> onRequestOpenLibrary);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent&) override;

    // DragAndDropTarget
    bool isInterestedInDragSource(const SourceDetails& dragSourceDetails) override;
    void itemDragEnter(const SourceDetails& dragSourceDetails) override;
    void itemDragMove(const SourceDetails& dragSourceDetails) override;
    void itemDragExit(const SourceDetails& dragSourceDetails) override;
    void itemDropped(const SourceDetails& dragSourceDetails) override;

private:
    juce::Rectangle<int> slotBounds(int slotIdx) const;
    juce::Rectangle<int> ledHitBounds(const juce::Rectangle<int>& card) const;
    juce::Rectangle<int> clearHitBounds(const juce::Rectangle<int>& card) const;
    int slotAtPoint(juce::Point<int> pt) const;

    MultiFxAudioProcessor& processor;
    std::function<void()> onRequestOpenLibrary;

    int hoveredSlot = -1;
    int dragTargetSlot = -1;
    int mouseDownSlot = -1;
    bool dragStarted = false;
};

class EffectLibraryPanel : public juce::Component,
                           private juce::TextEditor::Listener {
public:
    EffectLibraryPanel(MultiFxAudioProcessor& proc,
                       std::function<void(int)> onLoadIntoFocused);
    ~EffectLibraryPanel() override;

    void refreshSelection();
    void focusSearch();

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    struct ListItem {
        bool isHeader = false;
        int effectIndex = -1;
        juce::String headerText;
    };

    class ListCanvas : public juce::Component,
                       public juce::SettableTooltipClient {
    public:
        explicit ListCanvas(EffectLibraryPanel& owner);
        void paint(juce::Graphics& g) override;
        void mouseMove(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent&) override;
        void mouseDown(const juce::MouseEvent& e) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseDoubleClick(const juce::MouseEvent& e) override;

        int rowAtY(int y) const;
        int rowTopY(int idx) const;
        int rowHeight(int idx) const;
        int totalHeight() const;

        std::vector<ListItem> items;
        int hoveredRow = -1;

    private:
        EffectLibraryPanel& owner;
        int mouseDownRow = -1;
        bool dragStarted = false;
    };

    void textEditorTextChanged(juce::TextEditor&) override;
    void textEditorReturnKeyPressed(juce::TextEditor&) override;
    void textEditorEscapeKeyPressed(juce::TextEditor&) override;

    void rebuildFilteredList();
    void updateCategoryButtonStates();

    MultiFxAudioProcessor& processor;
    std::function<void(int)> onLoad;

    juce::Label headerLabel;
    juce::TextEditor searchBox;
    juce::TextButton clearBtn { "X" };

    std::vector<std::string> categories;
    std::string selectedCategory = "ALL";
    std::vector<std::unique_ptr<juce::TextButton>> categoryButtons;

    juce::Viewport listViewport;
    ListCanvas listCanvas;
};

class MultiFxAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    public juce::DragAndDropContainer,
                                    private juce::Timer {
public:
    static constexpr int kMainColumnWidth = 648;
    static constexpr int kLibraryWidth = 256;
    static constexpr int kOuterPad = 13;
    static constexpr int kColumnGap = 10;
    static constexpr int kCollapsedWidth = kOuterPad * 2 + kMainColumnWidth; // 674
    static constexpr int kExpandedWidth = kCollapsedWidth + kColumnGap + kLibraryWidth; // 940
    static constexpr int kWindowHeight = 530;

    explicit MultiFxAudioProcessorEditor(MultiFxAudioProcessor& processor);
    ~MultiFxAudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void rebuildControlsForFocusedSlot();
    void updateHeaderStates();
    void setLibraryVisible(bool open);

    MultiFxAudioProcessor& processor;
    PedalLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 350 };

    // Global header controls (right side of main column)
    juce::TextButton osBtn1x { "1x" };
    juce::TextButton osBtn2x { "2x" };
    juce::TextButton osBtn4x { "4x" };
    juce::TextButton masterBypassBtn { "CHAIN ON" };
    juce::TextButton libraryToggleBtn { "LIBRARY <" };

    // Signal chain strip (6 drag-and-drop slots)
    ChainStrip chainStrip;

    // Shared gain-staging strip (sits side-by-side with LCD)
    GainStagingStrip gainStrip;

    // Dynamic control area (6-col knobs + 2-up compact radio packing)
    juce::Viewport controlsViewport;
    juce::Component controlsContent;
    std::vector<std::unique_ptr<RadioRowControl>> radioRows;
    std::vector<std::unique_ptr<KnobTileControl>> knobTiles;

    // Inline footswitch section (LATCH/UNLATCH + stomp bar for focused slot)
    juce::TextButton latchBtn { "LATCH" };
    juce::TextButton unlatchBtn { "UNLATCH" };
    FootswitchBar footswitchBar;

    // Collapsible right-hand Effect Library drawer
    EffectLibraryPanel libraryPanel;

    bool libraryOpen = true;
    uint32_t lastUiStateVersion = 0;
    int displayedSlotIndex = -1;
    int displayedEffectIndex = -2;
    bool displayedMasterBypass = false;
    int displayedOsIndex = -1;

    juce::Rectangle<int> headerRect;
    juce::Rectangle<int> editorPanelRect;
    juce::Rectangle<int> lcdRect;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MultiFxAudioProcessorEditor)
};

} // namespace faust2vst3
