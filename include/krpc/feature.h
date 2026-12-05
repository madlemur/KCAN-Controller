/*
 * KCAN Controller kRPC feature stream contracts.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/messages.h"

#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace kcan {

constexpr std::uint64_t kInvalidStreamId =
    std::numeric_limits<std::uint64_t>::max();

enum class StreamScope : std::uint8_t {
    Scene,
    Vessel,
};

enum class FeatureKind : std::uint8_t {
    Unknown,
    Scene,
    ActiveVessel,
    NavballSAS,
    NavballRCS,
    NavballStatusTargetVessel,
    NavballStatusTargetBody,
    NavballStatusTargetDockingPort,
    NavballProgradeDirection,
    NavballRetrogradeDirection,
    NavballTargetVessel,
    NavballTargetBody,
    NavballTargetDockingPort,
    NavballTargetBodyReferenceFrame,
    NavballTargetDirection,
    NavballManeuverDirection,
    ResourceAmount,
    ResourceCapacity,
    FlightAltitude,
    FlightSpeed,
    FlightVerticalSpeed,
    ControlStage,
    ControlNodes,
    ManeuverDeltaV,
    ReadoutGroundAltitude,
    ReadoutOrbitalSpeed,
    ReadoutSurfaceSpeed,
    ReadoutMissionTime,
    ReadoutApoapsis,
    ReadoutPeriapsis,
    ReadoutTargetSpeed,
    ReadoutManeuverTime,
    ReadoutSeaLevelAltitude,
    ReadoutTargetDistance,
    ReadoutTargetVessel,
    ReadoutTargetBody,
    ReadoutTargetDockingPort,
};

struct StreamSpec {
    FeatureKind feature;
    StreamScope scope;
    const char* service;
    const char* procedure;
    float rate;
    bool required;
};

inline bool decode_bool_stream(
    const std::vector<std::uint8_t>& value) {
    if (value.size() != 8 && value.size() != 1) {
        return false;
    }
    return value.back() != 0;
}

inline bool decode_float_stream(
    const std::vector<std::uint8_t>& value,
    float& decoded) {
    if (value.size() != 4) {
        return false;
    }
    unsigned char bytes[4] = {
        value[0], value[1], value[2], value[3]};
    float result;
    std::memcpy(&result, bytes, sizeof(result));
    decoded = result;
    return true;
}

inline bool decode_double_stream(
    const std::vector<std::uint8_t>& value,
    double& decoded) {
    if (value.size() != 8) {
        return false;
    }
    unsigned char bytes[8];
    for (std::size_t index = 0; index < 8; ++index) {
        bytes[index] = value[index];
    }
    double result;
    std::memcpy(&result, bytes, sizeof(result));
    decoded = result;
    return true;
}

inline bool decode_object_id_stream(
    const std::vector<std::uint8_t>& value,
    std::uint64_t& decoded) {
    if (value.empty()) {
        decoded = 0;
        return false;
    }
    return krpc::decode_u64(value, decoded);
}

}  // namespace kcan
