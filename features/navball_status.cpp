/*
 * KCAN Controller navball-status kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/navball_status.h"

#include "krpc/messages.h"
#include "krpc/wire.h"
#include "can_controller.h"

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

bool NavballStatusFeature::handle(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session) const {
    const NavballStatusUpdate update =
        decode(feature, value, stream_is_null);
    if (!update.valid) return false;
    if (feature == FeatureKind::NavballSAS) {
        session.sas_active = update.active;
    } else if (feature == FeatureKind::NavballRCS) {
        session.rcs_active = update.active;
    } else {
        session.has_target = update.active;
    }
    session.set_navball_status(
        session.sas_active, session.rcs_active, session.has_target);
    can_set_navball_status(
        {session.sas_active, session.rcs_active, session.has_target},
        feature == FeatureKind::NavballSAS
            ? NavballStatusField::Sas
            : feature == FeatureKind::NavballRCS
                  ? NavballStatusField::Rcs
                  : NavballStatusField::Target);
    return true;
}

}  // namespace features
}  // namespace kcan
