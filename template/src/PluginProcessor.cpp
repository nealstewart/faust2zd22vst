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

juce::String MultiFxAudioProcessor::slotEffectParamId(int chainSlot) {
    if (chainSlot == 0) return "effect";
    return "slot" + juce::String(chainSlot + 1) + "_effect";
}

juce::String MultiFxAudioProcessor::slotBypassParamId(int chainSlot) {
    return "slot" + juce::String(chainSlot + 1) + "_bypass";
}

juce::String MultiFxAudioProcessor::slotParamId(int chainSlot, int paramIndex) {
    if (chainSlot == 0) return "param" + juce::String(paramIndex + 1);
    return "slot" + juce::String(chainSlot + 1) + "_param" + juce::String(paramIndex + 1);
}

int MultiFxAudioProcessor::emptyChoiceIndex() {
    return static_cast<int>(getEffectRegistry().size());
}

MultiFxAudioProcessor::MultiFxAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "PARAMETERS", createParameterLayout()) {
    const auto& registry = getEffectRegistry();
    const int maxParams = std::min(getMaxParamSlots(), kMaxSlotParams);

    bypassParamRaw = apvts.getRawParameterValue("bypass");
    osParamRaw = apvts.getRawParameterValue("oversampling");
    inGainParamRaw = apvts.getRawParameterValue("in_gain");
    outGainParamRaw = apvts.getRawParameterValue("out_gain");
    gainLinkParamRaw = apvts.getRawParameterValue("gain_link");

    for (int s = 0; s < kMaxChainSlots; ++s) {
        const auto su = static_cast<size_t>(s);
        slotEffectRaws[su] = apvts.getRawParameterValue(slotEffectParamId(s));
        slotBypassRaws[su] = apvts.getRawParameterValue(slotBypassParamId(s));
        slotParamRaws[su].resize(static_cast<size_t>(maxParams), nullptr);
        for (int k = 0; k < maxParams; ++k) {
            slotParamRaws[su][static_cast<size_t>(k)] = apvts.getRawParameterValue(slotParamId(s, k));
        }

        const int initEff = (s == 0 && !registry.empty()) ? 0 : -1;
        chain[su].effectIndex = initEff;
        chain[su].unlatchMode = (initEff >= 0) ? registry[static_cast<size_t>(initEff)].footswitchDefaultUnlatch : false;
        slotEffectIndices[su].store(initEff, std::memory_order_relaxed);
        slotUnlatchFlags[su].store(chain[su].unlatchMode, std::memory_order_relaxed);
        slotParamsDirty[su].store(true, std::memory_order_relaxed);
    }

    // Load Slot 0's default parameter values into APVTS without notifying host during construction
    if (!registry.empty()) {
        for (int k = 0; k < maxParams && k < static_cast<int>(registry[0].params.size()); ++k) {
            const float norm = registry[0].params[static_cast<size_t>(k)].toNormalized(
                registry[0].params[static_cast<size_t>(k)].initVal);
            if (auto* p = apvts.getParameter(slotParamId(0, k))) {
                p->setValue(norm);
            }
        }
    }

    apvts.addParameterListener("oversampling", this);
    apvts.addParameterListener("in_gain", this);
    apvts.addParameterListener("out_gain", this);
    for (int s = 0; s < kMaxChainSlots; ++s) {
        apvts.addParameterListener(slotEffectParamId(s), this);
        apvts.addParameterListener(slotBypassParamId(s), this);
        for (int k = 0; k < maxParams; ++k) {
            apvts.addParameterListener(slotParamId(s, k), this);
        }
    }

    os2x = std::make_unique<juce::dsp::Oversampling<float>>(
        2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);
    os4x = std::make_unique<juce::dsp::Oversampling<float>>(
        2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true);

    std::lock_guard<std::mutex> lock(dspMutex);
    rebuildAllSlotDspsLocked(0);
}

MultiFxAudioProcessor::~MultiFxAudioProcessor() {
    apvts.removeParameterListener("oversampling", this);
    apvts.removeParameterListener("in_gain", this);
    apvts.removeParameterListener("out_gain", this);
    const int maxParams = std::min(getMaxParamSlots(), kMaxSlotParams);
    for (int s = 0; s < kMaxChainSlots; ++s) {
        apvts.removeParameterListener(slotEffectParamId(s), this);
        apvts.removeParameterListener(slotBypassParamId(s), this);
        for (int k = 0; k < maxParams; ++k) {
            apvts.removeParameterListener(slotParamId(s, k), this);
        }
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout MultiFxAudioProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    const auto& registry = getEffectRegistry();
    juce::StringArray effectChoices;
    for (const auto& eff : registry) {
        effectChoices.add(eff.zd2Display.empty() ? eff.name : eff.zd2Display);
    }
    // Append "Empty" at the end so legacy 0..N-1 indices never shift
    effectChoices.add("Empty");
    const int emptyIdx = effectChoices.size() - 1;

    // --- Slot 1 Effect (legacy ID "effect", default 0 if registry non-empty) ---
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ slotEffectParamId(0), 1 },
        "S1 Effect",
        effectChoices,
        registry.empty() ? emptyIdx : 0));

    // --- Global parameters (legacy IDs preserved) ---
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

    const int maxParams = std::min(getMaxParamSlots(), kMaxSlotParams);

    // --- Slot 1 Params (legacy IDs "param1".."paramN") + Slot 1 Bypass ---
    for (int k = 0; k < maxParams; ++k) {
        const int paramIdx = k;
        auto attrs = juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([this, paramIdx](float value, int /*maxLen*/) -> juce::String {
                const auto& reg = getEffectRegistry();
                const int idx = getSlotEffectIndex(0);
                if (idx >= 0 && idx < static_cast<int>(reg.size())) {
                    const auto& eff = reg[static_cast<size_t>(idx)];
                    if (paramIdx < static_cast<int>(eff.params.size())) {
                        return juce::String(eff.params[static_cast<size_t>(paramIdx)].formatValue(value));
                    }
                }
                return juce::String(value, 2);
            });

        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ slotParamId(0, k), 1 },
            "S1 Param " + juce::String(k + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.0001f),
            0.5f,
            attrs));
    }

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ slotBypassParamId(0), 1 },
        "S1 Bypass",
        false));

    // --- Slots 2..6 (Effect + Bypass + Param 1..N) ---
    for (int s = 1; s < kMaxChainSlots; ++s) {
        const juce::String prefix = "S" + juce::String(s + 1) + " ";

        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ slotEffectParamId(s), 1 },
            prefix + "Effect",
            effectChoices,
            emptyIdx));

        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ slotBypassParamId(s), 1 },
            prefix + "Bypass",
            false));

        for (int k = 0; k < maxParams; ++k) {
            const int chainSlot = s;
            const int paramIdx = k;
            auto attrs = juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction([this, chainSlot, paramIdx](float value, int /*maxLen*/) -> juce::String {
                    const auto& reg = getEffectRegistry();
                    const int idx = getSlotEffectIndex(chainSlot);
                    if (idx >= 0 && idx < static_cast<int>(reg.size())) {
                        const auto& eff = reg[static_cast<size_t>(idx)];
                        if (paramIdx < static_cast<int>(eff.params.size())) {
                            return juce::String(eff.params[static_cast<size_t>(paramIdx)].formatValue(value));
                        }
                    }
                    return juce::String(value, 2);
                });

            params.push_back(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID{ slotParamId(s, k), 1 },
                prefix + "Param " + juce::String(k + 1),
                juce::NormalisableRange<float>(0.0f, 1.0f, 0.0001f),
                0.5f,
                attrs));
        }
    }

    return { params.begin(), params.end() };
}

const juce::String MultiFxAudioProcessor::getName() const {
    return getPluginDisplayName();
}

juce::AudioProcessorParameter* MultiFxAudioProcessor::getBypassParameter() const {
    return apvts.getParameter("bypass");
}

int MultiFxAudioProcessor::getSlotEffectIndex(int slotIdx) const {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return -1;
    return slotEffectIndices[static_cast<size_t>(slotIdx)].load(std::memory_order_acquire);
}

bool MultiFxAudioProcessor::isSlotBypassed(int slotIdx) const {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return true;
    auto* raw = slotBypassRaws[static_cast<size_t>(slotIdx)];
    return raw != nullptr && raw->load(std::memory_order_relaxed) >= 0.5f;
}

bool MultiFxAudioProcessor::isSlotUnlatchMode(int slotIdx) const {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return false;
    return slotUnlatchFlags[static_cast<size_t>(slotIdx)].load(std::memory_order_acquire);
}

int MultiFxAudioProcessor::getActiveSlotCount() const {
    int count = 0;
    for (int s = 0; s < kMaxChainSlots; ++s) {
        if (slotEffectIndices[static_cast<size_t>(s)].load(std::memory_order_acquire) >= 0) {
            ++count;
        }
    }
    return count;
}

const EffectDescriptor* MultiFxAudioProcessor::getFocusedEffect() const {
    const auto& reg = getEffectRegistry();
    const int idx = getActiveEffectIndex();
    if (idx < 0 || idx >= static_cast<int>(reg.size())) return nullptr;
    return &reg[static_cast<size_t>(idx)];
}

const EffectDescriptor& MultiFxAudioProcessor::getActiveEffect() const {
    const auto& reg = getEffectRegistry();
    const int idx = std::clamp(getActiveEffectIndex(), 0, std::max(0, static_cast<int>(reg.size()) - 1));
    return reg[static_cast<size_t>(idx)];
}

void MultiFxAudioProcessor::selectSlot(int slotIdx) {
    slotIdx = std::clamp(slotIdx, 0, kMaxChainSlots - 1);
    const int prev = focusedSlotIndex.exchange(slotIdx, std::memory_order_acq_rel);
    if (prev != slotIdx) {
        uiStateVersion.fetch_add(1, std::memory_order_release);
    }
}

void MultiFxAudioProcessor::setSlotEffect(int slotIdx, int effectIdx) {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return;
    const auto& reg = getEffectRegistry();
    const int numEffects = static_cast<int>(reg.size());
    if (effectIdx >= numEffects) effectIdx = numEffects - 1;
    if (effectIdx < 0) effectIdx = -1;

    const int maxParams = std::min(getMaxParamSlots(), kMaxSlotParams);

    // Reset slot's default params, bypass, and unlatch before updating the APVTS effect choice
    if (effectIdx >= 0) {
        const auto& eff = reg[static_cast<size_t>(effectIdx)];
        setSlotUnlatchMode(slotIdx, eff.footswitchDefaultUnlatch);
        for (int k = 0; k < maxParams; ++k) {
            float norm = 0.5f;
            if (k < static_cast<int>(eff.params.size())) {
                norm = eff.params[static_cast<size_t>(k)].toNormalized(eff.params[static_cast<size_t>(k)].initVal);
            }
            if (auto* p = apvts.getParameter(slotParamId(slotIdx, k))) {
                p->setValueNotifyingHost(norm);
            }
        }
    } else {
        setSlotUnlatchMode(slotIdx, false);
    }

    if (auto* bp = apvts.getParameter(slotBypassParamId(slotIdx))) {
        bp->setValueNotifyingHost(0.0f);
    }

    const int choiceIdx = (effectIdx < 0) ? emptyChoiceIndex() : effectIdx;
    if (auto* ep = apvts.getParameter(slotEffectParamId(slotIdx))) {
        ep->setValueNotifyingHost(ep->convertTo0to1(static_cast<float>(choiceIdx)));
    }

    // Ensure state is updated even if the APVTS choice value was identical
    slotParamsDirty[static_cast<size_t>(slotIdx)].store(true, std::memory_order_release);
    uiStateVersion.fetch_add(1, std::memory_order_release);
}

void MultiFxAudioProcessor::swapSlots(int fromIdx, int toIdx) {
    if (fromIdx < 0 || fromIdx >= kMaxChainSlots || toIdx < 0 || toIdx >= kMaxChainSlots || fromIdx == toIdx) {
        return;
    }

    const int maxParams = std::min(getMaxParamSlots(), kMaxSlotParams);
    const auto fu = static_cast<size_t>(fromIdx);
    const auto tu = static_cast<size_t>(toIdx);

    // Snapshot APVTS values for both slots
    const int effA = getSlotEffectIndex(fromIdx);
    const int effB = getSlotEffectIndex(toIdx);
    const bool bypA = isSlotBypassed(fromIdx);
    const bool bypB = isSlotBypassed(toIdx);
    std::vector<float> paramsA(static_cast<size_t>(maxParams), 0.5f);
    std::vector<float> paramsB(static_cast<size_t>(maxParams), 0.5f);
    for (int k = 0; k < maxParams; ++k) {
        if (slotParamRaws[fu][static_cast<size_t>(k)]) paramsA[static_cast<size_t>(k)] = slotParamRaws[fu][static_cast<size_t>(k)]->load(std::memory_order_relaxed);
        if (slotParamRaws[tu][static_cast<size_t>(k)]) paramsB[static_cast<size_t>(k)] = slotParamRaws[tu][static_cast<size_t>(k)]->load(std::memory_order_relaxed);
    }

    isSwappingSlots.store(true, std::memory_order_release);

    // Swap live DSP objects under dspMutex so reverb/delay tails stay intact
    {
        std::lock_guard<std::mutex> lock(dspMutex);
        std::swap(chain[fu], chain[tu]);
        slotEffectIndices[fu].store(chain[fu].effectIndex, std::memory_order_release);
        slotEffectIndices[tu].store(chain[tu].effectIndex, std::memory_order_release);
        slotUnlatchFlags[fu].store(chain[fu].unlatchMode, std::memory_order_release);
        slotUnlatchFlags[tu].store(chain[tu].unlatchMode, std::memory_order_release);
    }

    // Write swapped values back into APVTS for host visibility
    const int emptyIdx = emptyChoiceIndex();
    auto writeSlot = [this, maxParams, emptyIdx](int s, int effIdx, bool byp, const std::vector<float>& vals) {
        if (auto* ep = apvts.getParameter(slotEffectParamId(s))) {
            ep->setValueNotifyingHost(ep->convertTo0to1(static_cast<float>(effIdx < 0 ? emptyIdx : effIdx)));
        }
        if (auto* bp = apvts.getParameter(slotBypassParamId(s))) {
            bp->setValueNotifyingHost(byp ? 1.0f : 0.0f);
        }
        for (int k = 0; k < maxParams; ++k) {
            if (auto* p = apvts.getParameter(slotParamId(s, k))) {
                p->setValueNotifyingHost(vals[static_cast<size_t>(k)]);
            }
        }
    };
    writeSlot(fromIdx, effB, bypB, paramsB);
    writeSlot(toIdx, effA, bypA, paramsA);

    isSwappingSlots.store(false, std::memory_order_release);

    slotParamsDirty[fu].store(true, std::memory_order_release);
    slotParamsDirty[tu].store(true, std::memory_order_release);
    focusedSlotIndex.store(toIdx, std::memory_order_release);
    uiStateVersion.fetch_add(1, std::memory_order_release);
}

void MultiFxAudioProcessor::setSlotBypassed(int slotIdx, bool bypassed) {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return;
    if (auto* p = apvts.getParameter(slotBypassParamId(slotIdx))) {
        p->setValueNotifyingHost(bypassed ? 1.0f : 0.0f);
    }
    uiStateVersion.fetch_add(1, std::memory_order_release);
}

void MultiFxAudioProcessor::setSlotUnlatchMode(int slotIdx, bool unlatch) {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return;
    {
        std::lock_guard<std::mutex> lock(dspMutex);
        chain[static_cast<size_t>(slotIdx)].unlatchMode = unlatch;
    }
    slotUnlatchFlags[static_cast<size_t>(slotIdx)].store(unlatch, std::memory_order_release);
    uiStateVersion.fetch_add(1, std::memory_order_release);
}

void MultiFxAudioProcessor::selectEffect(int newIndex) {
    const int count = getNumEffects();
    if (count <= 0) return;
    newIndex = std::clamp(newIndex, 0, count - 1);
    setSlotEffect(getFocusedSlotIndex(), newIndex);
}

void MultiFxAudioProcessor::stepEffect(int delta) {
    const int count = getNumEffects();
    if (count <= 0) return;
    int cur = getActiveEffectIndex();
    int next = (cur < 0) ? (delta >= 0 ? 0 : count - 1) : ((cur + delta) % count);
    if (next < 0) next += count;
    selectEffect(next);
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
    if (parameterID == "oversampling") {
        const int newOs = std::clamp(static_cast<int>(std::lround(newValue)), 0, 2);
        const int prevOs = activeOsIndex.exchange(newOs, std::memory_order_acq_rel);
        if (newOs != prevOs) {
            {
                std::lock_guard<std::mutex> lock(dspMutex);
                rebuildAllSlotDspsLocked(newOs);
            }
            updateLatencyForOversampling(newOs);
            uiStateVersion.fetch_add(1, std::memory_order_release);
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

    if (isSwappingSlots.load(std::memory_order_acquire)) {
        return;
    }

    // Slot 0 legacy param: "param1".."paramN"
    if (parameterID.startsWith("param")) {
        slotParamsDirty[0].store(true, std::memory_order_release);
        return;
    }

    // Slot 0 legacy effect: "effect"
    if (parameterID == "effect") {
        const int rawIdx = static_cast<int>(std::lround(newValue));
        const int effIdx = (rawIdx >= 0 && rawIdx < getNumEffects()) ? rawIdx : -1;
        if (effIdx != slotEffectIndices[0].load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(dspMutex);
            chain[0].effectIndex = effIdx;
            slotEffectIndices[0].store(effIdx, std::memory_order_release);
            slotParamsDirty[0].store(true, std::memory_order_release);
            rebuildSlotDspLocked(0, activeOsIndex.load(std::memory_order_acquire));
        }
        uiStateVersion.fetch_add(1, std::memory_order_release);
        return;
    }

    // Per-slot IDs: "slot<1..6>_effect", "slot<1..6>_bypass", "slot<2..6>_param<1..N>"
    if (parameterID.startsWith("slot")) {
        const int underscore = parameterID.indexOfChar('_');
        if (underscore > 4) {
            const int slotIdx = parameterID.substring(4, underscore).getIntValue() - 1;
            if (slotIdx >= 0 && slotIdx < kMaxChainSlots) {
                const juce::String suffix = parameterID.substring(underscore + 1);
                if (suffix == "effect") {
                    const int rawIdx = static_cast<int>(std::lround(newValue));
                    const int effIdx = (rawIdx >= 0 && rawIdx < getNumEffects()) ? rawIdx : -1;
                    if (effIdx != slotEffectIndices[static_cast<size_t>(slotIdx)].load(std::memory_order_acquire)) {
                        std::lock_guard<std::mutex> lock(dspMutex);
                        chain[static_cast<size_t>(slotIdx)].effectIndex = effIdx;
                        slotEffectIndices[static_cast<size_t>(slotIdx)].store(effIdx, std::memory_order_release);
                        slotParamsDirty[static_cast<size_t>(slotIdx)].store(true, std::memory_order_release);
                        rebuildSlotDspLocked(slotIdx, activeOsIndex.load(std::memory_order_acquire));
                    }
                    uiStateVersion.fetch_add(1, std::memory_order_release);
                } else if (suffix == "bypass") {
                    uiStateVersion.fetch_add(1, std::memory_order_release);
                } else if (suffix.startsWith("param")) {
                    slotParamsDirty[static_cast<size_t>(slotIdx)].store(true, std::memory_order_release);
                }
            }
        }
    }
}

void MultiFxAudioProcessor::rebuildSlotDspLocked(int slotIdx, int osIdx) {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return;
    auto& slot = chain[static_cast<size_t>(slotIdx)];
    slot.zones.clear();
    slot.dsp.reset();

    const auto& reg = getEffectRegistry();
    if (slot.effectIndex < 0 || slot.effectIndex >= static_cast<int>(reg.size())) {
        return;
    }

    const auto& desc = reg[static_cast<size_t>(slot.effectIndex)];
    auto newDsp = desc.factory ? desc.factory() : nullptr;

    if (newDsp) {
        const int factor = osIndexToFactor(osIdx);
        const int targetSr = std::max(8000, static_cast<int>(std::lround(hostSampleRate * factor)));
        newDsp->init(targetSr);

        ZoneCollectorUI collector;
        newDsp->buildUserInterface(&collector);

        slot.zones.assign(desc.params.size(), nullptr);
        std::vector<bool> used(collector.entries.size(), false);

        for (size_t i = 0; i < desc.params.size(); ++i) {
            const std::string want = normalizeLabel(desc.params[i].label.c_str());
            for (size_t j = 0; j < collector.entries.size(); ++j) {
                if (!used[j] && collector.entries[j].normLabel == want) {
                    slot.zones[i] = collector.entries[j].zone;
                    used[j] = true;
                    break;
                }
            }
        }
        size_t nextUnused = 0;
        for (size_t i = 0; i < desc.params.size(); ++i) {
            if (slot.zones[i] != nullptr) continue;
            while (nextUnused < used.size() && used[nextUnused]) ++nextUnused;
            if (nextUnused < collector.entries.size()) {
                slot.zones[i] = collector.entries[nextUnused].zone;
                used[nextUnused] = true;
            }
        }

        slot.wetMix.reset(static_cast<double>(targetSr), 0.005);
        slot.wetMix.setCurrentAndTargetValue(isSlotBypassed(slotIdx) ? 0.0f : 1.0f);
    }

    slot.dsp = std::move(newDsp);
    applySlotParamsLocked(slotIdx);
}

void MultiFxAudioProcessor::rebuildAllSlotDspsLocked(int osIdx) {
    for (int s = 0; s < kMaxChainSlots; ++s) {
        rebuildSlotDspLocked(s, osIdx);
    }
    if (os2x) os2x->reset();
    if (os4x) os4x->reset();
}

void MultiFxAudioProcessor::applySlotParamsLocked(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= kMaxChainSlots) return;
    auto& slot = chain[static_cast<size_t>(slotIdx)];
    const auto& reg = getEffectRegistry();
    if (slot.effectIndex < 0 || slot.effectIndex >= static_cast<int>(reg.size())) return;

    const auto& desc = reg[static_cast<size_t>(slot.effectIndex)];
    const auto& raws = slotParamRaws[static_cast<size_t>(slotIdx)];

    for (size_t i = 0; i < desc.params.size() && i < slot.zones.size() && i < raws.size(); ++i) {
        if (slot.zones[i] != nullptr && raws[i] != nullptr) {
            const float norm = raws[i]->load(std::memory_order_relaxed);
            *slot.zones[i] = desc.params[i].toFaustValue(norm);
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
        faustBufA.setSize(2, maxOsBlock, false, true, true);
        faustBufB.setSize(2, maxOsBlock, false, true, true);

        bypassWetMix.reset(hostSampleRate, 0.005);
        bypassWetMix.setCurrentAndTargetValue(isBypassed() ? 0.0f : 1.0f);

        const float inDb = getInGainDb();
        const float outDb = getOutGainDb();
        cachedInGainDb = inDb;
        cachedInGainLin = juce::Decibels::decibelsToGain(inDb);
        cachedOutGainDb = outDb;
        cachedOutGainLin = juce::Decibels::decibelsToGain(outDb);

        inGainSmooth.reset(hostSampleRate, 0.005);
        inGainSmooth.setCurrentAndTargetValue(cachedInGainLin);
        outGainSmooth.reset(hostSampleRate, 0.005);
        outGainSmooth.setCurrentAndTargetValue(cachedOutGainLin);
        lastInGainDb = inDb;
        lastOutGainDb = outDb;

        activeOsIndex.store(osIdx, std::memory_order_release);
        isPrepared.store(true, std::memory_order_release);
        rebuildAllSlotDspsLocked(osIdx);
    }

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

void MultiFxAudioProcessor::processChainBlockLocked(float* const* channels, int numCh, int numSamples) {
    if (numSamples <= 0) return;

    if (numSamples > faustBufA.getNumSamples()) {
        faustBufA.setSize(2, numSamples, false, false, true);
        faustBufB.setSize(2, numSamples, false, false, true);
    }

    juce::AudioBuffer<float>* curIn = &faustBufA;
    juce::AudioBuffer<float>* curOut = &faustBufB;

    std::memcpy(curIn->getWritePointer(0), channels[0], sizeof(float) * static_cast<size_t>(numSamples));
    if (numCh >= 2) {
        std::memcpy(curIn->getWritePointer(1), channels[1], sizeof(float) * static_cast<size_t>(numSamples));
    } else {
        std::memcpy(curIn->getWritePointer(1), channels[0], sizeof(float) * static_cast<size_t>(numSamples));
    }

    bool anyProcessed = false;

    for (int s = 0; s < kMaxChainSlots; ++s) {
        auto& slot = chain[static_cast<size_t>(s)];
        if (!slot.dsp) continue;

        const bool slotBypass = isSlotBypassed(s);
        slot.wetMix.setTargetValue(slotBypass ? 0.0f : 1.0f);

        if (slotBypass && !slot.wetMix.isSmoothing() && slot.wetMix.getCurrentValue() <= 0.0001f) {
            continue;
        }

        if (slotParamsDirty[static_cast<size_t>(s)].exchange(false, std::memory_order_acq_rel)) {
            applySlotParamsLocked(s);
        }

        const int dspIn = slot.dsp->getNumInputs();
        const int dspOut = slot.dsp->getNumOutputs();

        float* inL = curIn->getWritePointer(0);
        float* inR = curIn->getWritePointer(1);
        float* outL = curOut->getWritePointer(0);
        float* outR = curOut->getWritePointer(1);

        FAUSTFLOAT* inPtrs[2] = { inL, inR };
        FAUSTFLOAT* outPtrs[2] = { outL, outR };

        slot.dsp->compute(numSamples,
                          dspIn > 0 ? inPtrs : nullptr,
                          dspOut > 0 ? outPtrs : nullptr);

        if (dspOut == 1) {
            std::memcpy(outR, outL, sizeof(float) * static_cast<size_t>(numSamples));
        } else if (dspOut == 0) {
            std::memset(outL, 0, sizeof(float) * static_cast<size_t>(numSamples));
            std::memset(outR, 0, sizeof(float) * static_cast<size_t>(numSamples));
        }

        if (slot.wetMix.isSmoothing()) {
            for (int i = 0; i < numSamples; ++i) {
                const float w = slot.wetMix.getNextValue();
                const float d = 1.0f - w;
                outL[i] = inL[i] * d + outL[i] * w;
                outR[i] = inR[i] * d + outR[i] * w;
            }
        }

        std::swap(curIn, curOut);
        anyProcessed = true;
    }

    if (!anyProcessed) return;

    const float* finalL = curIn->getReadPointer(0);
    const float* finalR = curIn->getReadPointer(1);
    for (int i = 0; i < numSamples; ++i) {
        float l = finalL[i];
        float r = finalR[i];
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

    if (bypassed && !bypassWetMix.isSmoothing() && bypassWetMix.getCurrentValue() <= 0.0001f) {
        return;
    }

    std::unique_lock<std::mutex> lock(dspMutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        return;
    }

    bool anySlotActive = false;
    for (int s = 0; s < kMaxChainSlots; ++s) {
        if (!chain[static_cast<size_t>(s)].dsp) continue;
        const bool sb = isSlotBypassed(s);
        if (!sb || chain[static_cast<size_t>(s)].wetMix.isSmoothing()
            || chain[static_cast<size_t>(s)].wetMix.getCurrentValue() > 0.0001f) {
            anySlotActive = true;
            break;
        }
    }

    if (wetBuffer.getNumSamples() < numSamples) {
        wetBuffer.setSize(2, numSamples, false, false, true);
    }

    wetBuffer.copyFrom(0, 0, buffer, 0, 0, numSamples);
    if (numCh >= 2) {
        wetBuffer.copyFrom(1, 0, buffer, 1, 0, numSamples);
    } else {
        wetBuffer.copyFrom(1, 0, buffer, 0, 0, numSamples);
    }

    const float inDb = getInGainDb();
    if (inDb != cachedInGainDb) {
        cachedInGainDb = inDb;
        cachedInGainLin = juce::Decibels::decibelsToGain(inDb);
    }
    const float outDb = getOutGainDb();
    if (outDb != cachedOutGainDb) {
        cachedOutGainDb = outDb;
        cachedOutGainLin = juce::Decibels::decibelsToGain(outDb);
    }
    inGainSmooth.setTargetValue(cachedInGainLin);
    outGainSmooth.setTargetValue(cachedOutGainLin);

    float blockInPeak = 0.0f;
    {
        float* wL = wetBuffer.getWritePointer(0);
        float* wR = wetBuffer.getWritePointer(1);
        if (inGainSmooth.isSmoothing()) {
            for (int i = 0; i < numSamples; ++i) {
                const float g = inGainSmooth.getNextValue();
                wL[i] *= g;
                wR[i] *= g;
                const float ap = std::max(std::fabs(wL[i]), std::fabs(wR[i]));
                if (ap > blockInPeak) blockInPeak = ap;
            }
        } else {
            const float g = inGainSmooth.getCurrentValue();
            if (std::fabs(g - 1.0f) > 1e-6f) {
                juce::FloatVectorOperations::multiply(wL, g, numSamples);
                juce::FloatVectorOperations::multiply(wR, g, numSamples);
            }
            const auto rL = juce::FloatVectorOperations::findMinAndMax(wL, numSamples);
            const auto rR = juce::FloatVectorOperations::findMinAndMax(wR, numSamples);
            blockInPeak = std::max({ std::fabs(rL.getStart()), std::fabs(rL.getEnd()),
                                     std::fabs(rR.getStart()), std::fabs(rR.getEnd()) });
        }
    }
    float prevIn = dspInPeak.load(std::memory_order_relaxed);
    if (blockInPeak > prevIn) dspInPeak.store(blockInPeak, std::memory_order_relaxed);

    if (anySlotActive) {
        const int osIdx = activeOsIndex.load(std::memory_order_acquire);
        if (osIdx == 1 && os2x) {
            juce::dsp::AudioBlock<float> block(wetBuffer.getArrayOfWritePointers(), 2, static_cast<size_t>(numSamples));
            auto osBlock = os2x->processSamplesUp(block);
            float* osCh[2] = { osBlock.getChannelPointer(0), osBlock.getChannelPointer(1) };
            processChainBlockLocked(osCh, 2, static_cast<int>(osBlock.getNumSamples()));
            os2x->processSamplesDown(block);
        } else if (osIdx == 2 && os4x) {
            juce::dsp::AudioBlock<float> block(wetBuffer.getArrayOfWritePointers(), 2, static_cast<size_t>(numSamples));
            auto osBlock = os4x->processSamplesUp(block);
            float* osCh[2] = { osBlock.getChannelPointer(0), osBlock.getChannelPointer(1) };
            processChainBlockLocked(osCh, 2, static_cast<int>(osBlock.getNumSamples()));
            os4x->processSamplesDown(block);
        } else {
            float* chPtrs[2] = { wetBuffer.getWritePointer(0), wetBuffer.getWritePointer(1) };
            processChainBlockLocked(chPtrs, 2, numSamples);
        }
    }

    float blockOutPeak = 0.0f;
    {
        float* wL = wetBuffer.getWritePointer(0);
        float* wR = wetBuffer.getWritePointer(1);
        if (outGainSmooth.isSmoothing()) {
            for (int i = 0; i < numSamples; ++i) {
                const float g = outGainSmooth.getNextValue();
                wL[i] *= g;
                wR[i] *= g;
                const float ap = std::max(std::fabs(wL[i]), std::fabs(wR[i]));
                if (ap > blockOutPeak) blockOutPeak = ap;
            }
        } else {
            const float g = outGainSmooth.getCurrentValue();
            if (std::fabs(g - 1.0f) > 1e-6f) {
                juce::FloatVectorOperations::multiply(wL, g, numSamples);
                juce::FloatVectorOperations::multiply(wR, g, numSamples);
            }
            const auto rL = juce::FloatVectorOperations::findMinAndMax(wL, numSamples);
            const auto rR = juce::FloatVectorOperations::findMinAndMax(wR, numSamples);
            blockOutPeak = std::max({ std::fabs(rL.getStart()), std::fabs(rL.getEnd()),
                                      std::fabs(rR.getStart()), std::fabs(rR.getEnd()) });
        }
    }
    float prevOut = pluginOutPeak.load(std::memory_order_relaxed);
    if (blockOutPeak > prevOut) pluginOutPeak.store(blockOutPeak, std::memory_order_relaxed);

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
        auto* metaNode = xml->createNewChildElement("FAUST2VST3_META");
        auto* chainNode = metaNode->createNewChildElement("CHAIN");
        chainNode->setAttribute("focused", getFocusedSlotIndex());
        chainNode->setAttribute("libraryOpen", isLibraryOpen() ? 1 : 0);

        for (int s = 0; s < kMaxChainSlots; ++s) {
            auto* slotNode = chainNode->createNewChildElement("SLOT");
            slotNode->setAttribute("index", s);
            slotNode->setAttribute("unlatch", isSlotUnlatchMode(s) ? 1 : 0);
        }

        copyXmlToBinary(*xml, destData);
    }
}

void MultiFxAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml) return;

    const auto& reg = getEffectRegistry();
    int restoredFocused = 0;
    std::array<bool, kMaxChainSlots> restoredUnlatch{};
    bool hasChainMeta = false;
    std::unordered_map<std::string, bool> legacyUnlatchBySlug;

    if (auto* metaNode = xml->getChildByName("FAUST2VST3_META")) {
        if (auto* chainNode = metaNode->getChildByName("CHAIN")) {
            hasChainMeta = true;
            restoredFocused = std::clamp(chainNode->getIntAttribute("focused", 0), 0, kMaxChainSlots - 1);
            libraryOpenState.store(chainNode->getIntAttribute("libraryOpen", 1) != 0, std::memory_order_release);
            for (auto* slotNode : chainNode->getChildWithTagNameIterator("SLOT")) {
                const int s = slotNode->getIntAttribute("index", -1);
                if (s >= 0 && s < kMaxChainSlots) {
                    restoredUnlatch[static_cast<size_t>(s)] = slotNode->getIntAttribute("unlatch", 0) != 0;
                }
            }
        } else {
            // Legacy single-effect preset metadata
            for (auto* effNode : metaNode->getChildWithTagNameIterator("EFFECT")) {
                legacyUnlatchBySlug[effNode->getStringAttribute("slug").toStdString()] =
                    effNode->getIntAttribute("unlatch", 0) != 0;
            }
        }
        xml->removeChildElement(metaNode, true);
    }

    if (xml->hasTagName(apvts.state.getType())) {
        isSwappingSlots.store(true, std::memory_order_release);
        apvts.replaceState(juce::ValueTree::fromXml(*xml));
        isSwappingSlots.store(false, std::memory_order_release);

        const int osIdx = getOversamplingIndex();
        activeOsIndex.store(osIdx, std::memory_order_release);
        focusedSlotIndex.store(restoredFocused, std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock(dspMutex);
            for (int s = 0; s < kMaxChainSlots; ++s) {
                const auto su = static_cast<size_t>(s);
                const int rawIdx = slotEffectRaws[su] ? static_cast<int>(std::lround(slotEffectRaws[su]->load())) : emptyChoiceIndex();
                const int effIdx = (rawIdx >= 0 && rawIdx < getNumEffects()) ? rawIdx : -1;
                chain[su].effectIndex = effIdx;

                bool unl = false;
                if (hasChainMeta) {
                    unl = restoredUnlatch[su];
                } else if (s == 0 && effIdx >= 0) {
                    const auto& slug = reg[static_cast<size_t>(effIdx)].slug;
                    auto it = legacyUnlatchBySlug.find(slug);
                    unl = (it != legacyUnlatchBySlug.end()) ? it->second : reg[static_cast<size_t>(effIdx)].footswitchDefaultUnlatch;
                }
                chain[su].unlatchMode = unl;
                slotEffectIndices[su].store(effIdx, std::memory_order_release);
                slotUnlatchFlags[su].store(unl, std::memory_order_release);
                slotParamsDirty[su].store(true, std::memory_order_release);
            }
            rebuildAllSlotDspsLocked(osIdx);
        }

        updateLatencyForOversampling(osIdx);
        uiStateVersion.fetch_add(1, std::memory_order_release);
    }
}

juce::AudioProcessorEditor* MultiFxAudioProcessor::createEditor() {
    return new MultiFxAudioProcessorEditor(*this);
}

} // namespace faust2vst3

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new faust2vst3::MultiFxAudioProcessor();
}
