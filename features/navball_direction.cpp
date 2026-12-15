/*
 * KCAN Controller navball direction kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/navball_direction.h"

#include "can_controller.h"
#include "krpc/messages.h"
#include "krpc/wire.h"

#include <cmath>
#include <cstdio>

namespace kcan {
namespace features {
namespace {

/// Encodes the zero vector used as the body-frame origin.
std::vector<std::uint8_t> encode_origin_argument() {
    std::vector<std::uint8_t> argument;
    for (int index = 0; index < 3; ++index) {
        krpc::append_bytes(argument, 1, std::vector<std::uint8_t>(8, 0));
    }
    return argument;
}

/// Decodes and normalizes a vector, rejecting zero or non-finite magnitude.
/// Squared-component overflow can reject otherwise finite large vectors.
bool decode_direction(const std::vector<std::uint8_t>& value,
                      NormalizedVector3& direction) {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    if (!krpc::decode_vector3(value, x, y, z)) {
        return false;
    }
    const double magnitude = std::sqrt(x * x + y * y + z * z);
    if (!std::isfinite(magnitude) || magnitude <= 0.0) {
        return false;
    }
    direction = {
        static_cast<float>(x / magnitude),
        static_cast<float>(y / magnitude),
        static_cast<float>(z / magnitude),
    };
    return true;
}

/// Adds a zero-rate SpaceCenter stream and returns its registration result.
bool add_optional_stream(StreamRegistry& registry,
                         FeatureKind feature,
                         const char* procedure,
                         const std::vector<std::vector<std::uint8_t>>& args,
                         StreamOperations& operations) {
    return registry.add(
        {feature, "SpaceCenter", procedure, 0.0f},
        args, operations);
}

}  // namespace

bool NavballDirectionFeature::configure(
    std::uint64_t flight_object_id,
    VesselSession& session,
    StreamOperations& operations) {
    if (session.navball_reference_frame_id == 0) {
        return false;
    }

    StreamRegistry& registry = session.navball_streams;
    bool success = true;
    if (flight_object_id != 0) {
        const std::vector<std::uint8_t> flight_argument =
            krpc::encode_varint(flight_object_id);
        success = add_optional_stream(
            registry, FeatureKind::NavballProgradeDirection,
            "Flight_get_Prograde", {flight_argument}, operations) && success;
        success = add_optional_stream(
            registry, FeatureKind::NavballRetrogradeDirection,
            "Flight_get_Retrograde", {flight_argument}, operations) &&
            success;
    }
    success = add_optional_stream(
        registry, FeatureKind::NavballTargetVessel,
        "get_TargetVessel", {}, operations) && success;
    success = add_optional_stream(
        registry, FeatureKind::NavballTargetBody,
        "get_TargetBody", {}, operations) && success;
    success = add_optional_stream(
        registry, FeatureKind::NavballTargetDockingPort,
        "get_TargetDockingPort", {}, operations) && success;
    if (session.active_vessel_id != 0 &&
        session.navball_reference_frame_id != 0) {
        success = registry.add(
            {FeatureKind::NavballAttitude, "SpaceCenter",
             "Vessel_Rotation", 0.0f},
            {krpc::encode_varint(session.active_vessel_id),
             krpc::encode_varint(session.navball_reference_frame_id)},
            operations) && success;
    }
    return success;
}

bool NavballDirectionFeature::handle(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& operations) const {
    if (feature == FeatureKind::NavballAttitude) {
        if (!session.should_process_flight_streams()) {
            return true;
        }
        if (stream_is_null) {
            can_clear_navball_attitude();
            return true;
        }
        double w = 0.0, x = 0.0, y = 0.0, z = 0.0;
        if (!krpc::decode_quaternion(value, w, x, y, z)) {
            return false;
        }
        return can_set_navball_attitude(
            {static_cast<float>(w), static_cast<float>(x),
             static_cast<float>(y), static_cast<float>(z)});
    }
    if (!session.should_process_flight_streams()) {
        return true;
    }
    if (feature == FeatureKind::NavballTargetVessel ||
        feature == FeatureKind::NavballTargetBody ||
        feature == FeatureKind::NavballTargetDockingPort) {
        return handle_target_source(
            feature, value, stream_is_null, session, operations);
    }
    if (feature == FeatureKind::NavballTargetBodyReferenceFrame) {
        return handle_target_body_reference_frame(
            value, stream_is_null, session, operations);
    }

    std::uint16_t signal_id = 0;
    if (feature == FeatureKind::NavballProgradeDirection) {
        signal_id = kNavballProgradeSignalId;
    } else if (feature == FeatureKind::NavballRetrogradeDirection) {
        signal_id = kNavballRetrogradeSignalId;
    } else if (feature == FeatureKind::NavballTargetDirection) {
        signal_id = kNavballTargetSignalId;
    } else if (feature == FeatureKind::NavballManeuverDirection) {
        signal_id = kNavballManeuverSignalId;
    } else {
        return false;
    }

    if (stream_is_null) {
        can_clear_navball_direction(signal_id);
        if (feature == FeatureKind::NavballTargetDirection) {
            can_clear_navball_direction(kNavballAntiTargetSignalId);
        }
        return true;
    }

    NormalizedVector3 direction{};
    if (!decode_direction(value, direction) ||
        !can_set_navball_direction(signal_id, direction)) {
        return false;
    }
    if (feature == FeatureKind::NavballTargetDirection) {
        const NormalizedVector3 anti_target = {
            -direction.x, -direction.y, -direction.z,
        };
        return can_set_navball_direction(
            kNavballAntiTargetSignalId, anti_target);
    }
    return true;
}

bool NavballDirectionFeature::handle_target_source(
    FeatureKind feature,
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& operations) const {
    std::uint64_t target_id = 0;
    if (!stream_is_null && !value.empty() &&
        !krpc::decode_u64(value, target_id)) {
        return false;
    }

    if (target_id == 0) {
        if (session.navball_target_source != feature) {
            return true;
        }
        return clear_target(session, operations);
    }
    if (session.navball_target_source == feature &&
        session.navball_target_id == target_id) {
        return true;
    }

    if (!clear_target(session, operations)) {
        return false;
    }
    session.navball_target_source = feature;
    session.navball_target_id = target_id;
    if (!add_target_position_stream(feature, target_id, session, operations)) {
        clear_target(session, operations);
        return false;
    }
    return true;
}

bool NavballDirectionFeature::handle_target_body_reference_frame(
    const std::vector<std::uint8_t>& value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& operations) const {
    if (session.navball_target_source != FeatureKind::NavballTargetBody) {
        return true;
    }
    std::uint64_t frame_id = 0;
    if (stream_is_null || value.empty() ||
        !krpc::decode_u64(value, frame_id) || frame_id == 0) {
        session.navball_target_reference_frame_id = 0;
        if (!session.navball_streams.remove_feature(
                FeatureKind::NavballTargetDirection, operations)) {
            std::printf("Failed to remove invalid target-body direction stream\n");
        }
        can_clear_navball_direction(kNavballTargetSignalId);
        can_clear_navball_direction(kNavballAntiTargetSignalId);
        return stream_is_null;
    }
    if (frame_id == session.navball_target_reference_frame_id) {
        return true;
    }

    session.navball_target_reference_frame_id = frame_id;
    if (!session.navball_streams.remove_feature(
            FeatureKind::NavballTargetDirection, operations)) {
        std::printf("Failed to replace target-body direction stream\n");
    }
    const bool added = session.navball_streams.add(
        {FeatureKind::NavballTargetDirection, "SpaceCenter",
         "TransformPosition", 0.0f},
        {encode_origin_argument(),
         krpc::encode_varint(frame_id),
         krpc::encode_varint(session.navball_reference_frame_id)},
        operations);
    if (!added) {
        std::printf("Failed to add target-body direction stream\n");
    }
    return added;
}

bool NavballDirectionFeature::add_target_position_stream(
    FeatureKind source,
    std::uint64_t target_id,
    VesselSession& session,
    StreamOperations& operations) const {
    if (source == FeatureKind::NavballTargetBody) {
        return add_optional_stream(
            session.navball_streams,
            FeatureKind::NavballTargetBodyReferenceFrame,
            "CelestialBody_get_ReferenceFrame",
            {krpc::encode_varint(target_id)}, operations);
    }

    const char* procedure =
        source == FeatureKind::NavballTargetVessel
            ? "Vessel_Position"
            : "DockingPort_Position";
    return add_optional_stream(
        session.navball_streams, FeatureKind::NavballTargetDirection,
        procedure,
        {krpc::encode_varint(target_id),
         krpc::encode_varint(session.navball_reference_frame_id)},
        operations);
}

bool NavballDirectionFeature::clear_target(
    VesselSession& session,
    StreamOperations& operations) const {
    bool success = true;
    success = session.navball_streams.remove_feature(
                  FeatureKind::NavballTargetDirection, operations) &&
              success;
    success = session.navball_streams.remove_feature(
                  FeatureKind::NavballTargetBodyReferenceFrame, operations) &&
              success;
    session.navball_target_source = FeatureKind::Unknown;
    session.navball_target_id = 0;
    session.navball_target_reference_frame_id = 0;
    can_clear_navball_direction(kNavballTargetSignalId);
    can_clear_navball_direction(kNavballAntiTargetSignalId);
    return success;
}

}  // namespace features
}  // namespace kcan
