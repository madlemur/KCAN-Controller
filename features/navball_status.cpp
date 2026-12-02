/*
 * KCAN Controller navball-status kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/navball_status.h"

#include "krpc/messages.h"
#include "krpc/wire.h"

namespace kcan {
namespace features {

namespace {

std::vector<std::uint8_t> encode_object_argument(
    std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
}

}  // namespace

bool NavballStatusFeature::configure(
    std::uint64_t control_object_id,
    std::uint64_t vessel_id,
    StreamRegistry& registry,
    StreamOperations& operations) {
    const std::size_t checkpoint = registry.checkpoint();
    bool success = true;
    if (control_object_id != 0) {
        success = registry.add(
            {FeatureKind::NavballSAS, StreamScope::Vessel,
             "SpaceCenter", "Control_get_SAS", 0.0f, false},
            {encode_object_argument(control_object_id)}, operations) &&
            success;
        success = registry.add(
            {FeatureKind::NavballRCS, StreamScope::Vessel,
             "SpaceCenter", "Control_get_RCS", 0.0f, false},
            {encode_object_argument(control_object_id)}, operations) &&
            success;
    }
    success = registry.add(
        {FeatureKind::NavballTarget, StreamScope::Vessel,
         "SpaceCenter", "Vessel_get_Target", 0.0f, false},
        {encode_object_argument(vessel_id)}, operations) &&
        success;
    if (!success) {
        registry.rollback(checkpoint, operations);
        return false;
    }
    return true;
}

NavballStatusUpdate NavballStatusFeature::decode(
    FeatureKind,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null) const {
    if (stream_is_null || value.empty()) {
        return {true, false};
    }
    if (value.size() == 1) {
        return {true, value[0] != 0};
    }
    std::uint64_t decoded = 0;
    if (!krpc::decode_u64(value, decoded)) {
        return {false, false};
    }
    return {true, decoded != 0};
}

}  // namespace features
}  // namespace kcan
