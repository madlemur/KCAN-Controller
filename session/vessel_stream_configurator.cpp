/*
 * KCAN Controller vessel stream configuration implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/vessel_stream_configurator.h"

#include "features/flight_telemetry.h"
#include "features/maneuver.h"
#ifdef KCAN_FEATURE_READOUT
#include "features/readout_telemetry.h"
#endif
#ifdef KCAN_FEATURE_NAVBALL
#include "features/navball_direction.h"
#include "features/navball_status.h"
#endif
#include "krpc/messages.h"
#include "krpc/wire.h"

#include <cstdio>

namespace kcan {

namespace {

std::vector<std::uint8_t> encode_object_argument(std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
}

std::vector<std::uint8_t> encode_u64_argument(std::uint64_t value) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, value);
    return argument;
}

#ifdef KCAN_FEATURE_RESOURCE_STREAMS
bool load_resource_names(
    std::uint64_t vessel_id,
    std::uint64_t& resources_id,
    std::vector<std::string>& names,
    VesselConfigurationOperations& operations) {
    std::vector<std::uint8_t> resources_result;
    if (!operations.invoke(
            "SpaceCenter", "Vessel_get_Resources",
            {encode_object_argument(vessel_id)}, resources_result) ||
        !krpc::decode_u64(resources_result, resources_id) ||
        resources_id == 0) {
        return false;
    }

    std::vector<std::uint8_t> names_result;
    return operations.invoke(
               "SpaceCenter", "Resources_get_Names",
               {encode_object_argument(resources_id)}, names_result) &&
           krpc::parse_resource_names(names_result, names);
}
#endif

struct SetupContext {
    VesselSession& session;
    std::uint64_t vessel_id;
    StreamOperations& stream_operations;
    VesselStreamManager& stream_manager;
    VesselConfigurationOperations& configuration_operations;
};

// Required steps abort the configuration when they fail; the others report
// their own problems and the vessel keeps working without them.
struct SetupStep {
    bool required;
    bool (*run)(SetupContext& context);
};

#if defined(KCAN_FEATURE_FLIGHT_TELEMETRY) || defined(KCAN_FEATURE_READOUT)
bool setup_flight(SetupContext& context) {
    std::vector<std::uint8_t> flight_result;
    std::uint64_t flight_object_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_Flight",
            {encode_object_argument(context.vessel_id)}, flight_result) ||
        !krpc::decode_u64(flight_result, flight_object_id) ||
        flight_object_id == 0) {
        return false;
    }
    std::vector<std::uint8_t> frame_result;
    std::uint64_t surface_frame_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_SurfaceSpeedReferenceFrame",
            {encode_object_argument(context.vessel_id)}, frame_result) ||
        !krpc::decode_u64(frame_result, surface_frame_id) ||
        surface_frame_id == 0) {
        std::printf("Surface speed reference frame unavailable\n");
        return false;
    }
    frame_result.clear();
    std::uint64_t vessel_frame_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_ReferenceFrame",
            {encode_object_argument(context.vessel_id)}, frame_result) ||
        !krpc::decode_u64(frame_result, vessel_frame_id) ||
        vessel_frame_id == 0) {
        std::printf("Vessel reference frame unavailable for flight telemetry\n");
        return false;
    }
    frame_result.clear();
    std::uint64_t hybrid_frame_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "ReferenceFrame_static_CreateHybrid",
            {encode_object_argument(vessel_frame_id),
             encode_object_argument(vessel_frame_id),
             encode_object_argument(surface_frame_id)}, frame_result) ||
        !krpc::decode_u64(frame_result, hybrid_frame_id) ||
        hybrid_frame_id == 0) {
        std::printf("Surface velocity hybrid reference frame unavailable\n");
        return false;
    }
    context.session.surface_hybrid_frame_id = hybrid_frame_id;
    const auto remove_hybrid_on_failure = [&]() {
        std::vector<std::uint8_t> ignored;
        if (!context.configuration_operations.invoke(
                "SpaceCenter", "ReferenceFrame_Remove",
                {encode_object_argument(hybrid_frame_id)}, ignored)) {
            std::printf("Failed to remove surface velocity hybrid frame\n");
        }
        context.session.surface_hybrid_frame_id = 0;
    };
    flight_result.clear();
    std::uint64_t surface_flight_object_id = 0;
    if (!context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_Flight",
            {encode_object_argument(context.vessel_id),
             encode_object_argument(hybrid_frame_id)}, flight_result) ||
        !krpc::decode_u64(flight_result, surface_flight_object_id) ||
        surface_flight_object_id == 0) {
        std::printf("Surface speed flight reference unavailable\n");
        remove_hybrid_on_failure();
        return false;
    }
#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
    features::FlightTelemetryFeature flight_feature;
    bool rollback_succeeded = true;
    if (!flight_feature.configure(
            flight_object_id, surface_flight_object_id, context.vessel_id,
            context.session, context.stream_operations, &rollback_succeeded)) {
        if (!rollback_succeeded) {
            std::printf("Failed to roll back required flight streams\n");
        }
        remove_hybrid_on_failure();
        return false;
    }
#else
    context.session.active_vessel_id = context.vessel_id;
    context.session.flight_streams_added = true;
#endif
    context.session.flight_object_id = flight_object_id;
    context.session.surface_flight_object_id = surface_flight_object_id;
    context.session.vessel_reference_frame_id = vessel_frame_id;
    return true;
}
#else
bool setup_flight(SetupContext& context) {
    context.session.active_vessel_id = context.vessel_id;
    context.session.flight_streams_added = true;
    return true;
}
#endif

#ifdef KCAN_FEATURE_READOUT
bool setup_readout(SetupContext& context) {
    VesselSession& session = context.session;
    const auto vessel = encode_object_argument(context.vessel_id);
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
        const auto frame = encode_object_argument(session.vessel_reference_frame_id);
        if (context.configuration_operations.invoke(
                "SpaceCenter", "ReferenceFrame_static_CreateHybrid",
                {frame, frame, encode_object_argument(target_frame)}, result) &&
            krpc::decode_u64(result, session.readout_hybrid_frame_id) &&
            session.readout_hybrid_frame_id != 0) {
            result.clear();
            if (!context.configuration_operations.invoke(
                    "SpaceCenter", "Vessel_Flight",
                    {vessel, encode_object_argument(session.readout_hybrid_frame_id)},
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
#endif

bool setup_control(SetupContext& context) {
    ControlBridge& control = context.session.control_bridge;
    std::vector<std::uint8_t> control_result;
    std::uint64_t control_object_id = 0;
    if (context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_Control",
            {encode_object_argument(context.vessel_id)}, control_result)) {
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
            {encode_object_argument(control.control_object_id),
             encode_u64_argument(10)},
            action_group_probe);
    if (!control.extended_action_groups_available) {
        std::printf("Extended Action Groups unavailable; using groups 0-9\n");
    }
    return true;
}

bool setup_maneuver(SetupContext& context) {
    const std::uint64_t control_object_id =
        context.session.control_bridge.control_object_id;
    if (control_object_id == 0) {
        return false;
    }
#ifdef KCAN_FEATURE_MANEUVER_TELEMETRY
    const bool telemetry_enabled = true;
#else
    const bool telemetry_enabled = false;
#endif
    features::ManeuverFeature maneuver_feature;
    if (!maneuver_feature.configure(
            control_object_id, context.session, context.stream_operations,
            telemetry_enabled)) {
        std::printf("One or more maneuver streams unavailable\n");
        return false;
    }
    return true;
}

#ifdef KCAN_FEATURE_NAVBALL
bool setup_navball(SetupContext& context) {
    VesselSession& session = context.session;
    std::vector<std::uint8_t> reference_frame_result;
    const bool reference_frame_ready =
        context.configuration_operations.invoke(
            "SpaceCenter", "Vessel_get_ReferenceFrame",
            {encode_object_argument(context.vessel_id)},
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
                {encode_object_argument(context.vessel_id),
                 encode_object_argument(session.navball_reference_frame_id)},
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
#endif

#ifdef KCAN_FEATURE_RESOURCE_STREAMS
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

    const StreamSetupResult setup = context.stream_manager.add_resource_streams(
        context.session, context.stream_operations);
    if (!setup.ready) {
        std::printf("Failed to add vessel resource stream\n");
        if (!setup.rollback_succeeded) {
            std::printf("Failed to roll back one or more resource streams\n");
        }
        publish_empty_resource_catalog(
            catalog, context.configuration_operations);
        return false;
    }
    return true;
}
#else
bool setup_resources(SetupContext& context) {
    publish_empty_resource_catalog(
        context.session.resource_catalog, context.configuration_operations);
    return true;
}
#endif

// One entry per vessel feature, in setup order. Compiled-out features are
// absent from the list.
const SetupStep kSetupSteps[] = {
    {true, setup_flight},
#ifdef KCAN_FEATURE_READOUT
    {false, setup_readout},
#endif
    {false, setup_control},
    {false, setup_maneuver},
#ifdef KCAN_FEATURE_NAVBALL
    {false, setup_navball},
#endif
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
    VesselStreamManager& stream_manager,
    VesselConfigurationOperations& configuration_operations) {
    SetupContext context{session, vessel_id, stream_operations,
                         stream_manager, configuration_operations};
    for (const SetupStep& step : kSetupSteps) {
        if (!step.run(context) && step.required) {
            return false;
        }
    }
    return true;
}

}  // namespace kcan
