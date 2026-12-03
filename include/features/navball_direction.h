/*
 * KCAN Controller navball direction kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/vessel_session.h"

#include <cstdint>
#include <vector>

namespace kcan {
namespace features {

class NavballDirectionFeature {
public:
    static bool owns(FeatureKind feature) {
        return feature == FeatureKind::NavballProgradeDirection ||
               feature == FeatureKind::NavballRetrogradeDirection ||
               feature == FeatureKind::NavballTargetVessel ||
               feature == FeatureKind::NavballTargetBody ||
               feature == FeatureKind::NavballTargetDockingPort ||
               feature == FeatureKind::NavballTargetBodyReferenceFrame ||
               feature == FeatureKind::NavballTargetDirection ||
               feature == FeatureKind::NavballManeuverDirection;
    }
    static bool dispatch(FeatureKind feature,
                         std::uint64_t stream_id,
                         const std::vector<std::uint8_t>& value,
                         bool stream_is_null,
                         VesselSession& session,
                         StreamOperations& operations) {
        (void)stream_id;
        (void)operations;
        return NavballDirectionFeature{}.handle(
            feature, value, stream_is_null, session, operations);
    }

    bool configure(std::uint64_t flight_object_id,
                   VesselSession& session,
                   StreamOperations& operations);

    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session,
                StreamOperations& operations) const;

private:
    bool handle_target_source(FeatureKind feature,
                              const std::vector<std::uint8_t>& value,
                              bool stream_is_null,
                              VesselSession& session,
                              StreamOperations& operations) const;
    bool handle_target_body_reference_frame(
        const std::vector<std::uint8_t>& value,
        bool stream_is_null,
        VesselSession& session,
        StreamOperations& operations) const;
    bool add_target_position_stream(FeatureKind source,
                                    std::uint64_t target_id,
                                    VesselSession& session,
                                    StreamOperations& operations) const;
    bool clear_target(VesselSession& session,
                      StreamOperations& operations) const;
};

}  // namespace features
}  // namespace kcan
