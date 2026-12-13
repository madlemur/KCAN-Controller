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
    /// Adds SAS/RCS streams when control_object_id is nonzero and adds target streams.
    /// On failure attempts to roll back all additions; rollback failure is not reported.
    bool configure(std::uint64_t control_object_id,
                   StreamRegistry& registry,
                   StreamOperations& operations);

    /// Decodes SAS/RCS as a boolean byte and other features as nullable object IDs.
    /// This decoder does not itself restrict non-SAS/RCS features to target kinds.
    NavballStatusUpdate decode(
        FeatureKind feature,
        const std::vector<std::uint8_t>& value,
        bool stream_is_null) const;
    /// Updates cached status and publishes its CAN field.
    /// Target status remains cleared until all three target sources are valid.
    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session) const;
};

}  // namespace features
}  // namespace kcan
