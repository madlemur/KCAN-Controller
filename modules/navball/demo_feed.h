/*
 * Synthetic frame source for exercising the navball display without a bus.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "navball_module.h"

#include <cstdint>

namespace kcan::modules {

/// Feeds synthetic status and animated markers into the module.
/// Step zero also selects Flight. Returns false on encoding failure; prior
/// frames may already have been delivered, and on_frame results are ignored.
bool feed_demo_frames(NavballModule& navball, std::uint32_t sample);

}  // namespace kcan::modules
