/*
 * KCAN Controller Pico stream update hooks implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/pico_stream_update_hooks.h"

#include "can_controller.h"
#include "session/vessel_stream_configurator.h"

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
    if (!session.remove_vessel_streams(operations)) {
        std::printf("Failed to remove one or more vessel streams\n");
    }
    can_clear_flight_state();
    can_set_navball_status({false, false, false});
    can_set_flight_vertical_speed(0);
    can_set_maneuver_delta_v_cm_per_s(0);
    can_set_current_stage(0);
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

}  // namespace app
}  // namespace kcan
