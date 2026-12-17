#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "EffectRegistry.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace faust2vst3 {

class MultiFxAudioProcessor : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener {
public:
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
    const EffectDescriptor& getActiveEffect() const;
    int getActiveEffectIndex() const { return activeEffectIndex.load(std::memory_order_acquire); }
    int getNumEffects() const { return static_cast<int>(getEffectRegistry().size()); }

    void selectEffect(int newIndex);
    void stepEffect(int delta);

    bool isUnlatchMode(int effectIdx) const;
    void setUnlatchMode(int effectIdx, bool unlatch);

    bool isBypassed() const;
    void setBypassed(bool bypassed);

    int getOversamplingIndex() const;
    void setOversamplingIndex(int osIndex);

    float getInGainDb() const;
    float getOutGainDb() const;
    bool isGainLinked() const;
    void setGainLinked(bool linked);
    void setPedalCalibration(bool enabled);
    bool isPedalCalibrated() const;

    // Lock-free peak meters (linear amplitude, reset on read)
    float consumeDspInPeak() { return dspInPeak.exchange(0.0f, std::memory_order_acq_rel); }
    float consumePluginOutPeak() { return pluginOutPeak.exchange(0.0f, std::memory_order_acq_rel); }

    static juce::String paramSlotId(int slotIndex);

private:
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterChanged(const juce::String& parameterID, float newValue) override;

    void rebuildActiveDspLocked(int effectIdx, int osIdx);
    void applyParamsToFaustLocked(int effectIdx);
    void updateLatencyForOversampling(int osIdx);
    void processFaustBlockLocked(float* const* channels, int numCh, int numSamples);

    std::atomic<int> activeEffectIndex { 0 };
    std::atomic<int> activeOsIndex { 0 };
    std::atomic<bool> isSwitchingEffect { false };
    std::atomic<bool> isUpdatingLinkedGain { false };
    std::atomic<bool> isPrepared { false };
    std::atomic<float> dspInPeak { 0.0f };
    std::atomic<float> pluginOutPeak { 0.0f };
    float lastInGainDb = -12.0f;
    float lastOutGainDb = 12.0f;

    juce::AudioProcessorValueTreeState apvts;

    double hostSampleRate = 44100.0;
    int hostBlockSize = 512;

    std::mutex dspMutex;
    std::unique_ptr<::dsp> activeDsp;
    std::vector<FAUSTFLOAT*> activeZones;

    std::unique_ptr<juce::dsp::Oversampling<float>> os2x;
    std::unique_ptr<juce::dsp::Oversampling<float>> os4x;

    // Pre-allocated scratch buffers (no audio-thread allocations)
    juce::AudioBuffer<float> wetBuffer;
    juce::AudioBuffer<float> faustInBuffer;
    juce::AudioBuffer<float> faustOutBuffer;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> bypassWetMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inGainSmooth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> outGainSmooth;

    // Per-effect saved normalized parameters & footswitch mode
    std::vector<std::vector<float>> savedEffectParams;
    std::vector<bool> effectUnlatchModes;

    // Cached atomic parameter pointers for lock-free audio reads
    std::atomic<float>* effectParamRaw = nullptr;
    std::atomic<float>* bypassParamRaw = nullptr;
    std::atomic<float>* osParamRaw = nullptr;
    std::atomic<float>* inGainParamRaw = nullptr;
    std::atomic<float>* outGainParamRaw = nullptr;
    std::atomic<float>* gainLinkParamRaw = nullptr;
    std::vector<std::atomic<float>*> slotParamRaws;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MultiFxAudioProcessor)
};

} // namespace faust2vst3
