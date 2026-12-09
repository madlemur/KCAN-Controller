/*
 * KCAN Controller four-row readout telemetry.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/vessel_session.h"

namespace kcan::features {

class ReadoutTelemetryFeature {
public:
    bool configure(std::uint64_t orbit_id, VesselSession& session,
                   StreamOperations& operations) const;
    bool handle(FeatureKind feature, const std::vector<std::uint8_t>& value,
                bool is_null, VesselSession& session,
                StreamOperations& operations) const;
    static bool clear_target(VesselSession& session,
                             StreamOperations& operations);
};

}  // namespace kcan::features
