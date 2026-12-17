#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

namespace faust2vst3 {

namespace {

std::string normalizeLabel(const char* s) {
    std::string out;
    if (!s) return out;
    for (const char* p = s; *p != '\0'; ++p) {
        if (!std::isspace(static_cast<unsigned char>(*p))) {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
        }
    }
    return out;
}

class ZoneCollectorUI final : public ::UI {
public:
    struct Entry {
        std::string normLabel;
        FAUSTFLOAT* zone = nullptr;
    };
    std::vector<Entry> entries;

    void addButton(const char* label, FAUSTFLOAT* zone) override { record(label, zone); }
    void addCheckButton(const char* label, FAUSTFLOAT* zone) override { record(label, zone); }
    void addVerticalSlider(const char* label, FAUSTFLOAT* zone,
                           FAUSTFLOAT, FAUSTFLOAT, FAUSTFLOAT, FAUSTFLOAT) override { record(label, zone); }
    void addHorizontalSlider(const char* label, FAUSTFLOAT* zone,
                             FAUSTFLOAT, FAUSTFLOAT, FAUSTFLOAT, FAUSTFLOAT) override { record(label, zone); }
    void addNumEntry(const char* label, FAUSTFLOAT* zone,
                     FAUSTFLOAT, FAUSTFLOAT, FAUSTFLOAT, FAUSTFLOAT) override { record(label, zone); }

private:
    void record(const char* label, FAUSTFLOAT* zone) {
        if (!zone) return;
        entries.push_back({ normalizeLabel(label), zone });
    }
};

int osIndexToFactor(int osIdx) {
    if (osIdx == 1) return 2;
    if (osIdx == 2) return 4;
    return 1;
}

} // namespace

juce::String MultiFxAudioProcessor::paramSlotId(int slotIndex) {
    return "param" + juce::String(slotIndex + 1);
}

MultiFxAudioProcessor::MultiFxAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "PARAMETERS", createParameterLayout()) {
    const auto& registry = getEffectRegistry();
    const int maxSlots = getMaxParamSlots();

    savedEffectParams.resize(registry.size());
    effectUnlatchModes.resize(registry.size(), false);
    for (size_t i = 0; i < registry.size(); ++i) {
        savedEffectParams[i].assign(static_cast<size_t>(maxSlots), 0.5f);
        for (size_t k = 0; k < registry[i].params.size() && k < static_cast<size_t>(maxSlots); ++k) {
            savedEffectParams[i][k] = registry[i].params[k].toNormalized(registry[i].params[k].initVal);
        }
        effectUnlatchModes[i] = registry[i].footswitchDefaultUnlatch;
    }

    effectParamRaw = apvts.getRawParameterValue("effect");
    bypassParamRaw = apvts.getRawParameterValue("bypass");
    osParamRaw = apvts.getRawParameterValue("oversampling");
    inGainParamRaw = apvts.getRawParameterValue("in_gain");
    outGainParamRaw = apvts.getRawParameterValue("out_gain");
    gainLinkParamRaw = apvts.getRawParameterValue("gain_link");

    slotParamRaws.resize(static_cast<size_t>(maxSlots), nullptr);
    for (int k = 0; k < maxSlots; ++k) {
        slotParamRaws[static_cast<size_t>(k)] = apvts.getRawParameterValue(paramSlotId(k));
    }

    // Load initial effect's default parameter values into APVTS without notifying host during construction
    if (!registry.empty()) {
        isSwitchingEffect.store(true, std::memory_order_release);
        for (int k = 0; k < maxSlots; ++k) {
            if (auto* p = apvts.getParameter(paramSlotId(k))) {
                p->setValue(savedEffectParams[0][static_cast<size_t>(k)]);
            }
        }
        isSwitchingEffect.store(false, std::memory_order_release);
    }

    apvts.addParameterListener("effect", this);
    apvts.addParameterListener("oversampling", this);
    apvts.addParameterListener("in_gain", this);
    apvts.addParameterListener("out_gain", this);
    for (int k = 0; k < maxSlots; ++k) {
        apvts.addParameterListener(paramSlotId(k), this);
    }

    os2x = std::make_unique<juce::dsp::Oversampling<float>>(
        2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    os4x = std::make_unique<juce::dsp::Oversampling<float>>(
        2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);

    std::lock_guard<std::mutex> lock(dspMutex);
    rebuildActiveDspLocked(0, 0);
}

MultiFxAudioProcessor::~MultiFxAudioProcessor() {
    apvts.removeParameterListener("effect", this);
    apvts.removeParameterListener("oversampling", this);
    apvts.removeParameterListener("in_gain", this);
    apvts.removeParameterListener("out_gain", this);
    const int maxSlots = getMaxParamSlots();
    for (int k = 0; k < maxSlots; ++k) {
        apvts.removeParameterListener(paramSlotId(k), this);
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout MultiFxAudioProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    const auto& registry = getEffectRegistry();
    juce::StringArray effectChoices;
    for (const auto& eff : registry) {
        effectChoices.add(eff.zd2Display.empty() ? eff.name : eff.zd2Display);
    }
    if (effectChoices.isEmpty()) {
        effectChoices.add("None");
    }

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "effect", 1 },
        "Effect",
        effectChoices,
        0));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "bypass", 1 },
        "Bypass",
        false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "oversampling", 1 },
        "Oversampling",
        juce::StringArray{ "1x", "2x", "4x" },
        0));

    auto dbAttrs = juce::AudioParameterFloatAttributes()
        .withStringFromValueFunction([](float v, int) -> juce::String {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%+.1f dB", v);
            return juce::String(buf);
        });

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "in_gain", 1 },
        "Input Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.5f),
        -12.0f,
        dbAttrs));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "out_gain", 1 },
        "Output Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.5f),
        12.0f,
        dbAttrs));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "gain_link", 1 },
        "Gain Link",
        true));

    const int maxSlots = getMaxParamSlots();
    for (int k = 0; k < maxSlots; ++k) {
        const int slot = k;
        auto attrs = juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([this, slot](float value, int /*maxLen*/) -> juce::String {
                const auto& reg = getEffectRegistry();
                const int idx = activeEffectIndex.load(std::memory_order_acquire);
                if (idx >= 0 && idx < static_cast<int>(reg.size())) {
                    const auto& eff = reg[static_cast<size_t>(idx)];
                    if (slot < static_cast<int>(eff.params.size())) {
                        return juce::String(eff.params[static_cast<size_t>(slot)].formatValue(value));
                    }
                }
                return juce::String(value, 2);
            });

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ paramSlotId(k), 1 },
            "Param " + juce::String(k + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.0001f),
            0.5f,
            attrs));
    }

    return { params.begin(), params.end() };
}

const juce::String MultiFxAudioProcessor::getName() const {
    return getPluginDisplayName();
}

juce::AudioProcessorParameter* MultiFxAudioProcessor::getBypassParameter() const {
    return apvts.getParameter("bypass");
}

const EffectDescriptor& MultiFxAudioProcessor::getActiveEffect() const {
    const auto& reg = getEffectRegistry();
    const int idx = std::clamp(activeEffectIndex.load(std::memory_order_acquire),
                               0, std::max(0, static_cast<int>(reg.size()) - 1));
    return reg[static_cast<size_t>(idx)];
}

void MultiFxAudioProcessor::selectEffect(int newIndex) {
    const int count = getNumEffects();
    if (count <= 0) return;
    newIndex = std::clamp(newIndex, 0, count - 1);
    if (auto* p = apvts.getParameter("effect")) {
        p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(newIndex)));
    }
}

void MultiFxAudioProcessor::stepEffect(int delta) {
    const int count = getNumEffects();
    if (count <= 0) return;
    int cur = getActiveEffectIndex();
    int next = (cur + delta) % count;
    if (next < 0) next += count;
    selectEffect(next);
}

bool MultiFxAudioProcessor::isUnlatchMode(int effectIdx) const {
    if (effectIdx < 0 || effectIdx >= static_cast<int>(effectUnlatchModes.size()))
        return false;
    return effectUnlatchModes[static_cast<size_t>(effectIdx)];
}

void MultiFxAudioProcessor::setUnlatchMode(int effectIdx, bool unlatch) {
    if (effectIdx < 0 || effectIdx >= static_cast<int>(effectUnlatchModes.size()))
        return;
    effectUnlatchModes[static_cast<size_t>(effectIdx)] = unlatch;
}

bool MultiFxAudioProcessor::isBypassed() const {
    return bypassParamRaw != nullptr && bypassParamRaw->load(std::memory_order_relaxed) >= 0.5f;
}

void MultiFxAudioProcessor::setBypassed(bool bypassed) {
    if (auto* p = apvts.getParameter("bypass")) {
        p->setValueNotifyingHost(bypassed ? 1.0f : 0.0f);
    }
}

int MultiFxAudioProcessor::getOversamplingIndex() const {
    return osParamRaw != nullptr ? std::clamp(static_cast<int>(std::lround(osParamRaw->load(std::memory_order_relaxed))), 0, 2) : 0;
}

void MultiFxAudioProcessor::setOversamplingIndex(int osIndex) {
    osIndex = std::clamp(osIndex, 0, 2);
    if (auto* p = apvts.getParameter("oversampling")) {
        p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(osIndex)));
    }
}

float MultiFxAudioProcessor::getInGainDb() const {
    return inGainParamRaw ? inGainParamRaw->load(std::memory_order_relaxed) : -12.0f;
}

float MultiFxAudioProcessor::getOutGainDb() const {
    return outGainParamRaw ? outGainParamRaw->load(std::memory_order_relaxed) : 12.0f;
}

bool MultiFxAudioProcessor::isGainLinked() const {
    return gainLinkParamRaw && gainLinkParamRaw->load(std::memory_order_relaxed) >= 0.5f;
}

void MultiFxAudioProcessor::setGainLinked(bool linked) {
    if (auto* p = apvts.getParameter("gain_link")) {
        p->setValueNotifyingHost(linked ? 1.0f : 0.0f);
    }
}

bool MultiFxAudioProcessor::isPedalCalibrated() const {
    return std::fabs(getInGainDb() - (-12.0f)) < 0.25f
        && std::fabs(getOutGainDb() - 12.0f) < 0.25f;
}

void MultiFxAudioProcessor::setPedalCalibration(bool enabled) {
    const float targetIn = enabled ? -12.0f : 0.0f;
    const float targetOut = enabled ? 12.0f : 0.0f;
    isUpdatingLinkedGain.store(true, std::memory_order_release);
    if (auto* pIn = apvts.getParameter("in_gain")) {
        pIn->setValueNotifyingHost(pIn->convertTo0to1(targetIn));
    }
    if (auto* pOut = apvts.getParameter("out_gain")) {
        pOut->setValueNotifyingHost(pOut->convertTo0to1(targetOut));
    }
    lastInGainDb = targetIn;
    lastOutGainDb = targetOut;
    isUpdatingLinkedGain.store(false, std::memory_order_release);
}

void MultiFxAudioProcessor::parameterChanged(const juce::String& parameterID, float newValue) {
    if (parameterID == "effect") {
        const int count = getNumEffects();
        if (count <= 0) return;
        const int nextIdx = std::clamp(static_cast<int>(std::lround(newValue)), 0, count - 1);
        const int prevIdx = activeEffectIndex.load(std::memory_order_acquire);
        if (nextIdx == prevIdx) return;

        const int maxSlots = getMaxParamSlots();

        // Save outgoing effect's parameter values
        if (prevIdx >= 0 && prevIdx < count) {
            for (int k = 0; k < maxSlots; ++k) {
                savedEffectParams[static_cast<size_t>(prevIdx)][static_cast<size_t>(k)] =
                    slotParamRaws[static_cast<size_t>(k)]->load(std::memory_order_relaxed);
            }
        }

        // Load incoming effect's saved/default parameter values
        isSwitchingEffect.store(true, std::memory_order_release);
        activeEffectIndex.store(nextIdx, std::memory_order_release);
        for (int k = 0; k < maxSlots; ++k) {
            if (auto* p = apvts.getParameter(paramSlotId(k))) {
                p->setValueNotifyingHost(savedEffectParams[static_cast<size_t>(nextIdx)][static_cast<size_t>(k)]);
            }
        }
        isSwitchingEffect.store(false, std::memory_order_release);

        std::lock_guard<std::mutex> lock(dspMutex);
        rebuildActiveDspLocked(nextIdx, activeOsIndex.load(std::memory_order_acquire));
        return;
    }

    if (parameterID == "oversampling") {
        const int newOs = std::clamp(static_cast<int>(std::lround(newValue)), 0, 2);
        const int prevOs = activeOsIndex.exchange(newOs, std::memory_order_acq_rel);
        if (newOs != prevOs) {
            {
                std::lock_guard<std::mutex> lock(dspMutex);
                rebuildActiveDspLocked(activeEffectIndex.load(std::memory_order_acquire), newOs);
            }
            updateLatencyForOversampling(newOs);
        }
        return;
    }

    if (parameterID == "in_gain") {
        const float delta = newValue - lastInGainDb;
        lastInGainDb = newValue;
        if (isGainLinked() && !isUpdatingLinkedGain.load(std::memory_order_acquire) && std::fabs(delta) > 1e-4f) {
            isUpdatingLinkedGain.store(true, std::memory_order_release);
            const float nextOut = std::clamp(lastOutGainDb - delta, -24.0f, 24.0f);
            lastOutGainDb = nextOut;
            if (auto* pOut = apvts.getParameter("out_gain")) {
                pOut->setValueNotifyingHost(pOut->convertTo0to1(nextOut));
            }
            isUpdatingLinkedGain.store(false, std::memory_order_release);
        }
        return;
    }

    if (parameterID == "out_gain") {
        const float delta = newValue - lastOutGainDb;
        lastOutGainDb = newValue;
        if (isGainLinked() && !isUpdatingLinkedGain.load(std::memory_order_acquire) && std::fabs(delta) > 1e-4f) {
            isUpdatingLinkedGain.store(true, std::memory_order_release);
            const float nextIn = std::clamp(lastInGainDb - delta, -24.0f, 24.0f);
            lastInGainDb = nextIn;
            if (auto* pIn = apvts.getParameter("in_gain")) {
                pIn->setValueNotifyingHost(pIn->convertTo0to1(nextIn));
            }
            isUpdatingLinkedGain.store(false, std::memory_order_release);
        }
        return;
    }

    // Param slot change: keep savedEffectParams in sync
    if (!isSwitchingEffect.load(std::memory_order_acquire) && parameterID.startsWith("param")) {
        const int slot = parameterID.substring(5).getIntValue() - 1;
        const int effIdx = activeEffectIndex.load(std::memory_order_acquire);
        if (slot >= 0 && slot < getMaxParamSlots() && effIdx >= 0 && effIdx < getNumEffects()) {
            savedEffectParams[static_cast<size_t>(effIdx)][static_cast<size_t>(slot)] = newValue;
        }
    }
}

void MultiFxAudioProcessor::rebuildActiveDspLocked(int effectIdx, int osIdx) {
    const auto& reg = getEffectRegistry();
    if (reg.empty()) return;
    effectIdx = std::clamp(effectIdx, 0, static_cast<int>(reg.size()) - 1);
    const auto& desc = reg[static_cast<size_t>(effectIdx)];

    auto newDsp = desc.factory ? desc.factory() : nullptr;
    activeZones.clear();

    if (newDsp) {
        const int factor = osIndexToFactor(osIdx);
        const int targetSr = std::max(8000, static_cast<int>(std::lround(hostSampleRate * factor)));
        newDsp->init(targetSr);

        ZoneCollectorUI collector;
        newDsp->buildUserInterface(&collector);

        activeZones.assign(desc.params.size(), nullptr);
        std::vector<bool> used(collector.entries.size(), false);

        // First pass: exact normalized label match
        for (size_t i = 0; i < desc.params.size(); ++i) {
            const std::string want = normalizeLabel(desc.params[i].label.c_str());
            for (size_t j = 0; j < collector.entries.size(); ++j) {
                if (!used[j] && collector.entries[j].normLabel == want) {
                    activeZones[i] = collector.entries[j].zone;
                    used[j] = true;
                    break;
                }
            }
        }
        // Second pass: positional fallback for any unmatched control
        size_t nextUnused = 0;
        for (size_t i = 0; i < desc.params.size(); ++i) {
            if (activeZones[i] != nullptr) continue;
            while (nextUnused < used.size() && used[nextUnused]) ++nextUnused;
            if (nextUnused < collector.entries.size()) {
                activeZones[i] = collector.entries[nextUnused].zone;
                used[nextUnused] = true;
            }
        }
    }

    activeDsp = std::move(newDsp);
    applyParamsToFaustLocked(effectIdx);

    if (os2x) os2x->reset();
    if (os4x) os4x->reset();
}

void MultiFxAudioProcessor::applyParamsToFaustLocked(int effectIdx) {
    const auto& reg = getEffectRegistry();
    if (effectIdx < 0 || effectIdx >= static_cast<int>(reg.size())) return;
    const auto& desc = reg[static_cast<size_t>(effectIdx)];
    const int maxSlots = getMaxParamSlots();

    for (size_t i = 0; i < desc.params.size() && i < activeZones.size() && i < static_cast<size_t>(maxSlots); ++i) {
        if (activeZones[i] != nullptr && slotParamRaws[i] != nullptr) {
            const float norm = slotParamRaws[i]->load(std::memory_order_relaxed);
            *activeZones[i] = desc.params[i].toFaustValue(norm);
        }
    }
}

void MultiFxAudioProcessor::updateLatencyForOversampling(int osIdx) {
    int newLatency = 0;
    if (isPrepared.load(std::memory_order_acquire)) {
        if (osIdx == 1 && os2x) {
            newLatency = juce::roundToInt(os2x->getLatencyInSamples());
        } else if (osIdx == 2 && os4x) {
            newLatency = juce::roundToInt(os4x->getLatencyInSamples());
        }
    }
    if (newLatency != getLatencySamples()) {
        setLatencySamples(newLatency);
    }
}

void MultiFxAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    const int effIdx = activeEffectIndex.load(std::memory_order_acquire);
    const int osIdx = getOversamplingIndex();

    {
        std::lock_guard<std::mutex> lock(dspMutex);

        hostSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
        hostBlockSize = std::max(1, samplesPerBlock);

        os2x->initProcessing(static_cast<size_t>(hostBlockSize));
        os4x->initProcessing(static_cast<size_t>(hostBlockSize));
        os2x->reset();
        os4x->reset();

        const int maxOsBlock = hostBlockSize * 4 + 64;
        wetBuffer.setSize(2, hostBlockSize, false, true, true);
        faustInBuffer.setSize(2, maxOsBlock, false, true, true);
        faustOutBuffer.setSize(2, maxOsBlock, false, true, true);

        bypassWetMix.reset(hostSampleRate, 0.005);
        bypassWetMix.setCurrentAndTargetValue(isBypassed() ? 0.0f : 1.0f);

        inGainSmooth.reset(hostSampleRate, 0.005);
        inGainSmooth.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(getInGainDb()));
        outGainSmooth.reset(hostSampleRate, 0.005);
        outGainSmooth.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(getOutGainDb()));
        lastInGainDb = getInGainDb();
        lastOutGainDb = getOutGainDb();

        activeOsIndex.store(osIdx, std::memory_order_release);
        isPrepared.store(true, std::memory_order_release);
        rebuildActiveDspLocked(effIdx, osIdx);
    }

    // Notify host of latency changes only AFTER releasing dspMutex to avoid re-entrancy deadlocks
    updateLatencyForOversampling(osIdx);
}

void MultiFxAudioProcessor::releaseResources() {
    isPrepared.store(false, std::memory_order_release);
}

bool MultiFxAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto& mainIn = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    if (mainIn != mainOut)
        return false;
    return true;
}

void MultiFxAudioProcessor::processFaustBlockLocked(float* const* channels, int numCh, int numSamples) {
    if (!activeDsp || numSamples <= 0) return;

    const int dspIn = activeDsp->getNumInputs();
    const int dspOut = activeDsp->getNumOutputs();

    if (numSamples > faustInBuffer.getNumSamples()) {
        // Fallback safety if host exceeds advertised samplesPerBlock
        faustInBuffer.setSize(2, numSamples, false, false, true);
        faustOutBuffer.setSize(2, numSamples, false, false, true);
    }

    float* inL = faustInBuffer.getWritePointer(0);
    float* inR = faustInBuffer.getWritePointer(1);
    float* outL = faustOutBuffer.getWritePointer(0);
    float* outR = faustOutBuffer.getWritePointer(1);

    std::memcpy(inL, channels[0], sizeof(float) * static_cast<size_t>(numSamples));
    if (numCh >= 2) {
        std::memcpy(inR, channels[1], sizeof(float) * static_cast<size_t>(numSamples));
    } else {
        std::memcpy(inR, channels[0], sizeof(float) * static_cast<size_t>(numSamples));
    }

    FAUSTFLOAT* inPtrs[2] = { inL, inR };
    FAUSTFLOAT* outPtrs[2] = { outL, outR };

    // Handle mono-input or stereo-input Faust DSP cleanly
    activeDsp->compute(numSamples,
                       dspIn > 0 ? inPtrs : nullptr,
                       dspOut > 0 ? outPtrs : nullptr);

    if (dspOut == 1) {
        std::memcpy(outR, outL, sizeof(float) * static_cast<size_t>(numSamples));
    } else if (dspOut == 0) {
        std::memset(outL, 0, sizeof(float) * static_cast<size_t>(numSamples));
        std::memset(outR, 0, sizeof(float) * static_cast<size_t>(numSamples));
    }

    // Sanitize NaN/Inf from any extreme feedback settings
    for (int i = 0; i < numSamples; ++i) {
        float l = outL[i];
        float r = outR[i];
        if (!std::isfinite(l)) l = 0.0f;
        if (!std::isfinite(r)) r = 0.0f;
        channels[0][i] = l;
        if (numCh >= 2) channels[1][i] = r;
    }
}

void MultiFxAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numCh = std::min(buffer.getNumChannels(), 2);
    if (numSamples <= 0 || numCh <= 0) return;

    for (int ch = 2; ch < buffer.getNumChannels(); ++ch) {
        buffer.clear(ch, 0, numSamples);
    }

    const bool bypassed = isBypassed();
    bypassWetMix.setTargetValue(bypassed ? 0.0f : 1.0f);

    // If completely bypassed and ramp settled, pass dry untouched
    if (bypassed && !bypassWetMix.isSmoothing() && bypassWetMix.getCurrentValue() <= 0.0001f) {
        return;
    }

    std::unique_lock<std::mutex> lock(dspMutex, std::try_to_lock);
    if (!lock.owns_lock() || !activeDsp) {
        return;
    }

    const int effIdx = activeEffectIndex.load(std::memory_order_acquire);
    applyParamsToFaustLocked(effIdx);

    if (wetBuffer.getNumSamples() < numSamples) {
        wetBuffer.setSize(2, numSamples, false, false, true);
    }

    // Copy input into wetBuffer (stereo) and apply smoothed pre-DSP Input Gain
    wetBuffer.copyFrom(0, 0, buffer, 0, 0, numSamples);
    if (numCh >= 2) {
        wetBuffer.copyFrom(1, 0, buffer, 1, 0, numSamples);
    } else {
        wetBuffer.copyFrom(1, 0, buffer, 0, 0, numSamples);
    }

    inGainSmooth.setTargetValue(juce::Decibels::decibelsToGain(getInGainDb()));
    outGainSmooth.setTargetValue(juce::Decibels::decibelsToGain(getOutGainDb()));

    float blockInPeak = 0.0f;
    {
        float* wL = wetBuffer.getWritePointer(0);
        float* wR = wetBuffer.getWritePointer(1);
        for (int i = 0; i < numSamples; ++i) {
            const float g = inGainSmooth.getNextValue();
            wL[i] *= g;
            wR[i] *= g;
            const float ap = std::max(std::fabs(wL[i]), std::fabs(wR[i]));
            if (ap > blockInPeak) blockInPeak = ap;
        }
    }
    float prevIn = dspInPeak.load(std::memory_order_relaxed);
    if (blockInPeak > prevIn) dspInPeak.store(blockInPeak, std::memory_order_relaxed);

    const int osIdx = activeOsIndex.load(std::memory_order_acquire);
    if (osIdx == 1 && os2x) {
        juce::dsp::AudioBlock<float> block(wetBuffer.getArrayOfWritePointers(), 2, static_cast<size_t>(numSamples));
        auto osBlock = os2x->processSamplesUp(block);
        float* osCh[2] = { osBlock.getChannelPointer(0), osBlock.getChannelPointer(1) };
        processFaustBlockLocked(osCh, 2, static_cast<int>(osBlock.getNumSamples()));
        os2x->processSamplesDown(block);
    } else if (osIdx == 2 && os4x) {
        juce::dsp::AudioBlock<float> block(wetBuffer.getArrayOfWritePointers(), 2, static_cast<size_t>(numSamples));
        auto osBlock = os4x->processSamplesUp(block);
        float* osCh[2] = { osBlock.getChannelPointer(0), osBlock.getChannelPointer(1) };
        processFaustBlockLocked(osCh, 2, static_cast<int>(osBlock.getNumSamples()));
        os4x->processSamplesDown(block);
    } else {
        float* chPtrs[2] = { wetBuffer.getWritePointer(0), wetBuffer.getWritePointer(1) };
        processFaustBlockLocked(chPtrs, 2, numSamples);
    }

    // Apply smoothed post-DSP Output Gain and measure peak
    float blockOutPeak = 0.0f;
    {
        float* wL = wetBuffer.getWritePointer(0);
        float* wR = wetBuffer.getWritePointer(1);
        for (int i = 0; i < numSamples; ++i) {
            const float g = outGainSmooth.getNextValue();
            wL[i] *= g;
            wR[i] *= g;
            const float ap = std::max(std::fabs(wL[i]), std::fabs(wR[i]));
            if (ap > blockOutPeak) blockOutPeak = ap;
        }
    }
    float prevOut = pluginOutPeak.load(std::memory_order_relaxed);
    if (blockOutPeak > prevOut) pluginOutPeak.store(blockOutPeak, std::memory_order_relaxed);

    // Click-free bypass crossfade
    if (bypassWetMix.isSmoothing()) {
        for (int i = 0; i < numSamples; ++i) {
            const float w = bypassWetMix.getNextValue();
            const float d = 1.0f - w;
            for (int ch = 0; ch < numCh; ++ch) {
                const float dry = buffer.getSample(ch, i);
                const float wet = wetBuffer.getSample(ch, i);
                buffer.setSample(ch, i, dry * d + wet * w);
            }
        }
    } else {
        const float w = bypassWetMix.getCurrentValue();
        if (w >= 0.9999f) {
            for (int ch = 0; ch < numCh; ++ch) {
                buffer.copyFrom(ch, 0, wetBuffer, ch, 0, numSamples);
            }
        } else if (w > 0.0001f) {
            const float d = 1.0f - w;
            for (int ch = 0; ch < numCh; ++ch) {
                float* dst = buffer.getWritePointer(ch);
                const float* src = wetBuffer.getReadPointer(ch);
                for (int i = 0; i < numSamples; ++i) {
                    dst[i] = dst[i] * d + src[i] * w;
                }
            }
        }
    }
}

void MultiFxAudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts.copyState();
    auto xml = state.createXml();
    if (xml) {
        const auto& reg = getEffectRegistry();
        auto* metaNode = xml->createNewChildElement("FAUST2VST3_META");
        for (size_t i = 0; i < reg.size(); ++i) {
            auto* effNode = metaNode->createNewChildElement("EFFECT");
            effNode->setAttribute("slug", reg[i].slug);
            effNode->setAttribute("unlatch", effectUnlatchModes[i] ? 1 : 0);
        }
        copyXmlToBinary(*xml, destData);
    }
}

void MultiFxAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml) return;

    if (auto* metaNode = xml->getChildByName("FAUST2VST3_META")) {
        const auto& reg = getEffectRegistry();
        std::unordered_map<std::string, size_t> slugMap;
        for (size_t i = 0; i < reg.size(); ++i) slugMap[reg[i].slug] = i;

        for (auto* effNode : metaNode->getChildWithTagNameIterator("EFFECT")) {
            const std::string slug = effNode->getStringAttribute("slug").toStdString();
            auto it = slugMap.find(slug);
            if (it != slugMap.end()) {
                effectUnlatchModes[it->second] = effNode->getIntAttribute("unlatch", 0) != 0;
            }
        }
        xml->removeChildElement(metaNode, true);
    }

    if (xml->hasTagName(apvts.state.getType())) {
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
        const int effIdx = effectParamRaw ? static_cast<int>(std::lround(effectParamRaw->load())) : 0;
        const int osIdx = getOversamplingIndex();
        activeEffectIndex.store(std::clamp(effIdx, 0, std::max(0, getNumEffects() - 1)), std::memory_order_release);
        activeOsIndex.store(osIdx, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(dspMutex);
            rebuildActiveDspLocked(activeEffectIndex.load(), osIdx);
        }
        updateLatencyForOversampling(osIdx);
    }
}

juce::AudioProcessorEditor* MultiFxAudioProcessor::createEditor() {
    return new MultiFxAudioProcessorEditor(*this);
}

} // namespace faust2vst3

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new faust2vst3::MultiFxAudioProcessor();
}
