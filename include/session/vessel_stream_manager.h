/*
 * KCAN Controller vessel stream setup and rollback.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/vessel_session.h"
#include "krpc/feature.h"

#include <cstdint>

namespace kcan {

struct StreamSetupResult {
    bool ready;
    bool rollback_succeeded;
};

class VesselStreamManager {
public:
    StreamSetupResult add_required_flight_streams(
        VesselSession& session, std::uint64_t vessel_id,
        std::uint64_t flight_object_id, StreamOperations& operations) const;

    bool add_optional_stream(
        VesselSession& session, const char* procedure,
        std::uint64_t object_id, std::uint64_t& stream_id,
        StreamOperations& operations,
        FeatureKind feature = FeatureKind::Unknown) const;

    StreamSetupResult add_resource_streams(
        VesselSession& session, StreamOperations& operations) const;
};

}  // namespace kcan
