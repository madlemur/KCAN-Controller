/*
 * KCAN Controller four-row readout telemetry.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/vessel_session.h"

namespace kcan::features {

class ReadoutTelemetryFeature {
public:
    /// Attempts readout and target-source streams, retaining successful additions.
    /// Missing orbit_id skips orbital streams and makes the result false.
    bool configure(std::uint64_t orbit_id, VesselSession& session,
                   StreamOperations& operations) const;
    /// Handles target changes or publishes a finite readout measurement.
    /// Updates are ignored outside active flight; failed target setup is cleared.
    bool handle(FeatureKind feature, const std::vector<std::uint8_t>& value,
                bool is_null, VesselSession& session,
                StreamOperations& operations) const;
    /// Clears target readouts and local target state, then removes target streams.
    /// Returns false on stream removal failure; CAN clear results are ignored.
    static bool clear_target(VesselSession& session,
                             StreamOperations& operations);
};

}  // namespace kcan::features
