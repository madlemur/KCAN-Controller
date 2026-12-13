/*
 * KCAN Controller vessel stream configuration implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/vessel_stream_configurator.h"

#include "features/flight_telemetry.h"
#include "features/maneuver.h"
#include "features/resource_stream.h"
#include "features/readout_telemetry.h"
#include "features/navball_direction.h"
#include "features/navball_status.h"
#include "krpc/messages.h"
#include "krpc/wire.h"

#include <cstdio>

namespace kcan {

namespace {

/// Retrieves the vessel's nonzero resources object ID and its resource names.
/// resources_id or names may have been modified when a later step fails.
bool load_resource_names(
    std::uint64_t vessel_id,
    std::uint64_t& resources_id,
    std::vector<std::string>& names,
    VesselConfigurationOperations& operations) {
    std::vector<std::uint8_t> resources_result;
    if (!operations.invoke(
            "SpaceCenter", "Vessel_get_Resources",
            {krpc::encode_varint(vessel_id)}, resources_result) ||
        !krpc::decode_u64(resources_result, resources_id) ||
        resources_id == 0) {
        return false;
    }

    std::vector<std::uint8_t> names_result;
    return operations.invoke(
               "SpaceCenter", "Resources_get_Names",
               {krpc::encode_varint(resources_id)}, names_result) &&
           krpc::parse_resource_names(names_result, names);
}

struct SetupContext {
    VesselSession& session;
    std::uint64_t vessel_id;
    StreamOperations& stream_operations;
    VesselConfigurationOperations& configuration_operations;
};

// Required steps abort the configuration when they fail; the others report
// their own problems and the vessel keeps working without them.
struct SetupStep {
    bool required;
    bool (*run)(SetupContext& context);
};

/// Creates flight references and required flight streams.
/// Attempts to remove the hybrid frame if later setup fails.
bool setup_flight(SetupContext& context) {
    std::vector<std::uint8_t> flight_result;
    std::uint64_t flight_object_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_Flight",
            {krpc::encode_varint(context.vessel_id)}, flight_result) ||
        !krpc::decode_u64(flight_result, flight_object_id) ||
        flight_object_id == 0) {
        return false;
    }
    std::vector<std::uint8_t> frame_result;
    std::uint64_t surface_frame_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_SurfaceSpeedReferenceFrame",
            {krpc::encode_varint(context.vessel_id)}, frame_result) ||
        !krpc::decode_u64(frame_result, surface_frame_id) ||
        surface_frame_id == 0) {
        std::printf("Surface speed reference frame unavailable\n");
        return false;
    }
    frame_result.clear();
    std::uint64_t vessel_frame_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_ReferenceFrame",
            {krpc::encode_varint(context.vessel_id)}, frame_result) ||
        !krpc::decode_u64(frame_result, vessel_frame_id) ||
        vessel_frame_id == 0) {
        std::printf("Vessel reference frame unavailable for flight telemetry\n");
        return false;
    }
    frame_result.clear();
    std::uint64_t hybrid_frame_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "ReferenceFrame_static_CreateHybrid",
            {krpc::encode_varint(vessel_frame_id),
             krpc::encode_varint(vessel_frame_id),
             krpc::encode_varint(surface_frame_id)}, frame_result) ||
        !krpc::decode_u64(frame_result, hybrid_frame_id) ||
        hybrid_frame_id == 0) {
        std::printf("Surface velocity hybrid reference frame unavailable\n");
        return false;
    }
    context.session.surface_hybrid_frame_id = hybrid_frame_id;
    /// Attempts remote frame removal and clears its local ID even on failure.
    const auto remove_hybrid_on_failure = [&]() {
        std::vector<std::uint8_t> ignored;
        if (!context.configuration_operations.invoke(
                "SpaceCenter", "ReferenceFrame_Remove",
                {krpc::encode_varint(hybrid_frame_id)}, ignored)) {
            std::printf("Failed to remove surface velocity hybrid frame\n");
        }
        context.session.surface_hybrid_frame_id = 0;
    };
    flight_result.clear();
    std::uint64_t surface_flight_object_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_Flight",
            {krpc::encode_varint(context.vessel_id),
             krpc::encode_varint(hybrid_frame_id)}, flight_result) ||
        !krpc::decode_u64(flight_result, surface_flight_object_id) ||
        surface_flight_object_id == 0) {
        std::printf("Surface speed flight reference unavailable\n");
        remove_hybrid_on_failure();
        return false;
    }
    features::FlightTelemetryFeature flight_feature;
    if (!flight_feature.configure(
            flight_object_id, surface_flight_object_id, context.vessel_id,
            context.session, context.stream_operations)) {
        remove_hybrid_on_failure();
        return false;
    }
    context.session.flight_object_id = flight_object_id;
    context.session.surface_flight_object_id = surface_flight_object_id;
    context.session.vessel_reference_frame_id = vessel_frame_id;
    return true;
}

/// Configures readout streams, tolerating unavailable orbit or target-speed references.
/// Created target-speed references are recorded in the session.
bool setup_readout(SetupContext& context) {
    VesselSession& session = context.session;
    const auto vessel = krpc::encode_varint(context.vessel_id);
    std::vector<std::uint8_t> result;
    std::uint64_t orbit_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_Orbit", {vessel}, result) ||
        !krpc::decode_u64(result, orbit_id) || orbit_id == 0) {
        std::printf("Vessel orbit unavailable for readout\n");
        orbit_id = 0;
    }

    result.clear();
    std::uint64_t target_frame = 0;
    if (context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_TargetSpeedReferenceFrame",
            {vessel}, result) &&
        krpc::decode_u64(result, target_frame) && target_frame != 0) {
        result.clear();
        const auto frame = krpc::encode_varint(session.vessel_reference_frame_id);
        if (context.configuration_operations.invoke(
                "SpaceCenter", "ReferenceFrame_static_CreateHybrid",
                {frame, frame, krpc::encode_varint(target_frame)}, result) &&
            krpc::decode_u64(result, session.readout_hybrid_frame_id) &&
            session.readout_hybrid_frame_id != 0) {
            result.clear();
            if (!context.configuration_operations.invoke(
                    "SpaceCenter", "Vessel_Flight",
                    {vessel, krpc::encode_varint(session.readout_hybrid_frame_id)},
                    result) ||
                !krpc::decode_u64(result, session.readout_target_flight_id) ||
                session.readout_target_flight_id == 0) {
                std::printf("Target speed flight reference unavailable\n");
                session.readout_target_flight_id = 0;
            }
        } else {
            session.readout_hybrid_frame_id = 0;
        }
    }
    if (session.readout_target_flight_id == 0) {
        std::printf("Target speed readout unavailable\n");
    }
    features::ReadoutTelemetryFeature feature;
    return feature.configure(orbit_id, session, context.stream_operations);
}

/// Obtains vessel controls and probes extended action groups, logging failures.
/// Lack of extended groups falls back to groups 0-9.
bool setup_control(SetupContext& context) {
    ControlBridge& control = context.session.control_bridge;
    std::vector<std::uint8_t> control_result;
    std::uint64_t control_object_id = 0;
    if (context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_Control",
            {krpc::encode_varint(context.vessel_id)}, control_result)) {
        krpc::decode_u64(control_result, control_object_id);
    }
    control.control_object_id = control_object_id;
    if (control.control_object_id == 0) {
        std::printf("Failed to obtain vessel control interface\n");
        return false;
    }
    std::vector<std::uint8_t> action_group_probe;
    control.extended_action_groups_available =
        context.configuration_operations.invoke(
            "SpaceCenter", "Control_GetActionGroup",
            {krpc::encode_varint(control.control_object_id),
             krpc::encode_varint(10)},
            action_group_probe);
    if (!control.extended_action_groups_available) {
        std::printf("Extended Action Groups unavailable; using groups 0-9\n");
    }
    return true;
}

/// Configures maneuver streams when a control object is available.
bool setup_maneuver(SetupContext& context) {
    const std::uint64_t control_object_id =
        context.session.control_bridge.control_object_id;
    if (control_object_id == 0) {
        return false;
    }
    features::ManeuverFeature maneuver_feature;
    if (!maneuver_feature.configure(
            control_object_id, context.session, context.stream_operations)) {
        std::printf("One or more maneuver streams unavailable\n");
        return false;
    }
    return true;
}

/// Attempts navball status and direction setup, logging unavailable components.
/// Both configurations are attempted even if the first fails.
bool setup_navball(SetupContext& context) {
    VesselSession& session = context.session;
    std::vector<std::uint8_t> reference_frame_result;
    const bool reference_frame_ready =
        context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_ReferenceFrame",
            {krpc::encode_varint(context.vessel_id)},
            reference_frame_result) &&
        krpc::decode_u64(
            reference_frame_result, session.navball_reference_frame_id) &&
        session.navball_reference_frame_id != 0;
    if (!reference_frame_ready) {
        session.navball_reference_frame_id = 0;
        std::printf("Vessel reference frame unavailable for navball\n");
    }

    std::uint64_t flight_object_id = 0;
    if (session.navball_reference_frame_id != 0) {
        std::vector<std::uint8_t> flight_result;
        if (!context.configuration_operations.invoke(
                "SpaceCenter", "Vessel_Flight",
                {krpc::encode_varint(context.vessel_id),
                 krpc::encode_varint(session.navball_reference_frame_id)},
                flight_result) ||
            !krpc::decode_u64(flight_result, flight_object_id) ||
            flight_object_id == 0) {
            flight_object_id = 0;
            std::printf("Vessel flight reference unavailable for navball\n");
        }
    }

    bool ok = true;
    features::NavballStatusFeature status_feature;
    if (!status_feature.configure(
            session.control_bridge.control_object_id,
            session.navball_streams, context.stream_operations)) {
        std::printf("One or more navball status streams unavailable\n");
        ok = false;
    }
    features::NavballDirectionFeature direction_feature;
    if (!direction_feature.configure(
            flight_object_id, session, context.stream_operations)) {
        std::printf("One or more navball direction streams unavailable\n");
        ok = false;
    }
    return ok;
}

/// Loads and publishes the catalog, then configures resource streams.
/// Publishes an empty catalog after failures and logs rollback failures.
bool setup_resources(SetupContext& context) {
    ResourceCatalog& catalog = context.session.resource_catalog;
    std::vector<std::string> names;
    if (!load_resource_names(
            context.vessel_id, catalog.resources_id, names,
            context.configuration_operations)) {
        std::printf("Failed to retrieve vessel resource names\n");
        publish_empty_resource_catalog(
            catalog, context.configuration_operations);
        return false;
    }

    catalog.set_names(names);
    ++catalog.generation;
    if (!context.configuration_operations.publish_resource_catalog(
            names, catalog.generation)) {
        std::printf("Invalid or unpublishable vessel resource catalog\n");
        publish_empty_resource_catalog(
            catalog, context.configuration_operations);
        return false;
    }

    features::ResourceStreamFeature feature;
    bool rollback_succeeded = true;
    if (!feature.configure(catalog, context.session.resource_streams,
                           context.stream_operations, &rollback_succeeded)) {
        std::printf("Failed to add vessel resource stream\n");
        if (!rollback_succeeded) {
            std::printf("Failed to roll back one or more resource streams\n");
        }
        publish_empty_resource_catalog(
            catalog, context.configuration_operations);
        return false;
    }
    return true;
}

// One entry per vessel feature, in setup order.
const SetupStep kSetupSteps[] = {
    {true, setup_flight},
    {false, setup_readout},
    {false, setup_control},
    {false, setup_maneuver},
    {false, setup_navball},
    {false, setup_resources},
};

}  // namespace

void publish_empty_resource_catalog(
    ResourceCatalog& catalog,
    VesselConfigurationOperations& configuration_operations) {
    ++catalog.generation;
    if (!configuration_operations.publish_resource_catalog(
            {}, catalog.generation)) {
        std::printf("Failed to publish empty resource catalog\n");
    }
}

bool configure_vessel(
    VesselSession& session,
    std::uint64_t vessel_id,
    StreamOperations& stream_operations,
    VesselConfigurationOperations& configuration_operations) {
    SetupContext context{session, vessel_id, stream_operations,
                         configuration_operations};
    for (const SetupStep& step : kSetupSteps) {
        if (!step.run(context) && step.required) {
            return false;
        }
    }
    return true;
}

}  // namespace kcan
