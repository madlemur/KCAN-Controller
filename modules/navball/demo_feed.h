/*
 * Synthetic frame source for exercising the navball display without a bus.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "navball_module.h"

#include <cstdint>

namespace kcan::modules {

// Feeds the frames for one demo step into the module. Step 0 also selects the
// Flight scene. Returns false if any frame fails to encode.
bool feed_demo_frames(NavballModule& navball, std::uint32_t sample);

}  // namespace kcan::modules
