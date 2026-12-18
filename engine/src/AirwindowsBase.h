// flipper engine — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The base the Airwindows plugins (third_party/airwindows, MIT) are built on here: the same interface as Airwindows
// Consolidated's airwin_consolidated_base.h (the plugin files check __audioeffect__ and then use this one instead), plus
// a random number generator of each plugin's own. Airwindows.cpp builds the plugin files with rand() turned into
// awRand(), so the dither seed a plugin's constructor picks and the dust model's dust come from it: every plugin
// starts from the same fixed seed (a bounce sounds the same every time) and the audio thread never calls the C
// library's rand(), which takes a lock. Nothing here allocates.
#pragma once

#define __audioeffect__ 1

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

typedef int32_t audioMasterCallback;
typedef int32_t VstInt32;
typedef int32_t VstPlugCategory;
static constexpr int32_t kPlugCategEffect { 1 };
static constexpr int32_t kVstMaxProgNameLen { 64 };
static constexpr int32_t kVstMaxParamStrLen { 32 };
static constexpr int32_t kVstMaxProductStrLen { 32 };
static constexpr int32_t kVstMaxVendorStrLen { 32 };

struct AirwinConsolidatedBase
{
    AirwinConsolidatedBase (audioMasterCallback, int, int) {}
    virtual ~AirwinConsolidatedBase() = default;

    static inline float defaultSampleRate { 44100.0f };
    float sampleRate { defaultSampleRate };
    void setSampleRate (float sr) { sampleRate = sr; }
    float getSampleRate() { return sampleRate; }

    // the plugin's own random numbers, 0 .. RAND_MAX (xorshift32 from a fixed seed)
    static constexpr uint32_t randSeed = 0x2545f491u;
    uint32_t randState = randSeed;
    int awRand()
    {
        randState ^= randState << 13;
        randState ^= randState >> 17;
        randState ^= randState << 5;
        return (int) (randState % ((uint32_t) RAND_MAX + 1u));
    }
    void seedRand (uint32_t seed) { randState = seed != 0 ? seed : randSeed; }

    virtual bool getEffectName (char*) { return false; }
    virtual void setNumInputs (int) {}
    virtual void setNumOutputs (int) {}
    virtual void setUniqueID (int) {}
    virtual bool canProcessReplacing() { return true; }
    virtual bool canDoubleReplacing() { return false; }
    virtual void programsAreChunks (bool) {}

    virtual void processReplacing (float** inputs, float** outputs, VstInt32 sampleFrames) = 0;
    virtual void processDoubleReplacing (double** inputs, double** outputs, VstInt32 sampleFrames) = 0;
    virtual float getParameter (VstInt32 index) = 0;
    virtual void setParameter (VstInt32 index, float value) = 0;
    virtual void getParameterLabel (VstInt32 index, char* text) = 0;
    virtual void getParameterName (VstInt32 index, char* text) = 0;
    virtual void getParameterDisplay (VstInt32 index, char* text) = 0;
    virtual bool parameterTextToValue (VstInt32, const char*, float&) { return false; }
    virtual bool canConvertParameterTextToValue (VstInt32) { return false; }
};

typedef AirwinConsolidatedBase AudioEffectX;
typedef AudioEffectX AudioEffect;

inline void vst_strncpy (char* dst, const char* src, int n) { std::strncpy (dst, src, (size_t) n); }
inline void float2string (float f, char* txt, int n) { std::snprintf (txt, (size_t) n, "%8.4f", (double) f); }
inline void int2string (int i, char* t, size_t num) { std::snprintf (t, num, "%d", i); }
inline void dB2string (float value, char* t, size_t num)
{
    if (value <= 0.00001f)
        vst_strncpy (t, "-inf", (int) num);
    else
        float2string ((float) (20.0 * std::log10 (value)), t, (int) num);
}
// text to value (the plugins' parameterTextToValue; flipper never calls it)
inline bool string2float (const char* txt, float& f)
{
    char* end = nullptr;
    const float v = std::strtof (txt, &end);
    if (end == txt)
        return false;
    f = v;
    return true;
}
inline bool string2dBNorm (const char* txt, float& f)
{
    if (std::strstr (txt, "-inf") != nullptr)
    {
        f = 0.0f;
        return true;
    }
    float v = 0.0f;
    if (! string2float (txt, v))
        return false;
    f = std::pow (10.0f, v / 20.0f);
    return true;
}
