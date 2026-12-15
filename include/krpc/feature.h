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
    NavballAttitude,
    ResourceAmount,
    ResourceCapacity,
    FlightAltitude,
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
    ReadoutTargetDistance,
    ReadoutTargetVessel,
    ReadoutTargetBody,
    ReadoutTargetDockingPort,
};

enum class FeatureRegistryKind : std::uint8_t {
    Session,
    Navball,
    Resource,
    Flight,
    Readout,
};

enum class FeatureFamily : std::uint8_t {
    None,
    NavballStatus,
    NavballDirection,
    Resource,
    FlightTelemetry,
    Maneuver,
    ReadoutTelemetry,
};

struct FeatureMetadata {
    FeatureRegistryKind registry;
    FeatureFamily family;
    bool telemetry_refresh;
};

/// Returns the shared registry, handler family, and refresh policy for a feature.
constexpr FeatureMetadata feature_metadata(FeatureKind feature) {
    switch (feature) {
        case FeatureKind::Scene:
        case FeatureKind::ActiveVessel:
            return {FeatureRegistryKind::Session, FeatureFamily::None, false};
        case FeatureKind::NavballSAS:
        case FeatureKind::NavballRCS:
        case FeatureKind::NavballStatusTargetVessel:
        case FeatureKind::NavballStatusTargetBody:
        case FeatureKind::NavballStatusTargetDockingPort:
            return {FeatureRegistryKind::Navball,
                    FeatureFamily::NavballStatus, true};
        case FeatureKind::NavballProgradeDirection:
        case FeatureKind::NavballRetrogradeDirection:
        case FeatureKind::NavballTargetDirection:
        case FeatureKind::NavballManeuverDirection:
            return {FeatureRegistryKind::Navball,
                    FeatureFamily::NavballDirection, true};
        case FeatureKind::NavballAttitude:
            return {FeatureRegistryKind::Navball,
                    FeatureFamily::NavballDirection, false};
        case FeatureKind::NavballTargetVessel:
        case FeatureKind::NavballTargetBody:
        case FeatureKind::NavballTargetDockingPort:
        case FeatureKind::NavballTargetBodyReferenceFrame:
            return {FeatureRegistryKind::Navball,
                    FeatureFamily::NavballDirection, false};
        case FeatureKind::ResourceAmount:
        case FeatureKind::ResourceCapacity:
            return {FeatureRegistryKind::Resource,
                    FeatureFamily::Resource, false};
        case FeatureKind::FlightAltitude:
        case FeatureKind::FlightVerticalSpeed:
            return {FeatureRegistryKind::Flight,
                    FeatureFamily::FlightTelemetry, true};
        case FeatureKind::ControlStage:
        case FeatureKind::ManeuverDeltaV:
            return {FeatureRegistryKind::Flight,
                    FeatureFamily::Maneuver, true};
        case FeatureKind::ControlNodes:
            return {FeatureRegistryKind::Flight,
                    FeatureFamily::Maneuver, false};
        case FeatureKind::ReadoutGroundAltitude:
        case FeatureKind::ReadoutOrbitalSpeed:
        case FeatureKind::ReadoutSurfaceSpeed:
        case FeatureKind::ReadoutMissionTime:
        case FeatureKind::ReadoutApoapsis:
        case FeatureKind::ReadoutPeriapsis:
        case FeatureKind::ReadoutTargetSpeed:
        case FeatureKind::ReadoutManeuverTime:
        case FeatureKind::ReadoutTargetDistance:
        case FeatureKind::ReadoutTargetVessel:
        case FeatureKind::ReadoutTargetBody:
        case FeatureKind::ReadoutTargetDockingPort:
            return {FeatureRegistryKind::Readout,
                    FeatureFamily::ReadoutTelemetry, true};
        case FeatureKind::Unknown:
            break;
    }
    return {FeatureRegistryKind::Session, FeatureFamily::None, false};
}

struct StreamSpec {
    FeatureKind feature;
    const char* service;
    const char* procedure;
    float rate;
};

}  // namespace kcan
