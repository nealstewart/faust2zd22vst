#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "EffectRegistry.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace faust2vst3 {

class MultiFxAudioProcessor : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener {
public:
    static constexpr int kMaxChainSlots = 6;
    static constexpr int kMaxSlotParams = 32;

    MultiFxAudioProcessor();
    ~MultiFxAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override;
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.5; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override;

    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts; }
    int getNumEffects() const { return static_cast<int>(getEffectRegistry().size()); }

    // Chain management API
    static constexpr int getNumChainSlots() { return kMaxChainSlots; }
    int getFocusedSlotIndex() const { return focusedSlotIndex.load(std::memory_order_acquire); }
    void selectSlot(int slotIdx);

    int getSlotEffectIndex(int slotIdx) const;
    bool isSlotBypassed(int slotIdx) const;
    bool isSlotUnlatchMode(int slotIdx) const;
    int getActiveSlotCount() const;

    void setSlotEffect(int slotIdx, int effectIdx); // effectIdx < 0 clears the slot
    void clearSlot(int slotIdx) { setSlotEffect(slotIdx, -1); }
    void swapSlots(int fromIdx, int toIdx);
    void setSlotBypassed(int slotIdx, bool bypassed);
    void setSlotUnlatchMode(int slotIdx, bool unlatch);

    // Focused-slot convenience helpers
    bool hasFocusedEffect() const { return getActiveEffectIndex() >= 0; }
    int getActiveEffectIndex() const { return getSlotEffectIndex(getFocusedSlotIndex()); }
    const EffectDescriptor* getFocusedEffect() const;
    const EffectDescriptor& getActiveEffect() const;

    void selectEffect(int newIndex);
    void stepEffect(int delta);

    // Master chain bypass (VST3 bypass parameter)
    bool isBypassed() const;
    void setBypassed(bool bypassed);

    // Shared oversampling & I/O gain staging
    int getOversamplingIndex() const;
    void setOversamplingIndex(int osIndex);

    float getInGainDb() const;
    float getOutGainDb() const;
    bool isGainLinked() const;
    void setGainLinked(bool linked);
    void setPedalCalibration(bool enabled);
    bool isPedalCalibrated() const;

    // UI drawer state persisted with plugin state
    bool isLibraryOpen() const { return libraryOpenState.load(std::memory_order_acquire); }
    void setLibraryOpen(bool open) { libraryOpenState.store(open, std::memory_order_release); }

    // Monotonic version bumped on any chain/slot structural or bypass change
    uint32_t getUiStateVersion() const { return uiStateVersion.load(std::memory_order_acquire); }

    // Lock-free peak meters (linear amplitude, reset on read)
    float consumeDspInPeak() { return dspInPeak.exchange(0.0f, std::memory_order_acq_rel); }
    float consumePluginOutPeak() { return pluginOutPeak.exchange(0.0f, std::memory_order_acq_rel); }

    // Per-slot APVTS parameter IDs (Slot 0 preserves legacy IDs "effect", "param1".."paramN")
    static juce::String slotEffectParamId(int chainSlot);
    static juce::String slotBypassParamId(int chainSlot);
    static juce::String slotParamId(int chainSlot, int paramIndex);

private:
    struct ChainSlot {
        int effectIndex = -1;
        bool unlatchMode = false;
        std::unique_ptr<::dsp> dsp;
        std::vector<FAUSTFLOAT*> zones;
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> wetMix;
    };

    static int emptyChoiceIndex();

    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterChanged(const juce::String& parameterID, float newValue) override;

    void rebuildSlotDspLocked(int slotIdx, int osIdx);
    void rebuildAllSlotDspsLocked(int osIdx);
    void applySlotParamsLocked(int slotIdx);
    void updateLatencyForOversampling(int osIdx);
    void processChainBlockLocked(float* const* channels, int numCh, int numSamples);

    std::atomic<int> focusedSlotIndex { 0 };
    std::atomic<int> activeOsIndex { 0 };
    std::atomic<bool> isSwappingSlots { false };
    std::atomic<bool> isUpdatingLinkedGain { false };
    std::atomic<bool> isPrepared { false };
    std::atomic<bool> libraryOpenState { true };
    std::atomic<uint32_t> uiStateVersion { 1 };

    std::array<std::atomic<int>, kMaxChainSlots> slotEffectIndices;
    std::array<std::atomic<bool>, kMaxChainSlots> slotUnlatchFlags;
    std::array<std::atomic<bool>, kMaxChainSlots> slotParamsDirty;

    std::atomic<float> dspInPeak { 0.0f };
    std::atomic<float> pluginOutPeak { 0.0f };
    float lastInGainDb = -12.0f;
    float lastOutGainDb = 12.0f;

    float cachedInGainDb = -999.0f;
    float cachedInGainLin = 0.25118864f;
    float cachedOutGainDb = -999.0f;
    float cachedOutGainLin = 3.9810717f;

    juce::AudioProcessorValueTreeState apvts;

    double hostSampleRate = 44100.0;
    int hostBlockSize = 512;

    std::mutex dspMutex;
    std::array<ChainSlot, kMaxChainSlots> chain;

    std::unique_ptr<juce::dsp::Oversampling<float>> os2x;
    std::unique_ptr<juce::dsp::Oversampling<float>> os4x;

    // Pre-allocated ping-pong & scratch buffers (no audio-thread allocations)
    juce::AudioBuffer<float> wetBuffer;
    juce::AudioBuffer<float> faustBufA;
    juce::AudioBuffer<float> faustBufB;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> bypassWetMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inGainSmooth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> outGainSmooth;

    // Cached atomic parameter pointers for lock-free audio reads
    std::atomic<float>* bypassParamRaw = nullptr;
    std::atomic<float>* osParamRaw = nullptr;
    std::atomic<float>* inGainParamRaw = nullptr;
    std::atomic<float>* outGainParamRaw = nullptr;
    std::atomic<float>* gainLinkParamRaw = nullptr;

    std::array<std::atomic<float>*, kMaxChainSlots> slotEffectRaws{};
    std::array<std::atomic<float>*, kMaxChainSlots> slotBypassRaws{};
    std::array<std::vector<std::atomic<float>*>, kMaxChainSlots> slotParamRaws;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MultiFxAudioProcessor)
};

} // namespace faust2vst3
