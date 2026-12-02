/*
 * KCAN Controller maneuver telemetry kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/maneuver.h"

#include "krpc/wire.h"
#include "krpc/messages.h"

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
    StreamOperations& operations) {
    if (control_object_id == 0) return true;
    std::uint64_t stream_id = kInvalidStreamId;
    bool success = session.flight_streams.add(
        {FeatureKind::ControlStage, StreamScope::Vessel,
         "SpaceCenter", "Control_get_CurrentStage", 0.0f, false},
        {encode_object_argument(control_object_id)},
        operations, &stream_id);
    success = session.flight_streams.add(
        {FeatureKind::ControlNodes, StreamScope::Vessel,
         "SpaceCenter", "Control_get_Nodes", 0.0f, false},
        {encode_object_argument(control_object_id)},
        operations, &stream_id) && success;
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
        if (krpc::decode_u64(value, stage)) {
            update.valid = true;
            update.stage = stage;
        }
        return update;
    }
    if (feature == FeatureKind::ControlNodes) {
        std::uint64_t node = 0;
        if (value.empty() || krpc::decode_u64(value, node)) {
            update.valid = true;
            update.node_id = node;
        }
        return update;
    }
    if (feature == FeatureKind::ManeuverDeltaV) {
        double magnitude = 0.0;
        if (krpc::decode_vector_magnitude(value, magnitude)) {
            update.valid = true;
            update.delta_v = magnitude;
        }
    }
    return update;
}

}  // namespace features
}  // namespace kcan
