#pragma once

#include "FaustMinimal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace faust2vst3 {

struct TimeSyncMeta {
    bool enabled = false;
    int minMs = 0;
    int maxMs = 0;
    std::vector<std::string> notes;
};

struct LfoSyncMeta {
    bool enabled = false;
    int minDhz = 0;
    int maxDhz = 0;
    int stepDhz = 1;
    std::vector<std::string> notes;
};

struct ParamMeta {
    std::string label;
    std::string unit;
    std::string tooltip;
    float initVal = 0.0f;
    float minVal = 0.0f;
    float maxVal = 1.0f;
    float step = 0.01f;
    bool isStockVol = false;
    std::vector<std::string> values;
    TimeSyncMeta timeSync;
    LfoSyncMeta lfoSync;

    bool isDiscrete() const { return !values.empty(); }

    float toNormalized(float realVal) const {
        const float span = maxVal - minVal;
        if (span <= 1e-9f) return 0.0f;
        return std::clamp((realVal - minVal) / span, 0.0f, 1.0f);
    }

    float fromNormalized(float norm) const {
        const float u = std::clamp(norm, 0.0f, 1.0f);
        if (isDiscrete()) {
            const int n = static_cast<int>(values.size());
            const int idx = std::clamp(static_cast<int>(std::lround(u * static_cast<float>(n - 1))), 0, n - 1);
            return std::clamp(minVal + static_cast<float>(idx) * (step > 0.0f ? step : 1.0f), minVal, maxVal);
        }
        float v = minVal + u * (maxVal - minVal);
        if (step > 0.0f && (maxVal - minVal) / step <= 2000.0f) {
            v = minVal + std::round((v - minVal) / step) * step;
        }
        return std::clamp(v, minVal, maxVal);
    }

    float toFaustValue(float norm) const {
        const float v = fromNormalized(norm);
        if (isStockVol) {
            // Zoom MS Plus stock VOL curve: 0..80 -> 0.0..1.0 (unity), 80..100 -> 1.0..1.5
            return (v <= 80.0f) ? (v / 80.0f) : (1.0f + (v - 80.0f) / 40.0f);
        }
        return v;
    }

    int discreteIndex(float norm) const {
        if (!isDiscrete()) return 0;
        const int n = static_cast<int>(values.size());
        return std::clamp(static_cast<int>(std::lround(std::clamp(norm, 0.0f, 1.0f) * static_cast<float>(n - 1))),
                          0, n - 1);
    }

    std::string formatValue(float norm) const {
        if (isDiscrete()) {
            const int idx = discreteIndex(norm);
            return values[static_cast<size_t>(idx)];
        }
        const float v = fromNormalized(norm);

        if (timeSync.enabled) {
            const int click = static_cast<int>(std::lround(v));
            const int maxMsClick = timeSync.maxMs - timeSync.minMs;
            if (click <= maxMsClick) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%d ms", timeSync.minMs + click);
                return buf;
            }
            const int noteIdx = click - maxMsClick - 1;
            if (noteIdx >= 0 && noteIdx < static_cast<int>(timeSync.notes.size())) {
                return timeSync.notes[static_cast<size_t>(noteIdx)];
            }
        }

        if (lfoSync.enabled) {
            const int click = static_cast<int>(std::lround(v));
            const int maxHzClick = (lfoSync.stepDhz > 0)
                ? (lfoSync.maxDhz - lfoSync.minDhz) / lfoSync.stepDhz
                : 0;
            if (click <= maxHzClick) {
                const float hz = static_cast<float>(lfoSync.minDhz + click * lfoSync.stepDhz) * 0.1f;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.1f Hz", hz);
                return buf;
            }
            const int noteIdx = click - maxHzClick - 1;
            if (noteIdx >= 0 && noteIdx < static_cast<int>(lfoSync.notes.size())) {
                return lfoSync.notes[static_cast<size_t>(noteIdx)];
            }
        }

        char buf[48];
        if (step >= 1.0f || (std::fabs(v - std::round(v)) < 1e-4f && (maxVal - minVal) >= 10.0f)) {
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::lround(v)));
        } else if (step >= 0.1f) {
            std::snprintf(buf, sizeof(buf), "%.1f", v);
        } else {
            std::snprintf(buf, sizeof(buf), "%.2f", v);
        }

        std::string out(buf);
        if (!unit.empty()) {
            out += " ";
            out += unit;
        }
        return out;
    }
};

using DspFactoryFn = std::unique_ptr<::dsp> (*)();

struct EffectDescriptor {
    std::string slug;
    std::string name;
    std::string zd2Display;
    std::string zd2Filename;
    std::string zd2Badge;
    std::string zd2DspLoad;
    std::string zd2Id;
    int categoryId = 99;
    std::string category;
    bool zd2Footswitch = false;
    bool footswitchDefaultUnlatch = false;
    std::string description;
    std::string credits;
    std::string author;
    std::string version;
    DspFactoryFn factory = nullptr;
    std::vector<ParamMeta> params;
};

int getMaxParamSlots();
const char* getPluginDisplayName();
const std::vector<EffectDescriptor>& getEffectRegistry();

} // namespace faust2vst3
