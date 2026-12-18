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
#include "can/heartbeat_schedule.h"
#include "can/snapshot_schedule.h"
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

/// Logs a fatal CAN error, updates the display, and sleeps forever.
[[noreturn]] void stop_on_can_error(const char* message) {
    std::printf("%s\n", message);
    status_display_set_can_status("ERROR");
    while (true) {
        sleep_ms(1000);
    }
}

/// Attempts to enqueue a message without blocking; fails if not ready or full.
bool enqueue_message(const kcan::QueuedTx& message) {
    return can_message_queue_ready.load(std::memory_order_acquire) &&
           queue_try_add(&can_message_queue, &message);
}

/// Returns the wrapping millisecond counter since boot.
std::uint32_t current_time_ms() {
    return to_ms_since_boot(get_absolute_time());
}

/// Sends an extended CAN frame and counts successful sends.
/// Failed sends are dropped and logged at most once per second across calls.
bool transmit_protocol_frame(MCP2515& can,
                             const kcan::Frame& frame,
                             const char* error_message) {
    struct can_frame tx_frame{};
    tx_frame.can_id = CAN_EFF_FLAG | frame.id;
    tx_frame.can_dlc = frame.length;
    for (std::uint8_t i = 0; i < frame.length; ++i) {
        tx_frame.data[i] = frame.data[i];
    }
    kcan::Identifier identifier{};
    const bool heartbeat = kcan::decode_identifier(frame.id, identifier) &&
        identifier.type == kcan::MessageType::Telemetry &&
        identifier.signal_id == kcan::kSceneStatusSignalId;
    const int slot = kcan::select_mcp2515_tx_buffer(can.getStatus(), heartbeat);
    const MCP2515::ERROR send_result = slot < 0
        ? MCP2515::ERROR_ALLTXBUSY
        : can.sendMessage(static_cast<MCP2515::TXBn>(slot), &tx_frame);
    if (send_result != MCP2515::ERROR_OK) {
        const std::uint8_t flags = can.getErrorFlags();
        const std::uint8_t tx_errors = can.errorCountTX();
        if ((flags & MCP2515::EFLG_TXBO) != 0 || tx_errors >= 128) {
            static std::uint32_t last_recovery_ms = 0;
            const std::uint32_t now_ms = current_time_ms();
            if (now_ms - last_recovery_ms >= 1000) {
                last_recovery_ms = now_ms;
                std::printf("Recovering MCP2515 after CAN TX error\n");
                if (can.reset() == MCP2515::ERROR_OK &&
                    can.setBitrate(CAN_1000KBPS, MCP_16MHZ) == MCP2515::ERROR_OK &&
                    can.setNormalMode() == MCP2515::ERROR_OK) {
                    std::printf("CAN interface recovered\n");
                } else {
                    std::printf("CAN interface recovery failed\n");
                }
            }
        }
        // A bus with no listeners fails every frame; log at most once per
        // second and report how many messages were suppressed.
        static constexpr std::uint32_t kLogIntervalMs = 1000;
        static std::uint32_t last_log_ms = 0;
        static bool logged_before = false;
        static std::uint32_t suppressed = 0;
        const std::uint32_t now = current_time_ms();
        if (!logged_before || now - last_log_ms >= kLogIntervalMs) {
            std::printf("%s (MCP=%u flags=0x%02x tx=%u rx=%u, %lu similar suppressed)\n",
                        error_message, static_cast<unsigned>(send_result),
                        static_cast<unsigned>(flags), static_cast<unsigned>(tx_errors),
                        static_cast<unsigned>(can.errorCountRX()),
                        static_cast<unsigned long>(suppressed));
            logged_before = true;
            last_log_ms = now;
            suppressed = 0;
        } else {
            ++suppressed;
        }
        return false;
    } else {
        can_tx_frames.fetch_add(1, std::memory_order_relaxed);
        // The MCP2515 has only three transmit buffers. Pacing queued frames
        // lets the current CAN arbitration/transmission finish instead of
        // filling all buffers and silently dropping burst telemetry.
        sleep_ms(1);
        return true;
    }
}

constexpr std::uint32_t kUnsupportedLogPeriodMs = 1000;

/// Returns the known scene only when both network links are connected.
kcan::Scene current_scene() {
    kcan::Scene scene = kcan::Scene::Unknown;
    if (!controller_wifi_connected.load(std::memory_order_acquire) ||
        !controller_krpc_connected.load(std::memory_order_acquire) ||
        !event_hub.scene(scene)) {
        return kcan::Scene::Unknown;
    }
    return scene;
}

// The Core 1 loop, one step per responsibility. Each pass of run() drains
// frames queued by Core 0, sends the periodic and requested frames, then
// handles frames received from the bus.
class CoreLoop {
public:
    /// Borrows an initialized MCP2515 for the lifetime of the loop.
    explicit CoreLoop(MCP2515& can) : can_(can) {}

    /// Continuously drains output, sends telemetry, handles requests and input.
    [[noreturn]] void run() {
        while (true) {
            const std::uint32_t now_ms = current_time_ms();
            send_scene_status(now_ms);
            service_can_health(now_ms);
            drain_tx_queue();
            send_periodic_signals(now_ms);
            snapshot_schedule_.queue_rebroadcast(now_ms);
            send_snapshot_replies(now_ms);
            receive_frames(now_ms);
            sleep_ms(1);
        }
    }

private:
    /// Attempts CAN transmission; failures are logged and the frame is dropped.
    bool send(const kcan::Frame& frame, const char* error_message) {
        return transmit_protocol_frame(can_, frame, error_message);
    }

    /// Halts on encoding failure; otherwise attempts transmission.
    void send_or_stop(bool encoded, const kcan::Frame& frame,
                      const char* encode_error, const char* send_error) {
        if (!encoded) {
            stop_on_can_error(encode_error);
        }
        send(frame, send_error);
    }

    /// Drains queued messages, applying connected scene changes and sending frames.
    /// Disconnected scene changes and invalid payloads are discarded.
    void drain_tx_queue() {
        kcan::QueuedTx message{};
        for (std::size_t index = 0; index < 8 &&
             queue_try_remove(&can_message_queue, &message); ++index) {
            kcan::Frame frame = {};
            if (message.type == kcan::QueuedTxType::SceneChange) {
                apply_scene(message.payload.scene);
                if (controller_wifi_connected.load(std::memory_order_acquire) &&
                    controller_krpc_connected.load(std::memory_order_acquire)) {
                    send_scene_status(current_time_ms());
                }
                continue;
            }
            if (!kcan::encode_queued_tx(message, frame)) {
                std::printf("Rejected invalid message from Core 0\n");
                continue;
            }
            send(frame, "Failed to send queued CAN frame");
        }
    }

    /// Sends the scene heartbeat on change or every second; retries failed sends.
    void send_scene_status(std::uint32_t now_ms) {
        const kcan::Scene scene = current_scene();
        if (!heartbeat_.due(scene, now_ms)) return;
        heartbeat_.attempted(scene, now_ms);
        kcan::Frame frame = {};
        if (!kcan::encode_scene_status({scene}, frame)) {
            stop_on_can_error("Failed to encode scene status");
        }
        if (send(frame, "Failed to send scene status")) {
            heartbeat_.sent();
            if (!heartbeat_logged_ || scene != logged_heartbeat_scene_ ||
                now_ms - last_heartbeat_log_ms_ >= 10000) {
                heartbeat_logged_ = true;
                logged_heartbeat_scene_ = scene;
                last_heartbeat_log_ms_ = now_ms;
                std::printf("CAN heartbeat queued: %s (status=0x%02x flags=0x%02x tx=%u rx=%u)\n",
                            kcan::scene_name(scene),
                            static_cast<unsigned>(can_.getStatus()),
                            static_cast<unsigned>(can_.getErrorFlags()),
                            static_cast<unsigned>(can_.errorCountTX()),
                            static_cast<unsigned>(can_.errorCountRX()));
            }
        }
    }

    /// Reports bus errors and recovers a bus-off controller even when no send is due.
    void service_can_health(std::uint32_t now_ms) {
        if (health_checked_ && now_ms - last_health_check_ms_ < 1000) return;
        health_checked_ = true;
        last_health_check_ms_ = now_ms;
        const std::uint8_t flags = can_.getErrorFlags();
        const std::uint8_t tx_errors = can_.errorCountTX();
        const std::uint8_t rx_errors = can_.errorCountRX();
        if (flags != last_health_flags_ || tx_errors != last_health_tx_ ||
            rx_errors != last_health_rx_) {
            last_health_flags_ = flags;
            last_health_tx_ = tx_errors;
            last_health_rx_ = rx_errors;
            if (flags != 0 || tx_errors != 0 || rx_errors != 0) {
                std::printf("CAN bus health: flags=0x%02x tx=%u rx=%u\n",
                            static_cast<unsigned>(flags),
                            static_cast<unsigned>(tx_errors),
                            static_cast<unsigned>(rx_errors));
            }
        }
        if ((flags & MCP2515::EFLG_TXBO) != 0 || tx_errors >= 128) {
            if (last_recovery_ms_ != 0 && now_ms - last_recovery_ms_ < 5000) return;
            last_recovery_ms_ = now_ms;
            std::printf("Recovering MCP2515 after bus-off (flags=0x%02x tx=%u rx=%u)\n",
                        static_cast<unsigned>(flags), static_cast<unsigned>(tx_errors),
                        static_cast<unsigned>(rx_errors));
            if (can_.reset() == MCP2515::ERROR_OK &&
                can_.setBitrate(CAN_1000KBPS, MCP_16MHZ) == MCP2515::ERROR_OK &&
                can_.setNormalMode() == MCP2515::ERROR_OK) {
                std::printf("CAN interface recovered\n");
            } else {
                std::printf("CAN interface recovery failed\n");
            }
        }
    }

    /// Sends due flight signals only in Flight with both network links connected.
    /// Encoding errors halt the core; transmission errors are logged.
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

    /// Consumes due groups, sends flight snapshots, and flags resource snapshots.
    /// Encoding errors halt the core; failed transmissions are not retried here.
    void send_snapshot_replies(std::uint32_t now_ms) {
        const std::uint32_t groups = snapshot_schedule_.take_due(now_ms);
        if (groups == 0) {
            return;
        }

        if (kcan::SnapshotSchedule::includes(
                groups, kcan::SnapshotGroup::Navball)) {
            kcan::Frame scene_frame{};
            send_or_stop(
                kcan::encode_scene_status(
                    {current_scene()}, scene_frame),
                scene_frame, "Failed to encode navball scene snapshot",
                "Failed to send navball scene snapshot");
        }

        // Navball, Flight and Maneuver replies come from the signal table;
        // values that are missing or expired are skipped.
        const kcan::FlightSnapshot snapshot = flight_state.load(now_ms);
        for (const kcan::SnapshotGroup group :
             {kcan::SnapshotGroup::Navball, kcan::SnapshotGroup::Flight,
              kcan::SnapshotGroup::Maneuver}) {
            if (!kcan::SnapshotSchedule::includes(groups, group)) {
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

        if (kcan::SnapshotSchedule::includes(groups, kcan::SnapshotGroup::Resources)) {
            event_hub.request_resource_snapshot();
        }
    }

    /// Drains available MCP2515 frames, counting each before validation.
    void receive_frames(std::uint32_t now_ms) {
        struct can_frame rx_frame{};
        for (std::size_t index = 0; index < 16 &&
             can_.readMessage(&rx_frame) == MCP2515::ERROR_OK; ++index) {
            can_rx_frames.fetch_add(1, std::memory_order_relaxed);
            handle_received_frame(rx_frame, now_ms);
        }
    }

    /// Validates and dispatches an extended CAN frame to requests or input queues.
    /// Invalid, unsupported, or rejected inputs are ignored or logged.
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
            case kcan::RxKind::SnapshotRequest:
                if (!snapshot_schedule_.request(
                        dispatch.payload.snapshot_request.group, now_ms)) {
                    std::printf("Received invalid snapshot request group\n");
                }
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
            default:
                log_unsupported(now_ms);
                break;
        }
    }

    /// Records a scene and clears flight values when it is not Flight.
    void apply_scene(kcan::Scene scene) {
        event_hub.set_scene(scene);
        if (!kcan::is_flight_scene(scene)) {
            flight_state.clear();
        }
    }

    /// Queues a control event or logs an inactive scene or full queue.
    void publish_control(const kcan::ControlEvent& event, const char* what) {
        if (!event_hub.scene_active()) {
            std::printf("Ignoring %s outside Flight\n", what);
        } else if (!event_hub.publish_control(event)) {
            std::printf("CAN control event queue is full\n");
        }
    }

    /// Rate-limits unsupported-frame logging to one message per second.
    void log_unsupported(std::uint32_t now_ms) {
        if (now_ms - last_unsupported_log_ms_ >= kUnsupportedLogPeriodMs) {
            last_unsupported_log_ms_ = now_ms;
            std::printf("Received unsupported CAN frame\n");
        }
    }

    MCP2515& can_;
    kcan::PeriodicSignalSender signal_sender_;
    kcan::SnapshotSchedule snapshot_schedule_;
    kcan::HeartbeatSchedule heartbeat_;
    std::uint32_t last_unsupported_log_ms_ = 0;
    bool heartbeat_logged_ = false;
    kcan::Scene logged_heartbeat_scene_ = kcan::Scene::Unknown;
    std::uint32_t last_heartbeat_log_ms_ = 0;
    bool health_checked_ = false;
    std::uint32_t last_health_check_ms_ = 0;
    std::uint8_t last_health_flags_ = 0;
    std::uint8_t last_health_tx_ = 0;
    std::uint8_t last_health_rx_ = 0;
    std::uint32_t last_recovery_ms_ = 0;
};

}  // namespace

void can_controller_init() {
    can_message_queue_ready.store(false, std::memory_order_release);
    controller_wifi_connected.store(false, std::memory_order_release);
    controller_krpc_connected.store(false, std::memory_order_release);
    queue_init(&can_message_queue, sizeof(kcan::QueuedTx), 32);
    can_message_queue_ready.store(true, std::memory_order_release);
}

bool can_receive_control_event(kcan::ControlEvent& event) {
    return event_hub.receive_control(event);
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

bool can_set_navball_attitude(const kcan::UnitQuaternion& attitude) {
    return flight_state.set_navball_attitude(attitude, current_time_ms());
}

void can_clear_navball_attitude() {
    flight_state.clear_navball_attitude();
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
