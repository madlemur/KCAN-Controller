/*
 * KCAN Controller CAN interface and Core 1 transport.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "can_controller.h"
#include "status_display.h"

#include <cstdio>

#include "kcan/protocol.h"
#include "mcp2515/mcp2515.h"
#include "pico/critical_section.h"
#include "pico/stdlib.h"
#include "pico/util/queue.h"

#include <atomic>
#include <iterator>

namespace {

constexpr uint PIN_MISO = 16;
constexpr uint PIN_SCK = 18;
constexpr uint PIN_MOSI = 19;
constexpr uint PIN_CS = 20;

bool flight_scene_active = false;
enum class CanMessageType : std::uint8_t {
    SceneChange,
    ResourceCatalog,
    ResourceName,
    ResourceValue,
};

struct CanMessage {
    CanMessageType type;
    union Payload {
        kcan::Scene scene;
        kcan::ResourceCatalogBegin resource_catalog;
        kcan::ResourceNameFragment resource_name;
        kcan::ResourceValue resource_value;
    } payload;
};

queue_t can_message_queue;
queue_t control_event_queue;
critical_section_t joystick_mailbox_lock;
struct JoystickMailboxSlot {
    kcan::JoystickEvent event;
    bool pending;
};
JoystickMailboxSlot joystick_mailbox[2] = {};
std::atomic<bool> can_message_queue_ready{false};
std::atomic<std::uint32_t> flight_altitude_cm{0};
std::atomic<std::uint32_t> flight_speed_cm_per_s{0};
std::atomic<std::uint8_t> navball_status_flags{0};
std::atomic<std::int32_t> flight_vertical_speed_cm_per_s{0};
std::atomic<std::uint32_t> maneuver_delta_v_cm_per_s{0};
std::atomic<std::uint8_t> current_stage{0};
std::atomic<std::uint32_t> can_rx_frames{0};
std::atomic<std::uint32_t> can_tx_frames{0};

[[noreturn]] void stop_on_can_error(const char* message) {
    std::printf("%s\n", message);
    status_display_set_can_status("ERROR");
    while (true) {
        sleep_ms(1000);
    }
}

bool enqueue_message(const CanMessage& message) {
    return can_message_queue_ready.load(std::memory_order_acquire) &&
           queue_try_add(&can_message_queue, &message);
}

void set_flight_scene_active(bool active) {
    flight_scene_active = active;
    if (!active) {
        critical_section_enter_blocking(&joystick_mailbox_lock);
        joystick_mailbox[0].pending = false;
        joystick_mailbox[1].pending = false;
        critical_section_exit(&joystick_mailbox_lock);
    }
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
        std::printf("%s\n", error_message);
    } else {
        can_tx_frames.fetch_add(1, std::memory_order_relaxed);
    }
}

}  // namespace

void can_controller_init() {
    can_message_queue_ready.store(false, std::memory_order_release);
    queue_init(&can_message_queue, sizeof(CanMessage), 32);
    queue_init(&control_event_queue, sizeof(CanControlEvent), 32);
    critical_section_init(&joystick_mailbox_lock);
    joystick_mailbox[0] = {};
    joystick_mailbox[1] = {};
    can_message_queue_ready.store(true, std::memory_order_release);
}

bool can_receive_control_event(CanControlEvent& event) {
    return queue_try_remove(&control_event_queue, &event);
}

bool can_receive_joystick_event(kcan::JoystickEvent& event) {
    critical_section_enter_blocking(&joystick_mailbox_lock);
    for (JoystickMailboxSlot& slot : joystick_mailbox) {
        if (slot.pending) {
            event = slot.event;
            slot.pending = false;
            critical_section_exit(&joystick_mailbox_lock);
            return true;
        }
    }
    critical_section_exit(&joystick_mailbox_lock);
    return false;
}

bool can_publish_scene_change(kcan::Scene scene) {
    CanMessage message{};
    message.type = CanMessageType::SceneChange;
    message.payload.scene = scene;
    return enqueue_message(message);
}

bool can_publish_resource_catalog(
    const kcan::ResourceCatalogBegin& catalog) {
    CanMessage message{};
    message.type = CanMessageType::ResourceCatalog;
    message.payload.resource_catalog = catalog;
    return enqueue_message(message);
}

bool can_publish_resource_name(
    const kcan::ResourceNameFragment& fragment) {
    CanMessage message{};
    message.type = CanMessageType::ResourceName;
    message.payload.resource_name = fragment;
    return enqueue_message(message);
}

bool can_publish_resource_value(const kcan::ResourceValue& value) {
    CanMessage message{};
    message.type = CanMessageType::ResourceValue;
    message.payload.resource_value = value;
    return enqueue_message(message);
}

void can_set_flight_altitude(std::uint32_t altitude_cm) {
    flight_altitude_cm.store(altitude_cm, std::memory_order_release);
}

void can_set_flight_speed(std::uint32_t speed_cm_per_s) {
    flight_speed_cm_per_s.store(speed_cm_per_s,
                                std::memory_order_release);
}

void can_set_navball_status(const kcan::NavballStatus& status) {
    const std::uint8_t flags = static_cast<std::uint8_t>(
        (status.sas_active ? 1U : 0U) |
        (status.rcs_active ? 2U : 0U) |
        (status.has_target ? 4U : 0U));
    navball_status_flags.store(flags, std::memory_order_release);
}

void can_set_flight_vertical_speed(std::int32_t speed_cm_per_s) {
    flight_vertical_speed_cm_per_s.store(speed_cm_per_s,
                                         std::memory_order_release);
}

void can_set_maneuver_delta_v_cm_per_s(std::uint32_t delta_v_cm_per_s) {
    maneuver_delta_v_cm_per_s.store(delta_v_cm_per_s,
                                    std::memory_order_release);
}

void can_set_current_stage(std::uint8_t stage) {
    current_stage.store(stage, std::memory_order_release);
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
    std::uint32_t last_unsupported_log_ms = 0;

    while (true) {
        CanMessage message{};
        while (queue_try_remove(&can_message_queue, &message)) {
            kcan::Frame frame = {};
            bool encoded = false;
            switch (message.type) {
                case CanMessageType::SceneChange:
                    set_flight_scene_active(
                        kcan::is_flight_scene(message.payload.scene));
                    encoded = kcan::encode_scene_change(
                        {message.payload.scene}, frame);
                    break;
                case CanMessageType::ResourceCatalog:
                    encoded = kcan::encode_resource_catalog_begin(
                        message.payload.resource_catalog, frame);
                    break;
                case CanMessageType::ResourceName:
                    encoded = kcan::encode_resource_name_fragment(
                        message.payload.resource_name, frame);
                    break;
                case CanMessageType::ResourceValue:
                    encoded = kcan::encode_resource_value(
                        message.payload.resource_value, frame);
                    break;
            }
            if (!encoded) {
                std::printf("Rejected invalid message from Core 0\n");
                continue;
            }
            transmit_protocol_frame(
                can0, frame, "Failed to send queued CAN frame");
        }

        const std::uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        if (flight_scene_active && now_ms - last_telemetry_ms >= 250) {
            last_telemetry_ms = now_ms;
            kcan::Frame protocol_tx = {};
            const kcan::Telemetry telemetry = {
                flight_altitude_cm.load(std::memory_order_acquire),
                flight_speed_cm_per_s.load(std::memory_order_acquire),
            };
            if (!kcan::encode_telemetry(telemetry, protocol_tx)) {
                stop_on_can_error("Failed to encode CAN telemetry");
            }

            transmit_protocol_frame(can0, protocol_tx,
                                    "Failed to send CAN telemetry");

            const std::uint8_t flags =
                navball_status_flags.load(std::memory_order_acquire);
            const kcan::NavballStatus status = {
                (flags & 1U) != 0,
                (flags & 2U) != 0,
                (flags & 4U) != 0,
            };
            if (!kcan::encode_navball_status(status, protocol_tx)) {
                stop_on_can_error("Failed to encode navball status");
            }
            transmit_protocol_frame(can0, protocol_tx,
                                    "Failed to send navball status");

            const kcan::NavballFlightReadout flight_readout = {
                flight_altitude_cm.load(std::memory_order_acquire),
                flight_vertical_speed_cm_per_s.load(
                    std::memory_order_acquire),
            };
            if (!kcan::encode_navball_flight_readout(flight_readout,
                                                     protocol_tx)) {
                stop_on_can_error("Failed to encode navball flight readout");
            }
            transmit_protocol_frame(can0, protocol_tx,
                                    "Failed to send navball flight readout");

            const kcan::NavballManeuverDeltaV delta_v = {
                static_cast<float>(maneuver_delta_v_cm_per_s.load(
                                       std::memory_order_acquire)) /
                    100.0f,
            };
            if (!kcan::encode_navball_maneuver_delta_v(delta_v,
                                                       protocol_tx)) {
                stop_on_can_error("Failed to encode maneuver delta-v");
            }
            transmit_protocol_frame(can0, protocol_tx,
                                    "Failed to send maneuver delta-v");

            const kcan::NavballStage stage = {
                current_stage.load(std::memory_order_acquire),
            };
            if (!kcan::encode_navball_stage(stage, protocol_tx)) {
                stop_on_can_error("Failed to encode current stage");
            }
            transmit_protocol_frame(can0, protocol_tx,
                                    "Failed to send current stage");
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

            kcan::SceneChange scene_change = {};
            if ((rx_frame.can_id & CAN_EFF_FLAG) &&
                kcan::decode_scene_change(protocol_rx, scene_change)) {
                set_flight_scene_active(
                    kcan::is_flight_scene(scene_change.scene));
                std::printf("Scene changed: %u, flight active: %s\n",
                            static_cast<unsigned>(scene_change.scene),
                            flight_scene_active ? "yes" : "no");
                continue;
            }

            CanControlEvent control_event{};
            if ((rx_frame.can_id & CAN_EFF_FLAG) &&
                kcan::decode_button_event(protocol_rx,
                                          control_event.payload.button)) {
                control_event.type = CanControlEventType::Button;
                if (flight_scene_active) {
                    if (!queue_try_add(&control_event_queue,
                                       &control_event)) {
                        std::printf("CAN control event queue is full\n");
                    }
                } else {
                    std::printf("Ignoring vessel control outside Flight\n");
                }
                continue;
            }
            if ((rx_frame.can_id & CAN_EFF_FLAG) &&
                kcan::decode_action_group_event(
                    protocol_rx, control_event.payload.action_group)) {
                control_event.type = CanControlEventType::ActionGroup;
                if (flight_scene_active) {
                    if (!queue_try_add(&control_event_queue,
                                       &control_event)) {
                        std::printf("CAN control event queue is full\n");
                    }
                } else {
                    std::printf("Ignoring action group outside Flight\n");
                }
                continue;
            }
            kcan::JoystickEvent joystick_event{};
            if ((rx_frame.can_id & CAN_EFF_FLAG) &&
                kcan::decode_joystick_event(protocol_rx, joystick_event)) {
                if (flight_scene_active) {
                    const std::size_t index =
                        static_cast<std::size_t>(joystick_event.joystick);
                    if (index >= std::size(joystick_mailbox)) {
                        std::printf("Received joystick event with invalid index\n");
                        continue;
                    }
                    critical_section_enter_blocking(
                        &joystick_mailbox_lock);
                    joystick_mailbox[index].event = joystick_event;
                    joystick_mailbox[index].pending = true;
                    critical_section_exit(&joystick_mailbox_lock);
                } else {
                    std::printf("Ignoring joystick input outside Flight\n");
                }
                continue;
            }

            kcan::Telemetry received_telemetry = {};
            if (flight_scene_active &&
                (rx_frame.can_id & CAN_EFF_FLAG) &&
                kcan::decode_telemetry(protocol_rx, received_telemetry)) {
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
