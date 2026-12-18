// flipper engine — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The Airwindows plugins the effect rack uses (Airwindows by Chris Johnson, MIT License; third_party/airwindows), each
// behind one small frame: made and given its rate on the message thread, its parameters (0..1, as the plugin's own
// knobs) and its processing on the audio thread, in place, without allocating.
#pragma once

#include <cstdint>
#include <memory>

struct AirwinConsolidatedBase;

namespace flipper::fx::aw
{
enum class Model : uint8_t
{
    purestSaturation, density3, clipOnly3, fracture2,      // distort: soft, tube, clip, fold
    deRez5,                                                // crush
    toTape9,                                               // tape
    chorusEnsemble,                                        // chorus
    tapeDust,                                              // noise: dust
    tapeDelay2,                                            // echo: tape
    kWoodRoom, kRockstar2, galactic3, ultralight2, verbTiny,  // space
    adClip9, sweetWide,                                    // all: input, width
    count
};
constexpr int numModels = (int) Model::count;
const char* name (Model);  // the plugin's name (the credits, the tests)
std::unique_ptr<AirwinConsolidatedBase> makePlugin (Model);  // Airwindows.cpp

class Unit
{
public:
    Unit();
    explicit Unit (Model);  // builds it (allocates: message thread)
    ~Unit();
    Unit (Unit&&) noexcept;
    Unit& operator= (Unit&&) noexcept;

    bool valid() const { return plugin != nullptr; }
    Model model() const { return kind; }
    void setRate (double);
    void set (int index, float value);  // a parameter, 0..1 (only passed on when it changed)
    float get (int index) const;
    void process (float* left, float* right, int frames);  // in place

private:
    static constexpr int maxParams = 16;
    std::unique_ptr<AirwinConsolidatedBase> plugin;
    Model kind = Model::count;
    float shown[maxParams] {};  // the values passed on last
    bool known[maxParams] {};
};
} // namespace flipper::fx::aw
