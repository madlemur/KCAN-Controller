/*
 * KCAN Controller maneuver telemetry kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/maneuver.h"

#include "krpc/wire.h"
#include "krpc/messages.h"
#include "can_controller.h"

#include <cmath>

namespace kcan {
namespace features {

namespace {

std::vector<std::uint8_t> encode_object_argument(std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
}

}  // namespace

bool ManeuverFeature::configure(
    std::uint64_t control_object_id,
    VesselSession& session,
    StreamOperations& operations,
    bool telemetry_enabled) {
    session.maneuver_telemetry_enabled = telemetry_enabled;
    if (control_object_id == 0) return true;
    std::uint64_t stream_id = kInvalidStreamId;
    bool success = true;
    if (telemetry_enabled) {
        success = session.flight_streams.add(
            {FeatureKind::ControlStage, StreamScope::Vessel,
             "SpaceCenter", "Control_get_CurrentStage", 0.0f, false},
            {encode_object_argument(control_object_id)},
            operations, &stream_id) && success;
    }
    bool needs_node_stream = telemetry_enabled;
#ifdef KCAN_FEATURE_NAVBALL
    needs_node_stream = true;
#endif
#ifdef KCAN_FEATURE_READOUT
    needs_node_stream = true;
#endif
    if (needs_node_stream) {
        success = session.flight_streams.add(
            {FeatureKind::ControlNodes, StreamScope::Vessel,
             "SpaceCenter", "Control_get_Nodes", 0.0f, false},
            {encode_object_argument(control_object_id)},
            operations, &stream_id) && success;
    }
    return success;
}

ManeuverUpdate ManeuverFeature::decode(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null) const {
    ManeuverUpdate update{false, 0, 0, 0.0};
    if (stream_is_null) return update;

    if (feature == FeatureKind::ControlStage) {
        std::uint64_t stage = 0;
        if (krpc::decode_u64(value, stage) &&
            (stage & 1U) == 0 && stage <= 2U * UINT8_MAX) {
            update.valid = true;
            update.stage = stage >> 1;
        }
    } else if (feature == FeatureKind::ControlNodes) {
        std::uint64_t node = 0;
        if (value.empty() || krpc::decode_first_object_id(value, node)) {
            update.valid = true;
            update.node_id = node;
        }
    } else if (feature == FeatureKind::ManeuverDeltaV) {
        double magnitude = 0.0;
        if (krpc::decode_double(value, magnitude)) {
            update.valid = true;
            update.delta_v = magnitude;
        }
    }
    return update;
}

bool ManeuverFeature::handle(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& operations) const {
    if (feature == FeatureKind::ControlStage) {
        const ManeuverUpdate update =
            decode(feature, value, stream_is_null);
        if (update.valid && update.stage <= UINT8_MAX) {
            can_set_flight_value(CanFlightValue::Stage, update.stage);
        }
        return update.valid;
    }
    if (feature == FeatureKind::ControlNodes) {
        std::uint64_t new_node_id = 0;
        if (!stream_is_null && !value.empty() &&
            !krpc::decode_first_object_id(value, new_node_id)) {
            std::printf("Received invalid maneuver node list\n");
            return false;
        }
        if (session.set_maneuver_node(new_node_id)) {
#ifdef KCAN_FEATURE_READOUT
            can_clear_readout_value(ReadoutValue::ManeuverTime);
            if (!session.flight_streams.remove_feature(
                    FeatureKind::ReadoutManeuverTime, operations)) {
                std::printf("Failed to replace maneuver time stream\n");
            }
#endif
            if (!session.flight_streams.remove_feature(
                    FeatureKind::ManeuverDeltaV, operations) &&
                session.maneuver_telemetry_enabled) {
                std::printf("Failed to replace maneuver delta-v stream\n");
            }
#ifdef KCAN_FEATURE_NAVBALL
            if (!session.flight_streams.remove_feature(
                    FeatureKind::NavballManeuverDirection, operations)) {
                std::printf("Failed to replace maneuver direction stream\n");
            }
#endif
            session.maneuver_node_id = new_node_id;
            can_clear_flight_value(CanFlightValue::ManeuverDeltaV);
#ifdef KCAN_FEATURE_NAVBALL
            can_clear_navball_direction(kNavballManeuverSignalId);
#endif
            if (session.maneuver_node_id != 0 &&
                session.maneuver_telemetry_enabled) {
                std::uint64_t delta_v_stream = kInvalidStreamId;
                std::vector<std::uint8_t> argument =
                    encode_object_argument(session.maneuver_node_id);
                if (!session.flight_streams.add(
                        {FeatureKind::ManeuverDeltaV,
                         StreamScope::Vessel,
                         "SpaceCenter",
                         "Node_get_DeltaV",
                         0.0f, false},
                        {argument}, operations, &delta_v_stream)) {
                    std::printf("Maneuver delta-v stream unavailable\n");
                }
            }
#ifdef KCAN_FEATURE_NAVBALL
            if (session.maneuver_node_id != 0 &&
                session.navball_reference_frame_id != 0) {
                const std::vector<std::uint8_t> node_argument =
                    encode_object_argument(session.maneuver_node_id);
                const std::vector<std::uint8_t> frame_argument =
                    encode_object_argument(
                        session.navball_reference_frame_id);
                if (!session.flight_streams.add(
                        {FeatureKind::NavballManeuverDirection,
                         StreamScope::Vessel,
                         "SpaceCenter", "Node_Direction",
                         0.0f, false},
                        {node_argument, frame_argument}, operations)) {
                    std::printf("Maneuver direction stream unavailable\n");
                }
            }
#endif
        }
#ifdef KCAN_FEATURE_READOUT
        if (session.maneuver_node_id != 0 &&
            session.flight_streams.find(FeatureKind::ReadoutManeuverTime) ==
                kInvalidStreamId &&
            !session.flight_streams.add(
                {FeatureKind::ReadoutManeuverTime, StreamScope::Vessel,
                 "SpaceCenter", "Node_get_TimeTo", 0.0f, false},
                {encode_object_argument(session.maneuver_node_id)},
                operations)) {
            std::printf("Maneuver time stream unavailable\n");
        }
#endif
        return true;
    }
    if (feature == FeatureKind::ManeuverDeltaV) {
        const ManeuverUpdate update =
            decode(feature, value, stream_is_null);
        if (update.valid &&
            update.delta_v >= 0.0 &&
            update.delta_v * 100.0 <= UINT32_MAX) {
            can_set_flight_value(
                CanFlightValue::ManeuverDeltaV,
                static_cast<std::uint32_t>(
                    std::round(update.delta_v * 100.0)));
            return true;
        }
        std::printf("Received invalid maneuver delta-v\n");
    }
    return false;
}

}  // namespace features
}  // namespace kcan
