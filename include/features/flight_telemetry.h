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
    enum class Kind : std::uint8_t { Altitude, Speed, VerticalSpeed };
    Kind kind;
    double value;
};

class FlightTelemetryFeature {
public:
    static bool owns(FeatureKind feature) {
        return feature == FeatureKind::FlightAltitude ||
               feature == FeatureKind::FlightSpeed ||
               feature == FeatureKind::FlightVerticalSpeed;
    }
    static bool dispatch(FeatureKind feature,
                         std::uint64_t stream_id,
                         const std::vector<std::uint8_t>& value,
                         bool stream_is_null,
                         VesselSession& session,
                         StreamOperations& operations) {
        (void)stream_id;
        (void)operations;
        return FlightTelemetryFeature{}.handle(
            feature, value, stream_is_null, session);
    }

    bool configure(std::uint64_t flight_object_id,
                   std::uint64_t surface_flight_object_id,
                   std::uint64_t vessel_id,
                   VesselSession& session,
                   StreamOperations& operations,
                   bool* rollback_succeeded = nullptr);

    FlightTelemetryUpdate decode(
        FeatureKind feature,
        const std::vector<std::uint8_t>& value,
        bool stream_is_null) const;
    bool handle(FeatureKind feature,
                const std::vector<std::uint8_t>& value,
                bool stream_is_null,
                VesselSession& session) const;
};

}  // namespace features
}  // namespace kcan
