// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once

#include <flipper/Pad.h>
#include <array>

namespace flipperplug::playback
{
// The host stores stretch, repitch, grain. The screen and MIDI present
// repitch first. Derive the inverse so MIDI stepping never assumes a swap.
using flipper::Mode;
inline constexpr std::array items { (int) Mode::classic, (int) Mode::stretch, (int) Mode::grain };
constexpr int indexOf (int value)
{
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i] == value) return (int) i;
    return 0;
}
static_assert (items[0] == 1 && items[1] == 0 && items[2] == 2);
} // namespace flipperplug::playback
