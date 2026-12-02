/*
 * KCAN Controller feature stream update router.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/feature.h"

#include <cstdint>
#include <vector>

namespace kcan {

class VesselSession;

class FeatureHost {
public:
    FeatureKind route_navball(std::uint64_t stream_id,
                              const VesselSession& session) const;
    FeatureKind route_resource(std::uint64_t stream_id,
                               const VesselSession& session) const;
    FeatureKind route_flight(std::uint64_t stream_id,
                             const VesselSession& session) const;
};

}  // namespace kcan
