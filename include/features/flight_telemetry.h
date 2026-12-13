/*
 * KCAN Controller flight telemetry kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/vessel_session.h"

#include <cstdint>
#include <vector>

namespace kcan {
namespace features {

struct FlightTelemetryUpdate {
    bool valid;
    enum class Kind : std::uint8_t { Altitude, VerticalSpeed };
    Kind kind;
    double value;
};

class FlightTelemetryFeature {
public:
    /// Adds the required altitude stream and attempts the optional vertical-speed stream.
    /// On altitude success, records vessel_id and marks flight streams configured,
    /// even if vertical-speed setup fails.
    bool configure(std::uint64_t flight_object_id,
                   std::uint64_t surface_flight_object_id,
                   std::uint64_t vessel_id,
                   VesselSession& session,
                   StreamOperations& operations);

    /// Decodes a non-null finite double for altitude or vertical speed.
    /// Returns an invalid update for other features or malformed values.
    FlightTelemetryUpdate decode(
        FeatureKind feature,
        const std::vector<std::uint8_t>& value,
        bool stream_is_null) const;
    /// Publishes valid telemetry to CAN state, converting metres to centimetres.
    /// Altitude is applied only during active flight; out-of-range altitude
    /// clears the legacy flight value but retains the readout measurement.
    /// Vertical speed is rounded and handled even outside active flight.
    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session) const;
};

}  // namespace features
}  // namespace kcan
