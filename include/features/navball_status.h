/*
 * KCAN Controller navball-status kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/stream_registry.h"
#include "session/vessel_session.h"

#include <cstdint>
#include <vector>

namespace kcan {
namespace features {

struct NavballStatusUpdate {
    bool valid;
    bool active;
};

class NavballStatusFeature {
public:
    static bool owns(FeatureKind feature) {
        return feature == FeatureKind::NavballSAS ||
               feature == FeatureKind::NavballRCS ||
               feature == FeatureKind::NavballStatusTargetVessel ||
               feature == FeatureKind::NavballStatusTargetBody ||
               feature == FeatureKind::NavballStatusTargetDockingPort;
    }
    static bool dispatch(FeatureKind feature,
                         std::uint64_t stream_id,
                         const std::vector<std::uint8_t>& value,
                         bool stream_is_null,
                         VesselSession& session,
                         StreamOperations& operations) {
        (void)stream_id;
        (void)operations;
        return NavballStatusFeature{}.handle(feature, value, stream_is_null, session);
    }

    bool configure(std::uint64_t control_object_id,
                   StreamRegistry& registry,
                   StreamOperations& operations);

    NavballStatusUpdate decode(
        FeatureKind feature,
        const std::vector<std::uint8_t>& value,
        bool stream_is_null) const;
    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session) const;
};

}  // namespace features
}  // namespace kcan
