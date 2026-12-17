#pragma once

// Minimal self-contained Faust C++ runtime interface (no external Faust SDK headers needed).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#ifndef FAUSTFLOAT
#define FAUSTFLOAT float
#endif

// Portable scalar math shims for faust2zd2 effect-local helpers.h files
static inline float sh_clipf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline float sh_minf(float a, float b) { return a < b ? a : b; }
static inline float sh_maxf(float a, float b) { return a > b ? a : b; }
static inline float sh_fabsf(float x) { return std::fabs(x); }
static inline float sh_rcp(float x) { return (x == 0.0f) ? 0.0f : (1.0f / x); }
static inline float sh_rcp_pos(float x) { return 1.0f / (x > 1.0e-12f ? x : 1.0e-12f); }
static inline float sh_sqrtf(float x) { return std::sqrt(x > 0.0f ? x : 0.0f); }
static inline float sh_floorf(float x) { return std::floor(x); }
static inline float sh_sinf(float x) { return std::sin(x); }
static inline float sh_cosf(float x) { return std::cos(x); }
static inline float sh_expf(float x) { return std::exp(x); }
static inline float sh_logf(float x) { return std::log(x > 1.0e-12f ? x : 1.0e-12f); }
static inline float sh_powf(float a, float b) { return std::pow(a, b); }

struct Meta {
    virtual ~Meta() = default;
    virtual void declare(const char* /*key*/, const char* /*value*/) {}
};

struct Soundfile;

struct UI {
    virtual ~UI() = default;

    // Layout
    virtual void openTabBox(const char* /*label*/) {}
    virtual void openHorizontalBox(const char* /*label*/) {}
    virtual void openVerticalBox(const char* /*label*/) {}
    virtual void closeBox() {}

    // Active widgets
    virtual void addButton(const char* /*label*/, FAUSTFLOAT* /*zone*/) {}
    virtual void addCheckButton(const char* /*label*/, FAUSTFLOAT* /*zone*/) {}
    virtual void addVerticalSlider(const char* /*label*/, FAUSTFLOAT* /*zone*/,
                                   FAUSTFLOAT /*init*/, FAUSTFLOAT /*min*/,
                                   FAUSTFLOAT /*max*/, FAUSTFLOAT /*step*/) {}
    virtual void addHorizontalSlider(const char* /*label*/, FAUSTFLOAT* /*zone*/,
                                     FAUSTFLOAT /*init*/, FAUSTFLOAT /*min*/,
                                     FAUSTFLOAT /*max*/, FAUSTFLOAT /*step*/) {}
    virtual void addNumEntry(const char* /*label*/, FAUSTFLOAT* /*zone*/,
                             FAUSTFLOAT /*init*/, FAUSTFLOAT /*min*/,
                             FAUSTFLOAT /*max*/, FAUSTFLOAT /*step*/) {}

    // Passive widgets
    virtual void addHorizontalBargraph(const char* /*label*/, FAUSTFLOAT* /*zone*/,
                                       FAUSTFLOAT /*min*/, FAUSTFLOAT /*max*/) {}
    virtual void addVerticalBargraph(const char* /*label*/, FAUSTFLOAT* /*zone*/,
                                     FAUSTFLOAT /*min*/, FAUSTFLOAT /*max*/) {}

    // Soundfiles & metadata
    virtual void addSoundfile(const char* /*label*/, const char* /*filename*/, Soundfile** /*sf_zone*/) {}
    virtual void declare(FAUSTFLOAT* /*zone*/, const char* /*key*/, const char* /*val*/) {}
};

class dsp {
public:
    dsp() = default;
    virtual ~dsp() = default;

    virtual int getNumInputs() = 0;
    virtual int getNumOutputs() = 0;
    virtual void buildUserInterface(UI* ui_interface) = 0;
    virtual int getSampleRate() = 0;
    virtual void init(int sample_rate) = 0;
    virtual void instanceInit(int sample_rate) = 0;
    virtual void instanceConstants(int sample_rate) = 0;
    virtual void instanceResetUserInterface() = 0;
    virtual void instanceClear() = 0;
    virtual dsp* clone() = 0;
    virtual void metadata(Meta* m) = 0;
    virtual void compute(int count, FAUSTFLOAT** inputs, FAUSTFLOAT** outputs) = 0;
    virtual void compute(double /*date_usec*/, int count, FAUSTFLOAT** inputs, FAUSTFLOAT** outputs) {
        compute(count, inputs, outputs);
    }
};
