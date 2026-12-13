/*
 * Host tests for cross-core CAN state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "can/can_event_hub.h"
#include "can/flight_state.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                \
        }                                                                \
    } while (0)

namespace {

/// Checks concurrent control publishing and ordered consumption.
void test_control_queue() {
    kcan::CanEventHub hub;
    hub.set_scene(kcan::Scene::Flight);
    constexpr int count = 30000;
    /// Publish ordered button events, yielding while the queue is full.
    std::thread producer([&] {
        for (int i = 0; i < count; ++i) {
            kcan::ControlEvent event{};
            event.type = kcan::ControlEventType::Button;
            event.payload.button = {
                static_cast<std::uint8_t>(i % 256),
                kcan::ButtonState::Pressed,
                static_cast<std::uint16_t>(i)};
            while (!hub.publish_control(event)) std::this_thread::yield();
        }
    });
    for (int i = 0; i < count; ++i) {
        kcan::ControlEvent event{};
        while (!hub.receive_control(event)) std::this_thread::yield();
        CHECK(event.type == kcan::ControlEventType::Button);
        CHECK(event.payload.button.sequence == i);
        CHECK(event.payload.button.button_id == i % 256);
        CHECK(event.payload.button.state == kcan::ButtonState::Pressed);
    }
    producer.join();
}

/// Checks concurrent joystick snapshots remain coherent despite overwritten events.
void test_joystick_mailbox() {
    kcan::CanEventHub hub;
    hub.set_scene(kcan::Scene::Flight);
    std::atomic<bool> done{false};
    /// Repeatedly overwrite the rotation mailbox, then signal completion.
    std::thread producer([&] {
        for (int i = 0; i < 30000; ++i) {
            const float value = static_cast<float>(i);
            CHECK(hub.publish_joystick(
                {kcan::Joystick::Rotation, value, -value, value,
                 static_cast<std::uint16_t>(i)}));
        }
        done.store(true, std::memory_order_release);
    });
    int last_sequence = -1;
    do {
        kcan::JoystickEvent event{};
        if (hub.receive_joystick(event)) {
            CHECK(event.joystick == kcan::Joystick::Rotation);
            CHECK(event.x == event.sequence);
            CHECK(event.y == -event.x);
            CHECK(event.z == event.x);
            CHECK(event.sequence > last_sequence);
            last_sequence = event.sequence;
        }
    } while (!done.load(std::memory_order_acquire));
    producer.join();
    kcan::JoystickEvent last{};
    if (hub.receive_joystick(last)) {
        CHECK(last.sequence == 29999);
        CHECK(last.x == 29999.0f && last.y == -29999.0f && last.z == last.x);
        last_sequence = last.sequence;
    }
    CHECK(last_sequence == 29999);
}

/// Exercises concurrent scene transitions and control publication/consumption.
void test_scene_changes() {
    kcan::CanEventHub hub;
    std::atomic<bool> done{false};
    /// Alternate scene state while the other thread publishes and consumes.
    std::thread producer([&] {
        for (int i = 0; i < 30000; ++i) {
            hub.set_scene(kcan::Scene::Flight);
            hub.clear_scene_state();
            hub.set_scene(kcan::Scene::SpaceCenter);
        }
        done.store(true, std::memory_order_release);
    });
    do {
        kcan::Scene scene{};
        if (hub.scene(scene)) {
            CHECK(scene == kcan::Scene::Flight || scene == kcan::Scene::SpaceCenter);
        }
        (void)hub.scene_known();
        (void)hub.scene_active();
        hub.publish_joystick({kcan::Joystick::Rotation, 1, 0, 0, 1});
        kcan::JoystickEvent event{};
        hub.receive_joystick(event);
        kcan::ControlEvent button{};
        button.type = kcan::ControlEventType::Button;
        button.payload.button = {42, kcan::ButtonState::Pressed, 1};
        hub.publish_control(button);
        kcan::ControlEvent received{};
        if (hub.receive_control(received)) {
            CHECK(received.type == kcan::ControlEventType::Button);
            CHECK(received.payload.button.button_id == 42);
        }
    } while (!done.load(std::memory_order_acquire));
    producer.join();
}

/// Checks concurrent flight-state writes produce coherent individual values.
void test_flight_snapshot() {
    kcan::FlightState state;
    const auto id = kcan::kNavballMarkerSignalIds[0];
    std::atomic<int> writers_done{0};
    /// Publish alternating marker and readout values, then signal completion.
    std::thread producer([&] {
        for (int i = 0; i < 30000; ++i) {
            const float value = (i % 2 == 0) ? 1.0f : -1.0f;
            CHECK(state.set_navball_direction(id, {value, -value, value}, 100));
            CHECK(state.set_readout(kcan::ReadoutValue::Periapsis,
                                    value == 1.0f ? 1234567.25 : -9876543.5,
                                    100));
        }
        writers_done.fetch_add(1, std::memory_order_release);
    });
    /// Concurrently overwrite the same readout and signal completion.
    std::thread second_producer([&] {
        for (int i = 0; i < 30000; ++i) {
            CHECK(state.set_readout(kcan::ReadoutValue::Periapsis,
                                    -9876543.5, 100));
        }
        writers_done.fetch_add(1, std::memory_order_release);
    });
    do {
        const auto snapshot = state.load(100);
        const auto& marker = snapshot.navball_markers[0];
        if (marker.available) {
            CHECK(marker.direction.x > 0.5f || marker.direction.x < -0.5f);
            CHECK(marker.direction.y == -marker.direction.x);
            CHECK(marker.direction.z == marker.direction.x);
        }
        const auto& readout =
            snapshot.readout[static_cast<std::size_t>(kcan::ReadoutValue::Periapsis)];
        if (readout.available) {
            CHECK(readout.measurement == 1234567.25 ||
                  readout.measurement == -9876543.5);
        }
    } while (writers_done.load(std::memory_order_acquire) != 2);
    producer.join();
    second_producer.join();
}

}  // namespace

/// Runs cross-thread CAN state and mailbox checks.
int main() {
    test_control_queue();
    test_joystick_mailbox();
    test_scene_changes();
    test_flight_snapshot();
}
