/*
 * KCAN Controller maneuver telemetry kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/vessel_session.h"

#include <cstdint>
#include <vector>

namespace kcan {
namespace features {

struct ManeuverUpdate {
    bool valid;
    std::uint64_t node_id;
    std::uint64_t stage;
    double delta_v;
};

class ManeuverFeature {
public:
    /// Attempts stage and node streams, retaining successful additions on failure.
    /// A zero control object is treated as a successful no-op.
    bool configure(std::uint64_t control_object_id,
                   VesselSession& session,
                   StreamOperations& operations);

    /// Decodes a non-null stage, first node ID, or finite delta-v value.
    /// An empty node list represents no node; stage uses nonnegative zigzag encoding.
    ManeuverUpdate decode(
        FeatureKind feature,
        const std::vector<std::uint8_t>& value,
        bool stream_is_null) const;
    /// Publishes stage or delta-v, or updates node-dependent streams.
    /// A null node list clears the node; stream replacement failures are logged
    /// but do not cause node handling to fail. Delta-v must fit unsigned cm/s.
    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session,
                StreamOperations& operations) const;
};

}  // namespace features
}  // namespace kcan
