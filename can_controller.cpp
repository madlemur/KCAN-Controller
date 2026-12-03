/*
 * KCAN Controller CAN interface and Core 1 transport.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "can_controller.h"
#include "status_display.h"

#include <cstdio>

#include "kcan/protocol.h"
#include "can/flight_state.h"
#include "can/can_tx.h"
#include "can/can_rx.h"
#include "can/can_event_hub.h"
#include "mcp2515/mcp2515.h"
#include "pico/stdlib.h"
#include "pico/util/queue.h"

#include <atomic>
#include <iterator>

namespace {

constexpr uint PIN_MISO = 16;
constexpr uint PIN_SCK = 18;
constexpr uint PIN_MOSI = 19;
constexpr uint PIN_CS = 20;

queue_t can_message_queue;
std::atomic<bool> can_message_queue_ready{false};
kcan::FlightState flight_state;
kcan::CanEventHub event_hub;
std::atomic<std::uint32_t> can_rx_frames{0};
std::atomic<std::uint32_t> can_tx_frames{0};
std::atomic<bool> controller_wifi_connected{false};
std::atomic<bool> controller_krpc_connected{false};

[[noreturn]] void stop_on_can_error(const char* message) {
    std::printf("%s\n", message);
    status_display_set_can_status("ERROR");
    while (true) {
        sleep_ms(1000);
    }
}

bool enqueue_message(const kcan::QueuedTx& message) {
    return can_message_queue_ready.load(std::memory_order_acquire) &&
           queue_try_add(&can_message_queue, &message);
}

std::uint32_t current_time_ms() {
    return to_ms_since_boot(get_absolute_time());
}

void transmit_protocol_frame(MCP2515& can,
                             const kcan::Frame& frame,
                             const char* error_message) {
    struct can_frame tx_frame{};
    tx_frame.can_id = CAN_EFF_FLAG | frame.id;
    tx_frame.can_dlc = frame.length;
    for (std::uint8_t i = 0; i < frame.length; ++i) {
        tx_frame.data[i] = frame.data[i];
    }
    if (can.sendMessage(&tx_frame) != MCP2515::ERROR_OK) {
        // A bus with no listeners fails every frame; log at most once per
        // second and report how many messages were suppressed.
        static constexpr std::uint32_t kLogIntervalMs = 1000;
        static std::uint32_t last_log_ms = 0;
        static bool logged_before = false;
        static std::uint32_t suppressed = 0;
        const std::uint32_t now = current_time_ms();
        if (!logged_before || now - last_log_ms >= kLogIntervalMs) {
            std::printf("%s (%lu similar suppressed)\n", error_message,
                        static_cast<unsigned long>(suppressed));
            logged_before = true;
            last_log_ms = now;
            suppressed = 0;
        } else {
            ++suppressed;
        }
    } else {
        can_tx_frames.fetch_add(1, std::memory_order_relaxed);
    }
}

void transmit_periodic_telemetry(MCP2515& can, std::uint32_t now_ms) {
#if defined(KCAN_FEATURE_FLIGHT_TELEMETRY) || \
    defined(KCAN_FEATURE_NAVBALL) || \
    defined(KCAN_FEATURE_MANEUVER_TELEMETRY)
    const kcan::FlightSnapshot snapshot = flight_state.load(now_ms);
    kcan::Frame frame = {};
#else
    (void)can;
    (void)now_ms;
#endif

#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
    if (snapshot.altitude_fresh && snapshot.speed_fresh) {
        const kcan::Telemetry telemetry = {
            snapshot.altitude_cm,
            snapshot.speed_cm_per_s,
        };
        if (!kcan::encode_telemetry(telemetry, frame)) {
            stop_on_can_error("Failed to encode CAN telemetry");
        }
        transmit_protocol_frame(can, frame, "Failed to send CAN telemetry");
    }
#endif

#ifdef KCAN_FEATURE_NAVBALL
    if (snapshot.navball_status_fresh) {
        const kcan::NavballStatus status = {
            (snapshot.navball_flags & 1U) != 0,
            (snapshot.navball_flags & 2U) != 0,
            (snapshot.navball_flags & 4U) != 0,
        };
        if (!kcan::encode_navball_status(status, frame)) {
            stop_on_can_error("Failed to encode navball status");
        }
        transmit_protocol_frame(can, frame, "Failed to send navball status");
    }

    for (std::size_t index = 0;
         index < kcan::kNavballMarkerCount; ++index) {
        if (!snapshot.navball_markers[index].available) {
            continue;
        }
        if (!kcan::encode_vector3(
                kcan::kNavballMarkerSignalIds[index],
                snapshot.navball_markers[index].direction, frame)) {
            stop_on_can_error("Failed to encode navball direction");
        }
        transmit_protocol_frame(
            can, frame, "Failed to send navball direction");
    }
#endif

#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
    if (snapshot.altitude_fresh && snapshot.vertical_speed_fresh) {
        const kcan::NavballFlightReadout flight_readout = {
            snapshot.altitude_cm,
            snapshot.vertical_speed_cm_per_s,
        };
        if (!kcan::encode_navball_flight_readout(flight_readout, frame)) {
            stop_on_can_error("Failed to encode navball flight readout");
        }
        transmit_protocol_frame(can, frame,
                                "Failed to send navball flight readout");
    }
#endif

#ifdef KCAN_FEATURE_MANEUVER_TELEMETRY
    if (snapshot.maneuver_delta_v_fresh) {
        const kcan::NavballManeuverDeltaV delta_v = {
            static_cast<float>(snapshot.maneuver_delta_v_cm_per_s) / 100.0f,
        };
        if (!kcan::encode_navball_maneuver_delta_v(delta_v, frame)) {
            stop_on_can_error("Failed to encode maneuver delta-v");
        }
        transmit_protocol_frame(can, frame,
                                "Failed to send maneuver delta-v");
    }

    if (snapshot.stage_fresh) {
        const kcan::NavballStage stage = {snapshot.stage};
        if (!kcan::encode_navball_stage(stage, frame)) {
            stop_on_can_error("Failed to encode current stage");
        }
        transmit_protocol_frame(can, frame, "Failed to send current stage");
    }
#endif
}

}  // namespace

void can_controller_init() {
    can_message_queue_ready.store(false, std::memory_order_release);
    controller_wifi_connected.store(false, std::memory_order_release);
    controller_krpc_connected.store(false, std::memory_order_release);
    queue_init(&can_message_queue, sizeof(kcan::QueuedTx), 32);
    can_message_queue_ready.store(true, std::memory_order_release);
}

bool can_receive_control_event(CanControlEvent& event) {
    kcan::ControlEvent hub_event = {};
    if (!event_hub.receive_control(hub_event)) {
        return false;
    }
    if (hub_event.type == kcan::ControlEventType::Button) {
        event.type = CanControlEventType::Button;
        event.payload.button = hub_event.payload.button;
    } else {
        event.type = CanControlEventType::ActionGroup;
        event.payload.action_group = hub_event.payload.action_group;
    }
    return true;
}

bool can_receive_joystick_event(kcan::JoystickEvent& event) {
    return event_hub.receive_joystick(event);
}

bool can_receive_resource_snapshot_request() {
    return event_hub.receive_resource_snapshot_request();
}

bool can_publish_scene_change(kcan::Scene scene) {
    kcan::QueuedTx message =
        kcan::QueuedTx::scene_change(scene);
    return enqueue_message(message);
}

bool can_publish_resource_catalog(
    const kcan::ResourceCatalogBegin& catalog) {
    kcan::QueuedTx message =
        kcan::QueuedTx::resource_catalog(catalog);
    return enqueue_message(message);
}

bool can_publish_resource_name(
    const kcan::ResourceNameFragment& fragment) {
    kcan::QueuedTx message =
        kcan::QueuedTx::resource_name(fragment);
    return enqueue_message(message);
}

bool can_publish_resource_value(const kcan::ResourceValue& value) {
    kcan::QueuedTx message =
        kcan::QueuedTx::resource_value(value);
    return enqueue_message(message);
}

void can_set_controller_status(bool wifi_connected, bool krpc_connected) {
    controller_wifi_connected.store(wifi_connected,
                                   std::memory_order_release);
    controller_krpc_connected.store(krpc_connected,
                                    std::memory_order_release);
    if (!wifi_connected || !krpc_connected) {
        flight_state.clear();
        event_hub.clear_scene_state();
        can_publish_resource_catalog(
            kcan::ResourceCatalogBegin{0, 0});
    }
}

void can_clear_flight_state() {
    flight_state.clear();
}

void can_set_flight_altitude(std::uint32_t altitude_cm) {
    flight_state.set_altitude(altitude_cm, current_time_ms());
}

void can_set_flight_speed(std::uint32_t speed_cm_per_s) {
    flight_state.set_speed(speed_cm_per_s, current_time_ms());
}

void can_set_navball_status(const kcan::NavballStatus& status,
                            kcan::NavballStatusField updated_field) {
    flight_state.set_navball_status(
        status, updated_field, current_time_ms());
}

bool can_set_navball_direction(
    std::uint16_t signal_id,
    const kcan::NormalizedVector3& direction) {
    return flight_state.set_navball_direction(
        signal_id, direction, current_time_ms());
}

bool can_clear_navball_direction(std::uint16_t signal_id) {
    return flight_state.clear_navball_direction(signal_id);
}

void can_set_flight_vertical_speed(std::int32_t speed_cm_per_s) {
    flight_state.set_vertical_speed(speed_cm_per_s, current_time_ms());
}

void can_set_maneuver_delta_v_cm_per_s(std::uint32_t delta_v_cm_per_s) {
    flight_state.set_maneuver_delta_v(
        delta_v_cm_per_s, current_time_ms());
}

void can_clear_maneuver_delta_v() {
    flight_state.clear_maneuver_delta_v();
}

void can_set_current_stage(std::uint8_t stage) {
    flight_state.set_stage(stage, current_time_ms());
}

void can_take_traffic_counts(std::uint32_t& rx_frames,
                             std::uint32_t& tx_frames) {
    rx_frames = can_rx_frames.exchange(0, std::memory_order_acq_rel);
    tx_frames = can_tx_frames.exchange(0, std::memory_order_acq_rel);
}

void can_core_task() {
    MCP2515 can0(spi0, PIN_CS, PIN_MOSI, PIN_MISO, PIN_SCK, 10000000);
    if (can0.reset() != MCP2515::ERROR_OK) {
        stop_on_can_error("Failed to reset CAN interface");
    }
    if (can0.setBitrate(CAN_1000KBPS, MCP_16MHZ) != MCP2515::ERROR_OK) {
        stop_on_can_error("Failed to set CAN bitrate");
    }
    if (can0.setNormalMode() != MCP2515::ERROR_OK) {
        stop_on_can_error("Failed to enter Normal mode");
    }
    std::printf("CAN interface initialized\n");
    status_display_set_can_status("READY");

    struct can_frame rx_frame{};
    std::uint32_t last_telemetry_ms = 0;
    std::uint32_t last_status_ms = 0;
    std::uint32_t last_rebroadcast_ms = 0;
    std::uint32_t pending_snapshot_groups = 0;
    std::uint32_t last_snapshot_reply_ms = 0;
    std::uint32_t last_snapshot_request_ms = 0;
    std::uint32_t last_unsupported_log_ms = 0;

    while (true) {
        kcan::QueuedTx message{};
        while (queue_try_remove(&can_message_queue, &message)) {
            kcan::Frame frame = {};
            if (message.type == kcan::QueuedTxType::SceneChange) {
                const bool flight_active =
                    kcan::is_flight_scene(message.payload.scene);
                event_hub.set_scene(message.payload.scene);
                if (!flight_active) {
                    flight_state.clear();
                }
            }
            const bool encoded =
                kcan::encode_queued_tx(message, frame);
            if (!encoded) {
                std::printf("Rejected invalid message from Core 0\n");
                continue;
            }
            transmit_protocol_frame(
                can0, frame, "Failed to send queued CAN frame");
        }

        const std::uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        if (now_ms - last_status_ms >= 1000) {
            last_status_ms = now_ms;
            const kcan::ControllerStatus status = {
                controller_wifi_connected.load(std::memory_order_acquire),
                controller_krpc_connected.load(std::memory_order_acquire),
                event_hub.scene_known(),
            };
            kcan::Frame status_frame = {};
            if (!kcan::encode_controller_status(status, status_frame)) {
                stop_on_can_error("Failed to encode controller status");
            }
            transmit_protocol_frame(
                can0, status_frame, "Failed to send controller status");
        }

        if (event_hub.scene_active() &&
            controller_wifi_connected.load(std::memory_order_acquire) &&
            controller_krpc_connected.load(std::memory_order_acquire) &&
            now_ms - last_telemetry_ms >= 250) {
            last_telemetry_ms = now_ms;
            transmit_periodic_telemetry(can0, now_ms);
        }

        // Safety net for modules that missed an event-driven broadcast and
        // cannot ask: replay scene state and the resource catalog slowly.
        constexpr std::uint32_t kRebroadcastIntervalMs = 30000;
        if (now_ms - last_rebroadcast_ms >= kRebroadcastIntervalMs) {
            last_rebroadcast_ms = now_ms;
            pending_snapshot_groups |= (1U << 0) | (1U << 4);
        }

        if (pending_snapshot_groups != 0 &&
            now_ms - last_snapshot_request_ms >= 50 &&
            now_ms - last_snapshot_reply_ms >= 250) {
            last_snapshot_reply_ms = now_ms;
            kcan::Frame frame = {};
            const std::uint32_t groups = pending_snapshot_groups;
            pending_snapshot_groups = 0;

            if ((groups & (1U << 0)) != 0) {
                const kcan::Scene scene = event_hub.scene();
                if (!kcan::encode_scene_change({scene}, frame)) {
                    stop_on_can_error("Failed to encode snapshot scene");
                }
                transmit_protocol_frame(
                    can0, frame, "Failed to send snapshot scene");

                const kcan::ControllerStatus status = {
                    controller_wifi_connected.load(std::memory_order_acquire),
                    controller_krpc_connected.load(std::memory_order_acquire),
                    event_hub.scene_known(),
                };
                if (!kcan::encode_controller_status(status, frame)) {
                    stop_on_can_error("Failed to encode snapshot status");
                }
                transmit_protocol_frame(
                    can0, frame, "Failed to send snapshot status");
            }
#ifdef KCAN_FEATURE_NAVBALL
            if ((groups & (1U << 1)) != 0) {
                const kcan::FlightSnapshot snapshot =
                    flight_state.load(now_ms);
                const kcan::NavballStatus navball_status = {
                    (snapshot.navball_flags & 1U) != 0,
                    (snapshot.navball_flags & 2U) != 0,
                    (snapshot.navball_flags & 4U) != 0,
                };
                if (snapshot.navball_status_fresh) {
                    if (!kcan::encode_navball_status(navball_status, frame)) {
                        stop_on_can_error("Failed to encode snapshot navball");
                    }
                    transmit_protocol_frame(
                        can0, frame, "Failed to send snapshot navball");
                }
                for (std::size_t index = 0;
                     index < kcan::kNavballMarkerCount; ++index) {
                    if (!snapshot.navball_markers[index].available) {
                        continue;
                    }
                    if (!kcan::encode_vector3(
                            kcan::kNavballMarkerSignalIds[index],
                            snapshot.navball_markers[index].direction,
                            frame)) {
                        stop_on_can_error(
                            "Failed to encode snapshot navball direction");
                    }
                    transmit_protocol_frame(
                        can0, frame,
                        "Failed to send snapshot navball direction");
                }
            }
#endif
            if ((groups & (1U << 2)) != 0 &&
                event_hub.scene_active()) {
                transmit_periodic_telemetry(can0, now_ms);
            }
#ifdef KCAN_FEATURE_MANEUVER_TELEMETRY
            if ((groups & (1U << 3)) != 0 &&
                event_hub.scene_active()) {
                const kcan::FlightSnapshot snapshot =
                    flight_state.load(now_ms);
                if (snapshot.maneuver_delta_v_fresh) {
                    kcan::NavballManeuverDeltaV maneuver = {
                        static_cast<float>(
                            snapshot.maneuver_delta_v_cm_per_s) / 100.0f,
                    };
                    if (kcan::encode_navball_maneuver_delta_v(
                            maneuver, frame)) {
                        transmit_protocol_frame(
                            can0, frame, "Failed to send snapshot maneuver");
                    }
                }
                if (snapshot.stage_fresh) {
                    kcan::NavballStage stage = {snapshot.stage};
                    if (kcan::encode_navball_stage(stage, frame)) {
                        transmit_protocol_frame(
                            can0, frame, "Failed to send snapshot stage");
                    }
                }
            }
#endif
            if ((groups & (1U << 4)) != 0) {
                event_hub.request_resource_snapshot();
            }
        }

        while (can0.readMessage(&rx_frame) == MCP2515::ERROR_OK) {
            can_rx_frames.fetch_add(1, std::memory_order_relaxed);
            if (rx_frame.can_dlc > kcan::kMaxPayloadBytes) {
                std::printf("Received CAN frame with invalid payload length\n");
                continue;
            }

            kcan::Frame protocol_rx = {};
            protocol_rx.id = rx_frame.can_id & CAN_EFF_MASK;
            protocol_rx.length = rx_frame.can_dlc;
            for (std::uint8_t i = 0; i < protocol_rx.length; ++i) {
                protocol_rx.data[i] = rx_frame.data[i];
            }

            if (!(rx_frame.can_id & CAN_EFF_FLAG)) {
                continue;
            }

            const kcan::RxDispatch dispatch =
                kcan::dispatch_rx(protocol_rx);
            if (dispatch.kind == kcan::RxKind::SceneChange) {
                const bool flight_active = kcan::is_flight_scene(
                    dispatch.payload.scene_change.scene);
                event_hub.set_scene(dispatch.payload.scene_change.scene);
                if (!flight_active) {
                    flight_state.clear();
                }
                std::printf("Scene changed: %u, flight active: %s\n",
                            static_cast<unsigned>(
                                dispatch.payload.scene_change.scene),
                            event_hub.scene_active() ? "yes" : "no");
                continue;
            }
            if (dispatch.kind == kcan::RxKind::SnapshotRequest) {
                const kcan::SnapshotGroup group =
                    dispatch.payload.snapshot_request.group;
                const std::uint32_t group_index =
                    static_cast<std::uint32_t>(group) - 1U;
                if (group_index < 5U) {
                    pending_snapshot_groups |=
                        1U << group_index;
                    last_snapshot_request_ms = now_ms;
                }
                continue;
            }
            if (dispatch.kind == kcan::RxKind::Button) {
                kcan::ControlEvent control_event{};
                control_event.type = kcan::ControlEventType::Button;
                control_event.payload.button =
                    dispatch.payload.button;
                if (event_hub.scene_active()) {
                    if (!event_hub.publish_control(control_event)) {
                        std::printf("CAN control event queue is full\n");
                    }
                } else {
                    std::printf("Ignoring vessel control outside Flight\n");
                }
                continue;
            }
            if (dispatch.kind == kcan::RxKind::ActionGroup) {
                kcan::ControlEvent control_event{};
                control_event.type = kcan::ControlEventType::ActionGroup;
                control_event.payload.action_group =
                    dispatch.payload.action_group;
                if (event_hub.scene_active()) {
                    if (!event_hub.publish_control(control_event)) {
                        std::printf("CAN control event queue is full\n");
                    }
                } else {
                    std::printf("Ignoring action group outside Flight\n");
                }
                continue;
            }
            if (dispatch.kind == kcan::RxKind::Joystick) {
                const kcan::JoystickEvent& joystick_event =
                    dispatch.payload.joystick;
                if (!event_hub.publish_joystick(joystick_event)) {
                    if (!event_hub.scene_active()) {
                        std::printf("Ignoring joystick input outside Flight\n");
                    } else {
                        std::printf("Received joystick event with invalid index\n");
                    }
                }
                if (!event_hub.scene_active()) {
                    std::printf("Ignoring joystick input outside Flight\n");
                }
                continue;
            }

            if (dispatch.kind == kcan::RxKind::Telemetry &&
                event_hub.scene_active()) {
                const kcan::Telemetry& received_telemetry =
                    dispatch.payload.telemetry;
                std::printf("RX altitude: %lu cm, speed: %lu cm/s\n",
                            static_cast<unsigned long>(
                                received_telemetry.altitude_cm),
                            static_cast<unsigned long>(
                                received_telemetry.speed_cm_per_s));
            } else {
                const std::uint32_t now_ms =
                    to_ms_since_boot(get_absolute_time());
                if (now_ms - last_unsupported_log_ms >= 1000) {
                    last_unsupported_log_ms = now_ms;
                    std::printf("Received unsupported CAN frame\n");
                }
            }
        }

        sleep_ms(1);
    }
}
