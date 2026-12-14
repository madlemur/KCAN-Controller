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
    switch (feature_metadata(feature).family) {
    case FeatureFamily::NavballStatus:
        return features::NavballStatusFeature{}.handle(
            feature, value, stream_is_null, session);
    case FeatureFamily::NavballDirection:
        return features::NavballDirectionFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    case FeatureFamily::Resource:
        return features::ResourceStreamFeature{}.handle(
            feature, stream_id, value, session);
    case FeatureFamily::FlightTelemetry:
        return features::FlightTelemetryFeature{}.handle(
            feature, value, stream_is_null, session);
    case FeatureFamily::Maneuver:
        return features::ManeuverFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    case FeatureFamily::ReadoutTelemetry:
        return features::ReadoutTelemetryFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    case FeatureFamily::None:
        return false;
    }
    return false;
}

}  // namespace kcan
