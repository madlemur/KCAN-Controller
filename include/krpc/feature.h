/*
 * KCAN Controller kRPC feature stream contracts.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <limits>

namespace kcan {

constexpr std::uint64_t kInvalidStreamId =
    std::numeric_limits<std::uint64_t>::max();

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
    const char* service;
    const char* procedure;
    float rate;
};

}  // namespace kcan
