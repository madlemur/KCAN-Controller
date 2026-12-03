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
    static bool owns(FeatureKind feature) {
        return feature == FeatureKind::ControlStage ||
               feature == FeatureKind::ControlNodes ||
               feature == FeatureKind::ManeuverDeltaV;
    }
    static bool dispatch(FeatureKind feature,
                         std::uint64_t stream_id,
                         const std::vector<std::uint8_t>& value,
                         bool stream_is_null,
                         VesselSession& session,
                         StreamOperations& operations) {
        (void)stream_id;
        (void)operations;
        return ManeuverFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    }

    bool configure(std::uint64_t control_object_id,
                   VesselSession& session,
                   StreamOperations& operations,
                   bool telemetry_enabled = true);

    ManeuverUpdate decode(
        FeatureKind feature,
        const std::vector<std::uint8_t>& value,
        bool stream_is_null) const;
    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session,
                StreamOperations& operations) const;
};

}  // namespace features
}  // namespace kcan
