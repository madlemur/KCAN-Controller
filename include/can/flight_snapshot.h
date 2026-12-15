/*
 * KCAN controller flight snapshot types.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol_types.h"

#include <cstddef>
#include <cstdint>

namespace kcan {

struct NavballMarkerSnapshot {
    NormalizedVector3 direction{};
    bool available = false;
};

struct FlightSnapshot {
    std::uint32_t altitude_cm = 0;
    std::int32_t vertical_speed_cm_per_s = 0;
    std::uint32_t maneuver_delta_v_cm_per_s = 0;
    std::uint8_t navball_flags = 0;
    std::uint8_t stage = 0;
    bool altitude_fresh = false;
    bool vertical_speed_fresh = false;
    bool maneuver_delta_v_fresh = false;
    bool stage_fresh = false;
    bool navball_status_fresh = false;
    UnitQuaternion navball_attitude{};
    bool navball_attitude_fresh = false;
    NavballMarkerSnapshot navball_markers[kNavballMarkerCount]{};
    ReadoutTelemetry readout[kReadoutValueCount]{};
};

}  // namespace kcan
