// flipper engine — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// The frame around one Airwindows plugin (Airwindows.h), with ordinary maths (the plugins themselves are built with fast
// maths in Airwindows.cpp, where a NaN check could be optimised away).
#include "AirwindowsBase.h"
#include "Airwindows.h"

#include <algorithm>
#include <cmath>

namespace flipper::fx::aw
{
Unit::Unit() = default;
Unit::Unit (Model m) : plugin (makePlugin (m)), kind (m) {}
Unit::~Unit() = default;
Unit::Unit (Unit&&) noexcept = default;
Unit& Unit::operator= (Unit&&) noexcept = default;

void Unit::setRate (double rate)
{
    if (plugin != nullptr)
        plugin->setSampleRate ((float) rate);
}

void Unit::set (int index, float value)
{
    if (plugin == nullptr || index < 0 || index >= maxParams)
        return;
    value = std::isfinite (value) ? std::clamp (value, 0.0f, 1.0f) : 0.0f;
    if (known[index] && value == shown[index])
        return;
    known[index] = true;
    shown[index] = value;
    plugin->setParameter (index, value);
}

float Unit::get (int index) const { return plugin != nullptr ? plugin->getParameter (index) : 0.0f; }

void Unit::process (float* left, float* right, int frames)
{
    if (plugin == nullptr || frames <= 0)
        return;
    float* io[2] { left, right };
    plugin->processReplacing (io, io, frames);
}
} // namespace flipper::fx::aw
