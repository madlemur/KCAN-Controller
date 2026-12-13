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
    /// Attempts direction and target-source streams using the navball reference frame.
    /// Returns false if the frame is absent or an addition fails; successful
    /// additions are retained. A zero flight object skips prograde/retrograde.
    bool configure(std::uint64_t flight_object_id,
                   VesselSession& session,
                   StreamOperations& operations);

    /// Routes target changes or normalizes and publishes direction values.
    /// Outside active flight, updates are ignored. Null values clear directions;
    /// target and anti-target publications can partially succeed.
    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session,
                StreamOperations& operations) const;

private:
    /// Replaces the active target and its streams, or clears it on a null/zero ID.
    /// Clearing a different target source is ignored.
    bool handle_target_source(FeatureKind feature,
                              const std::vector<std::uint8_t>& value,
                              bool stream_is_null,
                              VesselSession& session,
                              StreamOperations& operations) const;
    /// Tracks the target body's frame and replaces its transformed-position stream.
    /// Invalid frames clear directions; removal failure is logged but not propagated.
    bool handle_target_body_reference_frame(
        const std::vector<std::uint8_t>& value,
        bool stream_is_null,
        VesselSession& session,
        StreamOperations& operations) const;
    /// Adds a body reference-frame stream or a vessel/docking-port position stream.
    bool add_target_position_stream(FeatureKind source,
                                    std::uint64_t target_id,
                                    VesselSession& session,
                                    StreamOperations& operations) const;
    /// Removes target streams, resets target state, and clears both CAN directions.
    /// Returns false if a stream removal fails; local state is cleared regardless.
    bool clear_target(VesselSession& session,
                      StreamOperations& operations) const;
};

}  // namespace features
}  // namespace kcan
