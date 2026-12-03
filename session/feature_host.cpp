/*
 * KCAN Controller feature stream update router implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/feature_host.h"

#include "session/vessel_session.h"
#ifdef KCAN_FEATURE_NAVBALL
#include "features/navball_status.h"
#include "features/navball_direction.h"
#endif
#include "features/resource_stream.h"
#include "features/flight_telemetry.h"
#include "features/maneuver.h"

namespace kcan {

FeatureKind FeatureHost::route(
    std::uint64_t stream_id,
    const VesselSession& session) const {
    FeatureKind kind = session.session_streams.route(stream_id);
    if (kind != FeatureKind::Unknown) return kind;
    kind = session.navball_streams.route(stream_id);
    if (kind != FeatureKind::Unknown) return kind;
    kind = session.resource_streams.route(stream_id);
    if (kind != FeatureKind::Unknown) return kind;
    return session.flight_streams.route(stream_id);
}

bool FeatureHost::handle(
    std::uint64_t stream_id,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& operations) const {
    const FeatureKind feature = route(stream_id, session);
#ifdef KCAN_FEATURE_NAVBALL
    if (feature == FeatureKind::NavballSAS ||
        feature == FeatureKind::NavballRCS ||
        feature == FeatureKind::NavballTarget) {
        return features::NavballStatusFeature{}.handle(
            feature, value, stream_is_null, session);
    }
    if (feature == FeatureKind::NavballProgradeDirection ||
        feature == FeatureKind::NavballRetrogradeDirection ||
        feature == FeatureKind::NavballTargetVessel ||
        feature == FeatureKind::NavballTargetBody ||
        feature == FeatureKind::NavballTargetDockingPort ||
        feature == FeatureKind::NavballTargetBodyReferenceFrame ||
        feature == FeatureKind::NavballTargetDirection ||
        feature == FeatureKind::NavballManeuverDirection) {
        return features::NavballDirectionFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    }
#endif
    if (feature == FeatureKind::ResourceAmount ||
        feature == FeatureKind::ResourceCapacity) {
        return features::ResourceStreamFeature{}.handle(
            feature, stream_id, value, session);
    }
    if (feature == FeatureKind::FlightAltitude ||
        feature == FeatureKind::FlightSpeed ||
        feature == FeatureKind::FlightVerticalSpeed) {
        return features::FlightTelemetryFeature{}.handle(
            feature, value, stream_is_null, session);
    }
    if (feature == FeatureKind::ControlStage ||
        feature == FeatureKind::ControlNodes ||
        feature == FeatureKind::ManeuverDeltaV) {
        return features::ManeuverFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    }
    return false;
}

}  // namespace kcan
