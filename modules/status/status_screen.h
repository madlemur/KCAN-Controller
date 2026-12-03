/*
 * Lays out a StatusSnapshot on a 128x64 monochrome canvas.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "mono_canvas.h"
#include "status_module.h"

namespace kcan::modules {

// Clears the canvas and draws the snapshot. Expects a 128x64 canvas.
void render_status(const StatusSnapshot& snapshot, MonoCanvas& canvas);

}  // namespace kcan::modules
