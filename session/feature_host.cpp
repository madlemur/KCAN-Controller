/*
 * KCAN Controller feature stream update router implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/feature_host.h"

#include "session/vessel_session.h"
#include "features/navball_status.h"
#include "features/navball_direction.h"
#include "features/resource_stream.h"
#include "features/flight_telemetry.h"
#include "features/maneuver.h"
#include "features/readout_telemetry.h"

namespace kcan {

namespace {

// Flight telemetry and maneuver features share flight_streams.
constexpr StreamRegistry VesselSession::* kRegistries[] = {
    &VesselSession::session_streams,
    &VesselSession::navball_streams,
    &VesselSession::resource_streams,
    &VesselSession::flight_streams,
    &VesselSession::readout_streams,
};

}  // namespace

FeatureKind FeatureHost::route(
    std::uint64_t stream_id,
    const VesselSession& session) const {
    for (StreamRegistry VesselSession::* registry : kRegistries) {
        const FeatureKind kind = (session.*registry).route(stream_id);
        if (kind != FeatureKind::Unknown) return kind;
    }
    return FeatureKind::Unknown;
}

bool FeatureHost::handle(
    FeatureKind feature, std::uint64_t stream_id,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& operations) const {
    switch (feature) {
    case FeatureKind::NavballSAS:
    case FeatureKind::NavballRCS:
    case FeatureKind::NavballStatusTargetVessel:
    case FeatureKind::NavballStatusTargetBody:
    case FeatureKind::NavballStatusTargetDockingPort:
        return features::NavballStatusFeature{}.handle(
            feature, value, stream_is_null, session);
    case FeatureKind::NavballProgradeDirection:
    case FeatureKind::NavballRetrogradeDirection:
    case FeatureKind::NavballTargetVessel:
    case FeatureKind::NavballTargetBody:
    case FeatureKind::NavballTargetDockingPort:
    case FeatureKind::NavballTargetBodyReferenceFrame:
    case FeatureKind::NavballTargetDirection:
    case FeatureKind::NavballManeuverDirection:
        return features::NavballDirectionFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    case FeatureKind::ResourceAmount:
    case FeatureKind::ResourceCapacity:
        return features::ResourceStreamFeature{}.handle(
            feature, stream_id, value, session);
    case FeatureKind::FlightAltitude:
    case FeatureKind::FlightSpeed:
    case FeatureKind::FlightVerticalSpeed:
        return features::FlightTelemetryFeature{}.handle(
            feature, value, stream_is_null, session);
    case FeatureKind::ControlStage:
    case FeatureKind::ControlNodes:
    case FeatureKind::ManeuverDeltaV:
        return features::ManeuverFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    case FeatureKind::ReadoutGroundAltitude:
    case FeatureKind::ReadoutOrbitalSpeed:
    case FeatureKind::ReadoutSurfaceSpeed:
    case FeatureKind::ReadoutMissionTime:
    case FeatureKind::ReadoutApoapsis:
    case FeatureKind::ReadoutPeriapsis:
    case FeatureKind::ReadoutTargetSpeed:
    case FeatureKind::ReadoutManeuverTime:
    case FeatureKind::ReadoutSeaLevelAltitude:
    case FeatureKind::ReadoutTargetDistance:
    case FeatureKind::ReadoutTargetVessel:
    case FeatureKind::ReadoutTargetBody:
    case FeatureKind::ReadoutTargetDockingPort:
        return features::ReadoutTelemetryFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    default:
        return false;
    }
}

}  // namespace kcan
