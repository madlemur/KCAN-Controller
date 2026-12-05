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
        {FeatureKind::NavballStatusTargetVessel, StreamScope::Vessel,
         "SpaceCenter", "get_TargetVessel", 0.0f, false},
        {}, operations) &&
        success;
    success = registry.add(
        {FeatureKind::NavballStatusTargetBody, StreamScope::Vessel,
         "SpaceCenter", "get_TargetBody", 0.0f, false},
        {}, operations) &&
        success;
    success = registry.add(
        {FeatureKind::NavballStatusTargetDockingPort, StreamScope::Vessel,
         "SpaceCenter", "get_TargetDockingPort", 0.0f, false},
        {}, operations) &&
        success;
    if (!success) {
        registry.rollback(checkpoint, operations);
        return false;
    }
    return true;
}

NavballStatusUpdate NavballStatusFeature::decode(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null) const {
    if (feature == FeatureKind::NavballSAS ||
        feature == FeatureKind::NavballRCS) {
        if (stream_is_null || value.size() != 1 || value[0] > 1) {
            return {false, false};
        }
        return {true, value[0] == 1};
    }
    if (stream_is_null) return {true, false};
    std::uint64_t decoded = 0;
    if (!krpc::decode_u64(value, decoded) || decoded == 0) {
        return {false, false};
    }
    return {true, true};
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
    } else if (feature == FeatureKind::NavballStatusTargetVessel) {
        session.status_target_vessel = update.active;
        session.status_target_vessel_valid = true;
    } else if (feature == FeatureKind::NavballStatusTargetBody) {
        session.status_target_body = update.active;
        session.status_target_body_valid = true;
    } else if (feature == FeatureKind::NavballStatusTargetDockingPort) {
        session.status_target_port = update.active;
        session.status_target_port_valid = true;
    } else {
        return false;
    }
    session.has_target = session.status_target_vessel ||
                         session.status_target_body ||
                         session.status_target_port;
    session.set_navball_status(
        session.sas_active, session.rcs_active, session.has_target);
    if (feature != FeatureKind::NavballSAS &&
        feature != FeatureKind::NavballRCS &&
        !(session.status_target_vessel_valid &&
          session.status_target_body_valid &&
          session.status_target_port_valid)) {
        can_clear_navball_status(NavballStatusField::Target);
        return true;
    }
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
