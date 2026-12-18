// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once

#include "Audio.h"
#include <functional>

namespace flipper
{
// Render on the file worker, before slicing or resampling. False means discard the result.
enum class Texture { vinyl, lossy, delta, cassette };
bool printTexture (Audio&, Texture, int depth, const std::function<bool()>& cancelled = {});
}
