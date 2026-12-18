// flipper engine — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// Builds the sixteen Airwindows plugins (Airwindows by Chris Johnson, MIT License; third_party/airwindows, unchanged)
// in this one file, on flipper's base (AirwindowsBase.h) with rand() turned into the plugin's own awRand(). Compiled
// with fast maths (CMakeLists.txt): only the plugins live here; the frame around them is AirwindowsUnit.cpp.
#if defined(_MSC_VER)
 #define _USE_MATH_DEFINES
#endif
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <math.h>
#include <set>
#include <stdlib.h>
#include <string>

#include "AirwindowsBase.h"
#include "Airwindows.h"

// every call to rand() inside the plugins' member functions (constructors and processing) is the plugin's own
#define rand() awRand()

#include "../../third_party/airwindows/src/autogen_airwin/PurestSaturation.cpp"
#define __PurestSaturation_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/PurestSaturationProc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/Density3.cpp"
#define __Density3_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/Density3Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/ClipOnly3.cpp"
#define __ClipOnly3_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/ClipOnly3Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/Fracture2.cpp"
#define __Fracture2_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/Fracture2Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/DeRez5.cpp"
#define __DeRez5_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/DeRez5Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/ToTape9.cpp"
#define __ToTape9_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/ToTape9Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/ChorusEnsemble.cpp"
#define __ChorusEnsemble_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/ChorusEnsembleProc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/TapeDust.cpp"
#define __TapeDust_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/TapeDustProc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/TapeDelay2.cpp"
#define __TapeDelay2_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/TapeDelay2Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/kWoodRoom.cpp"
#define __kWoodRoom_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/kWoodRoomProc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/kRockstar2.cpp"
#define __kRockstar2_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/kRockstar2Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/Galactic3.cpp"
#define __Galactic3_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/Galactic3Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/Ultralight2.cpp"
#define __Ultralight2_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/Ultralight2Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/VerbTiny.cpp"
#define __VerbTiny_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/VerbTinyProc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/ADClip9.cpp"
#define __ADClip9_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/ADClip9Proc.cpp"
#include "../../third_party/airwindows/src/autogen_airwin/SweetWide.cpp"
#define __SweetWide_H 1  // the header is in already (its namespace brace sits outside its guard)
#include "../../third_party/airwindows/src/autogen_airwin/SweetWideProc.cpp"
#undef rand

namespace flipper::fx::aw
{
namespace
{
template <typename T>
std::unique_ptr<AirwinConsolidatedBase> make()
{
    return std::make_unique<T> (0);
}
} // namespace

const char* name (Model m)
{
    static const char* names[] { "PurestSaturation", "Density3", "ClipOnly3", "Fracture2", "DeRez5", "ToTape9", "ChorusEnsemble",
                                 "TapeDust", "TapeDelay2", "kWoodRoom", "kRockstar2", "Galactic3", "Ultralight2", "VerbTiny",
                                 "ADClip9", "SweetWide" };
    static_assert (std::size (names) == (size_t) numModels);
    return (int) m < numModels ? names[(size_t) m] : "";
}

std::unique_ptr<AirwinConsolidatedBase> makePlugin (Model m)
{
    using namespace airwinconsolidated;
    switch (m)
    {
        case Model::purestSaturation: return make<PurestSaturation::PurestSaturation>();
        case Model::density3: return make<Density3::Density3>();
        case Model::clipOnly3: return make<ClipOnly3::ClipOnly3>();
        case Model::fracture2: return make<Fracture2::Fracture2>();
        case Model::deRez5: return make<DeRez5::DeRez5>();
        case Model::toTape9: return make<ToTape9::ToTape9>();
        case Model::chorusEnsemble: return make<ChorusEnsemble::ChorusEnsemble>();
        case Model::tapeDust: return make<TapeDust::TapeDust>();
        case Model::tapeDelay2: return make<TapeDelay2::TapeDelay2>();
        case Model::kWoodRoom: return make<kWoodRoom::kWoodRoom>();
        case Model::kRockstar2: return make<kRockstar2::kRockstar2>();
        case Model::galactic3: return make<Galactic3::Galactic3>();
        case Model::ultralight2: return make<Ultralight2::Ultralight2>();
        case Model::verbTiny: return make<VerbTiny::VerbTiny>();
        case Model::adClip9: return make<ADClip9::ADClip9>();
        case Model::sweetWide: return make<SweetWide::SweetWide>();
        case Model::count: break;
    }
    return nullptr;
}
} // namespace flipper::fx::aw
