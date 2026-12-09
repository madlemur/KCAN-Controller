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
