/*
 * KCAN Controller feature stream update router implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/feature_host.h"

#include "session/vessel_session.h"

namespace kcan {

FeatureKind FeatureHost::route_navball(
    std::uint64_t stream_id,
    const VesselSession& session) const {
    return session.navball_streams.route(stream_id);
}

FeatureKind FeatureHost::route_resource(
    std::uint64_t stream_id,
    const VesselSession& session) const {
    return session.resource_streams.route(stream_id);
}

FeatureKind FeatureHost::route_flight(
    std::uint64_t stream_id,
    const VesselSession& session) const {
    return session.flight_streams.route(stream_id);
}

}  // namespace kcan
