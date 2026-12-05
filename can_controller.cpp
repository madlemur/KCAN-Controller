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
#include "can/periodic_signals.h"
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

constexpr std::uint32_t kStatusPeriodMs = 1000;
constexpr std::uint32_t kRebroadcastPeriodMs = 30000;
constexpr std::uint32_t kSnapshotSettleMs = 50;
constexpr std::uint32_t kSnapshotReplyGapMs = 250;
constexpr std::uint32_t kUnsupportedLogPeriodMs = 1000;

constexpr std::uint32_t group_bit(kcan::SnapshotGroup group) {
    return 1U << (static_cast<std::uint32_t>(group) - 1U);
}

kcan::ControllerStatus current_controller_status() {
    const bool wifi_connected =
        controller_wifi_connected.load(std::memory_order_acquire);
    const bool krpc_connected =
        controller_krpc_connected.load(std::memory_order_acquire);
    return {
        wifi_connected,
        krpc_connected,
        wifi_connected && krpc_connected && event_hub.scene_known(),
    };
}

// The Core 1 loop, one step per responsibility. Each pass of run() drains
// frames queued by Core 0, sends the periodic and requested frames, then
// handles frames received from the bus.
class CoreLoop {
public:
    explicit CoreLoop(MCP2515& can) : can_(can) {}

    [[noreturn]] void run() {
        while (true) {
            drain_tx_queue();
            const std::uint32_t now_ms = current_time_ms();
            send_controller_status(now_ms);
            send_periodic_signals(now_ms);
            queue_rebroadcast(now_ms);
            send_snapshot_replies(now_ms);
            receive_frames(now_ms);
            sleep_ms(1);
        }
    }

private:
    void send(const kcan::Frame& frame, const char* error_message) {
        transmit_protocol_frame(can_, frame, error_message);
    }

    void send_or_stop(bool encoded, const kcan::Frame& frame,
                      const char* encode_error, const char* send_error) {
        if (!encoded) {
            stop_on_can_error(encode_error);
        }
        send(frame, send_error);
    }

    void drain_tx_queue() {
        kcan::QueuedTx message{};
        while (queue_try_remove(&can_message_queue, &message)) {
            kcan::Frame frame = {};
            if (message.type == kcan::QueuedTxType::SceneChange) {
                if (!controller_wifi_connected.load(std::memory_order_acquire) ||
                    !controller_krpc_connected.load(std::memory_order_acquire)) {
                    continue;
                }
                event_hub.set_scene(message.payload.scene);
                if (!kcan::is_flight_scene(message.payload.scene)) {
                    flight_state.clear();
                }
            }
            if (!kcan::encode_queued_tx(message, frame)) {
                std::printf("Rejected invalid message from Core 0\n");
                continue;
            }
            send(frame, "Failed to send queued CAN frame");
        }
    }

    void send_controller_status(std::uint32_t now_ms) {
        if (now_ms - last_status_ms_ < kStatusPeriodMs) {
            return;
        }
        last_status_ms_ = now_ms;
        kcan::Frame frame = {};
        send_or_stop(
            kcan::encode_controller_status(current_controller_status(), frame),
            frame, "Failed to encode controller status",
            "Failed to send controller status");
    }

    void send_periodic_signals(std::uint32_t now_ms) {
        if (!event_hub.scene_active() ||
            !controller_wifi_connected.load(std::memory_order_acquire) ||
            !controller_krpc_connected.load(std::memory_order_acquire) ||
            !signal_sender_.any_due(now_ms)) {
            return;
        }
        const bool encoded = signal_sender_.send_due(
            flight_state.load(now_ms), now_ms,
            [this](const kcan::Frame& frame, const char* error_message) {
                send(frame, error_message);
            });
        if (!encoded) {
            stop_on_can_error("Failed to encode periodic signal");
        }
    }

    // Safety net for modules that missed an event-driven broadcast and
    // cannot ask: replay scene state and the resource catalog slowly.
    void queue_rebroadcast(std::uint32_t now_ms) {
        if (now_ms - last_rebroadcast_ms_ < kRebroadcastPeriodMs) {
            return;
        }
        last_rebroadcast_ms_ = now_ms;
        pending_groups_ |= group_bit(kcan::SnapshotGroup::Scene) |
                           group_bit(kcan::SnapshotGroup::Resources);
    }

    void send_snapshot_replies(std::uint32_t now_ms) {
        if (pending_groups_ == 0 ||
            now_ms - last_snapshot_request_ms_ < kSnapshotSettleMs ||
            now_ms - last_snapshot_reply_ms_ < kSnapshotReplyGapMs) {
            return;
        }
        last_snapshot_reply_ms_ = now_ms;
        const std::uint32_t groups = pending_groups_;
        pending_groups_ = 0;

        if ((groups & group_bit(kcan::SnapshotGroup::Scene)) != 0) {
            kcan::Frame frame = {};
            const kcan::ControllerStatus status = current_controller_status();
            kcan::Scene scene;
            if (status.scene_known && event_hub.scene(scene)) {
                send_or_stop(
                    kcan::encode_scene_change({scene}, frame), frame,
                    "Failed to encode snapshot scene",
                    "Failed to send snapshot scene");
            }
            send_or_stop(
                kcan::encode_controller_status(status, frame),
                frame, "Failed to encode snapshot status",
                "Failed to send snapshot status");
        }

        // Navball, Flight and Maneuver replies come from the signal table;
        // values that are missing or expired are skipped.
        const kcan::FlightSnapshot snapshot = flight_state.load(now_ms);
        for (const kcan::SnapshotGroup group :
             {kcan::SnapshotGroup::Navball, kcan::SnapshotGroup::Flight,
              kcan::SnapshotGroup::Maneuver}) {
            if ((groups & group_bit(group)) == 0) {
                continue;
            }
            const bool encoded = kcan::PeriodicSignalSender::send_group(
                snapshot, group,
                [this](const kcan::Frame& frame, const char* error_message) {
                    send(frame, error_message);
                });
            if (!encoded) {
                stop_on_can_error("Failed to encode snapshot signal");
            }
        }

        if ((groups & group_bit(kcan::SnapshotGroup::Resources)) != 0) {
            event_hub.request_resource_snapshot();
        }
    }

    void receive_frames(std::uint32_t now_ms) {
        struct can_frame rx_frame{};
        while (can_.readMessage(&rx_frame) == MCP2515::ERROR_OK) {
            can_rx_frames.fetch_add(1, std::memory_order_relaxed);
            handle_received_frame(rx_frame, now_ms);
        }
    }

    void handle_received_frame(const struct can_frame& rx_frame,
                               std::uint32_t now_ms) {
        if (rx_frame.can_dlc > kcan::kMaxPayloadBytes) {
            std::printf("Received CAN frame with invalid payload length\n");
            return;
        }
        if (!(rx_frame.can_id & CAN_EFF_FLAG)) {
            return;
        }

        kcan::Frame protocol_rx = {};
        protocol_rx.id = rx_frame.can_id & CAN_EFF_MASK;
        protocol_rx.length = rx_frame.can_dlc;
        for (std::uint8_t i = 0; i < protocol_rx.length; ++i) {
            protocol_rx.data[i] = rx_frame.data[i];
        }

        const kcan::RxDispatch dispatch = kcan::dispatch_rx(protocol_rx);
        switch (dispatch.kind) {
            case kcan::RxKind::SceneChange:
                handle_scene_change(dispatch.payload.scene_change.scene);
                break;
            case kcan::RxKind::SnapshotRequest:
                queue_snapshot_request(
                    dispatch.payload.snapshot_request.group, now_ms);
                break;
            case kcan::RxKind::Button: {
                kcan::ControlEvent event{};
                event.type = kcan::ControlEventType::Button;
                event.payload.button = dispatch.payload.button;
                publish_control(event, "vessel control");
                break;
            }
            case kcan::RxKind::ActionGroup: {
                kcan::ControlEvent event{};
                event.type = kcan::ControlEventType::ActionGroup;
                event.payload.action_group = dispatch.payload.action_group;
                publish_control(event, "action group");
                break;
            }
            case kcan::RxKind::Joystick:
                if (!event_hub.publish_joystick(dispatch.payload.joystick)) {
                    if (event_hub.scene_active()) {
                        std::printf(
                            "Received joystick event with invalid index\n");
                    } else {
                        std::printf("Ignoring joystick input outside Flight\n");
                    }
                }
                break;
            case kcan::RxKind::Telemetry:
                if (event_hub.scene_active()) {
                    std::printf(
                        "RX altitude: %lu cm, speed: %lu cm/s\n",
                        static_cast<unsigned long>(
                            dispatch.payload.telemetry.altitude_cm),
                        static_cast<unsigned long>(
                            dispatch.payload.telemetry.speed_cm_per_s));
                    break;
                }
                log_unsupported(now_ms);
                break;
            default:
                log_unsupported(now_ms);
                break;
        }
    }

    void handle_scene_change(kcan::Scene scene) {
        event_hub.set_scene(scene);
        if (!kcan::is_flight_scene(scene)) {
            flight_state.clear();
        }
        std::printf("Scene changed: %u, flight active: %s\n",
                    static_cast<unsigned>(scene),
                    event_hub.scene_active() ? "yes" : "no");
    }

    void queue_snapshot_request(kcan::SnapshotGroup group,
                                std::uint32_t now_ms) {
        const std::uint16_t value = static_cast<std::uint16_t>(group);
        if (!kcan::is_valid_snapshot_group(value)) {
            return;
        }
        pending_groups_ |= group_bit(group);
        last_snapshot_request_ms_ = now_ms;
    }

    void publish_control(const kcan::ControlEvent& event, const char* what) {
        if (!event_hub.scene_active()) {
            std::printf("Ignoring %s outside Flight\n", what);
        } else if (!event_hub.publish_control(event)) {
            std::printf("CAN control event queue is full\n");
        }
    }

    void log_unsupported(std::uint32_t now_ms) {
        if (now_ms - last_unsupported_log_ms_ >= kUnsupportedLogPeriodMs) {
            last_unsupported_log_ms_ = now_ms;
            std::printf("Received unsupported CAN frame\n");
        }
    }

    MCP2515& can_;
    kcan::PeriodicSignalSender signal_sender_;
    std::uint32_t pending_groups_ = 0;
    std::uint32_t last_status_ms_ = 0;
    std::uint32_t last_rebroadcast_ms_ = 0;
    std::uint32_t last_snapshot_reply_ms_ = 0;
    std::uint32_t last_snapshot_request_ms_ = 0;
    std::uint32_t last_unsupported_log_ms_ = 0;
};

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

bool can_set_readout_value(kcan::ReadoutValue value, double measurement) {
    return flight_state.set_readout(value, measurement, current_time_ms());
}

bool can_clear_readout_value(kcan::ReadoutValue value) {
    return flight_state.clear_readout(value);
}

void can_set_flight_value(CanFlightValue value, std::int64_t amount) {
    const std::uint32_t now_ms = current_time_ms();
    switch (value) {
    case CanFlightValue::Altitude:
        if (amount >= 0 && amount <= UINT32_MAX) {
            flight_state.set_altitude(
                static_cast<std::uint32_t>(amount), now_ms);
        }
        break;
    case CanFlightValue::Speed:
        if (amount >= 0 && amount <= UINT32_MAX) {
            flight_state.set_speed(
                static_cast<std::uint32_t>(amount), now_ms);
        }
        break;
    case CanFlightValue::VerticalSpeed:
        if (amount >= INT32_MIN && amount <= INT32_MAX) {
            flight_state.set_vertical_speed(
                static_cast<std::int32_t>(amount), now_ms);
        }
        break;
    case CanFlightValue::ManeuverDeltaV:
        if (amount >= 0 && amount <= UINT32_MAX) {
            flight_state.set_maneuver_delta_v(
                static_cast<std::uint32_t>(amount), now_ms);
        }
        break;
    case CanFlightValue::Stage:
        if (amount >= 0 && amount <= UINT8_MAX) {
            flight_state.set_stage(static_cast<std::uint8_t>(amount), now_ms);
        }
        break;
    }
}

void can_clear_flight_value(CanFlightValue value) {
    switch (value) {
    case CanFlightValue::Altitude: flight_state.clear_altitude(); break;
    case CanFlightValue::Speed: flight_state.clear_speed(); break;
    case CanFlightValue::VerticalSpeed: flight_state.clear_vertical_speed(); break;
    case CanFlightValue::ManeuverDeltaV: flight_state.clear_maneuver_delta_v(); break;
    case CanFlightValue::Stage: flight_state.clear_stage(); break;
    }
}

void can_set_navball_status(const kcan::NavballStatus& status,
                            kcan::NavballStatusField updated_field) {
    flight_state.set_navball_status(
        status, updated_field, current_time_ms());
}

void can_clear_navball_status(kcan::NavballStatusField field) {
    flight_state.clear_navball_status(field);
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

    CoreLoop(can0).run();
}
