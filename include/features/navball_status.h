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
    bool configure(std::uint64_t control_object_id,
                   std::uint64_t vessel_id,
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
