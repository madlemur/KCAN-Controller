/*
 * KCAN Controller Pico stream update hooks implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/pico_stream_update_hooks.h"

#include "can_controller.h"
#include "krpc/wire.h"
#include "session/vessel_stream_configurator.h"
#ifdef KCAN_FEATURE_READOUT
#include "features/readout_telemetry.h"
#endif

#include <cstdio>

namespace kcan {
namespace app {

namespace {

constexpr std::uint32_t kCanPublishTimeoutMs = 100;

template <typename Message, typename Publisher>
void enqueue_can_message(
    krpc::Clock& clock,
    Publisher publisher,
    const Message& message) {
    const std::uint32_t started_ms = clock.now_ms();
    while (!publisher(message)) {
        if (clock.now_ms() - started_ms >= kCanPublishTimeoutMs) {
            std::printf("Dropped CAN publish message: queue timeout\n");
            return;
        }
        clock.sleep_ms(1);
    }
}

}  // namespace

PicoStreamUpdateHooks::PicoStreamUpdateHooks(
    krpc::Clock& clock,
    VesselConfigurationOperations& configuration_operations)
    : clock_(clock),
      configuration_operations_(configuration_operations) {}

bool PicoStreamUpdateHooks::publish_scene_change(std::uint32_t scene) {
    if (scene > static_cast<std::uint32_t>(Scene::Administration)) {
        std::printf("Received invalid kRPC scene value %lu\n",
                    static_cast<unsigned long>(scene));
        return false;
    }
    enqueue_can_message(
        clock_, can_publish_scene_change, static_cast<Scene>(scene));
    return true;
}

void PicoStreamUpdateHooks::clear_vessel_streams(
    VesselSession& session,
    StreamOperations& operations) {
    const std::uint64_t hybrid_frames[] = {
        session.surface_hybrid_frame_id, session.readout_hybrid_frame_id,
    };
    can_clear_flight_state();
    session.control_bridge.reset();
    if (!session.remove_vessel_streams(operations)) {
        std::printf("Failed to remove one or more vessel streams\n");
    }
    for (const std::uint64_t hybrid_frame_id : hybrid_frames) {
        if (hybrid_frame_id == 0) continue;
        std::vector<std::uint8_t> argument;
        std::vector<std::uint8_t> result;
        krpc::append_varint(argument, hybrid_frame_id);
        if (!configuration_operations_.invoke(
                "SpaceCenter", "ReferenceFrame_Remove", {argument}, result)) {
            std::printf("Failed to remove surface velocity hybrid frame\n");
        }
    }
    publish_empty_resource_catalog(
        session.resource_catalog, configuration_operations_);
}

bool PicoStreamUpdateHooks::configure_vessel(
    VesselSession& session,
    std::uint64_t vessel_id,
    StreamOperations& operations,
    VesselStreamManager& manager) {
    return kcan::configure_vessel(
        session, vessel_id, operations, manager,
        configuration_operations_);
}

void PicoStreamUpdateHooks::invalidate_feature(
    FeatureKind feature, VesselSession& session,
    StreamOperations& operations) {
    switch (feature) {
    case FeatureKind::FlightAltitude:
        can_clear_flight_value(CanFlightValue::Altitude); break;
    case FeatureKind::FlightSpeed:
        can_clear_flight_value(CanFlightValue::Speed); break;
    case FeatureKind::FlightVerticalSpeed:
        can_clear_flight_value(CanFlightValue::VerticalSpeed); break;
    case FeatureKind::ControlStage:
        can_clear_flight_value(CanFlightValue::Stage); break;
    case FeatureKind::ManeuverDeltaV:
        can_clear_flight_value(CanFlightValue::ManeuverDeltaV); break;
    case FeatureKind::NavballSAS:
        can_clear_navball_status(NavballStatusField::Sas); break;
    case FeatureKind::NavballRCS:
        can_clear_navball_status(NavballStatusField::Rcs); break;
    case FeatureKind::NavballStatusTargetVessel:
        session.status_target_vessel_valid = false;
        can_clear_navball_status(NavballStatusField::Target); break;
    case FeatureKind::NavballStatusTargetBody:
        session.status_target_body_valid = false;
        can_clear_navball_status(NavballStatusField::Target); break;
    case FeatureKind::NavballStatusTargetDockingPort:
        session.status_target_port_valid = false;
        can_clear_navball_status(NavballStatusField::Target); break;
    case FeatureKind::NavballProgradeDirection:
        can_clear_navball_direction(kNavballProgradeSignalId); break;
    case FeatureKind::NavballRetrogradeDirection:
        can_clear_navball_direction(kNavballRetrogradeSignalId); break;
    case FeatureKind::NavballTargetDirection:
        can_clear_navball_direction(kNavballTargetSignalId);
        can_clear_navball_direction(kNavballAntiTargetSignalId); break;
    case FeatureKind::NavballManeuverDirection:
        can_clear_navball_direction(kNavballManeuverSignalId); break;
#ifdef KCAN_FEATURE_READOUT
    case FeatureKind::ReadoutGroundAltitude:
        can_clear_readout_value(ReadoutValue::GroundAltitude); break;
    case FeatureKind::ReadoutOrbitalSpeed:
        can_clear_readout_value(ReadoutValue::OrbitalSpeed); break;
    case FeatureKind::ReadoutSurfaceSpeed:
        can_clear_readout_value(ReadoutValue::SurfaceSpeed); break;
    case FeatureKind::ReadoutMissionTime:
        can_clear_readout_value(ReadoutValue::MissionTime); break;
    case FeatureKind::ReadoutApoapsis:
        can_clear_readout_value(ReadoutValue::Apoapsis); break;
    case FeatureKind::ReadoutPeriapsis:
        can_clear_readout_value(ReadoutValue::Periapsis); break;
    case FeatureKind::ReadoutTargetSpeed:
        can_clear_readout_value(ReadoutValue::TargetSpeed); break;
    case FeatureKind::ReadoutManeuverTime:
        can_clear_readout_value(ReadoutValue::ManeuverTime); break;
    case FeatureKind::ReadoutSeaLevelAltitude:
        can_clear_readout_value(ReadoutValue::SeaLevelAltitude); break;
    case FeatureKind::ReadoutTargetDistance:
        can_clear_readout_value(ReadoutValue::TargetDistance); break;
    case FeatureKind::ReadoutTargetVessel:
    case FeatureKind::ReadoutTargetBody:
    case FeatureKind::ReadoutTargetDockingPort:
        features::ReadoutTelemetryFeature::clear_target(session, operations);
        break;
#endif
    default: break;
    }
}

}  // namespace app
}  // namespace kcan
