/*
 * KCAN Controller feature stream update router.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/feature.h"
#include "session/stream_operations.h"

#include <cstdint>
#include <vector>

namespace kcan {

class VesselSession;

class FeatureHost {
public:
    FeatureKind route(std::uint64_t stream_id,
                      const VesselSession& session) const;
    bool handle(FeatureKind feature, std::uint64_t stream_id,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session,
                StreamOperations& operations) const;
};

}  // namespace kcan
