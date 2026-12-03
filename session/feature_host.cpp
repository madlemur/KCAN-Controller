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

namespace {

using OwnsFn = bool (*)(FeatureKind);
using DispatchFn = bool (*)(FeatureKind, std::uint64_t,
                            const std::vector<std::uint8_t>&, bool,
                            VesselSession&, StreamOperations&);

struct FeatureEntry {
    OwnsFn owns;
    DispatchFn dispatch;
};

// One entry per kRPC feature. A feature compiled out by its
// KCAN_FEATURE_* flag is simply absent from this list.
const FeatureEntry kFeatures[] = {
#ifdef KCAN_FEATURE_NAVBALL
    {features::NavballStatusFeature::owns,
     features::NavballStatusFeature::dispatch},
    {features::NavballDirectionFeature::owns,
     features::NavballDirectionFeature::dispatch},
#endif
    {features::ResourceStreamFeature::owns,
     features::ResourceStreamFeature::dispatch},
    {features::FlightTelemetryFeature::owns,
     features::FlightTelemetryFeature::dispatch},
    {features::ManeuverFeature::owns,
     features::ManeuverFeature::dispatch},
};

}  // namespace

bool FeatureHost::handle(
    std::uint64_t stream_id,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& operations) const {
    const FeatureKind feature = route(stream_id, session);
    for (const FeatureEntry& entry : kFeatures) {
        if (entry.owns(feature)) {
            return entry.dispatch(feature, stream_id, value, stream_is_null,
                                  session, operations);
        }
    }
    return false;
}

}  // namespace kcan
