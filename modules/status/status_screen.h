/*
 * Lays out a StatusSnapshot on a 128x64 monochrome canvas.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "mono_canvas.h"
#include "status_module.h"

namespace kcan::modules {

/// Clear the canvas and draw scene, heartbeat, rate, and CAN counters.
/// The layout expects 128x64 pixels; overflowing text is clipped.
void render_status(const StatusSnapshot& snapshot, MonoCanvas& canvas);

}  // namespace kcan::modules
