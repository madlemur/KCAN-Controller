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
    /// Finds the first matching stream in session, navball, resource, flight,
    /// then readout registries; returns Unknown if no feature is found.
    FeatureKind route(std::uint64_t stream_id,
                      const VesselSession& session) const;
    /// Dispatches a value to the handler for feature.
    /// Handlers may update session state, publish CAN values, or change streams;
    /// returns false for unsupported features or rejected values.
    bool handle(FeatureKind feature, std::uint64_t stream_id,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session,
                StreamOperations& operations) const;
};

}  // namespace kcan
