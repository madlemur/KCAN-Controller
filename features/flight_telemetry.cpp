/*
 * KCAN Controller flight telemetry kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/flight_telemetry.h"

#include "krpc/wire.h"
#include "krpc/messages.h"
#include "can_controller.h"

#include <cmath>
#include <limits>

namespace kcan {
namespace features {

namespace {

std::vector<std::uint8_t> encode_object_argument(std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
}

}  // namespace

bool FlightTelemetryFeature::configure(
    std::uint64_t flight_object_id,
    std::uint64_t surface_flight_object_id,
    std::uint64_t vessel_id,
    VesselSession& session,
    StreamOperations& operations,
    bool* rollback_succeeded) {
    const std::size_t checkpoint = session.flight_streams.checkpoint();
    std::uint64_t stream_id = kInvalidStreamId;

    if (!session.flight_streams.add(
            {FeatureKind::FlightAltitude, StreamScope::Vessel,
             "SpaceCenter", "Flight_get_MeanAltitude", 0.0f, true},
            {encode_object_argument(flight_object_id)},
            operations, &stream_id)) {
        if (rollback_succeeded) *rollback_succeeded = true;
        return false;
    }
    if (!session.flight_streams.add(
            {FeatureKind::FlightSpeed, StreamScope::Vessel,
             "SpaceCenter", "Flight_get_Speed", 0.0f, true},
            {encode_object_argument(surface_flight_object_id)},
            operations, &stream_id)) {
        const bool rolled_back =
            session.flight_streams.rollback(checkpoint, operations);
        if (rollback_succeeded) *rollback_succeeded = rolled_back;
        return false;
    }
    if (!session.flight_streams.add(
            {FeatureKind::FlightVerticalSpeed, StreamScope::Vessel,
             "SpaceCenter", "Flight_get_VerticalSpeed", 0.0f, false},
            {encode_object_argument(surface_flight_object_id)},
            operations, &stream_id)) {
        std::uint64_t unused = kInvalidStreamId;
        (void)unused;
    }

    session.active_vessel_id = vessel_id;
    session.flight_streams_added = true;
    if (rollback_succeeded) *rollback_succeeded = true;
    return true;
}

FlightTelemetryUpdate FlightTelemetryFeature::decode(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null) const {
    if (stream_is_null || value.size() != 8) {
        return {false, FlightTelemetryUpdate::Kind::Altitude, 0.0};
    }
    double decoded = 0.0;
    if (!krpc::decode_double(value, decoded)) {
        return {false, FlightTelemetryUpdate::Kind::Altitude, 0.0};
    }
    if (feature == FeatureKind::FlightAltitude) {
        return {true, FlightTelemetryUpdate::Kind::Altitude, decoded};
    }
    if (feature == FeatureKind::FlightSpeed) {
        return {true, FlightTelemetryUpdate::Kind::Speed, decoded};
    }
    return {true, FlightTelemetryUpdate::Kind::VerticalSpeed, decoded};
}

bool FlightTelemetryFeature::handle(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session) const {
    const FlightTelemetryUpdate update =
        decode(feature, value, stream_is_null);
    if (!update.valid) return false;
    if (update.kind == FlightTelemetryUpdate::Kind::Altitude &&
        session.should_process_flight_streams()) {
        const double altitude_cm = update.value * 100.0;
        if (altitude_cm >= 0.0 && altitude_cm <= 4294967295.0) {
            can_set_flight_value(
                CanFlightValue::Altitude,
                static_cast<std::uint32_t>(altitude_cm));
        } else {
            return false;
        }
    } else if (update.kind == FlightTelemetryUpdate::Kind::Speed &&
               session.should_process_flight_streams()) {
        const double speed_cm = update.value * 100.0;
        if (speed_cm >= 0.0 && speed_cm <= 4294967295.0) {
            can_set_flight_value(CanFlightValue::Speed,
                                 static_cast<std::uint32_t>(speed_cm));
        } else {
            return false;
        }
    } else if (update.kind ==
               FlightTelemetryUpdate::Kind::VerticalSpeed) {
        const double speed = update.value * 100.0;
        if (std::isfinite(speed) &&
            speed >= std::numeric_limits<std::int32_t>::min() &&
            speed <= std::numeric_limits<std::int32_t>::max()) {
            can_set_flight_value(
                CanFlightValue::VerticalSpeed,
                static_cast<std::int32_t>(std::round(speed)));
        } else {
            return false;
        }
    }
    return true;
}

}  // namespace features
}  // namespace kcan
