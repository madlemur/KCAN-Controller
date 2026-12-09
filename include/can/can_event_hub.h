/*
 * KCAN Controller CAN control event and joystick mailbox state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "can/control_event.h"
#include "can/shared_lock.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace kcan {

class CanEventHub {
public:
    void set_scene(kcan::Scene scene) {
        SharedLock::Guard guard(lock_);
        known_scene = scene;
        flight_scene_known = true;
        flight_scene_active = kcan::is_flight_scene(scene);
        if (!flight_scene_active) {
            clear_controls();
        }
    }

    bool scene_known() const {
        SharedLock::Guard guard(lock_);
        return flight_scene_known;
    }

    bool scene(kcan::Scene& scene) const {
        SharedLock::Guard guard(lock_);
        if (!flight_scene_known) {
            return false;
        }
        scene = known_scene;
        return true;
    }

    void clear_scene_state() {
        SharedLock::Guard guard(lock_);
        flight_scene_active = false;
        flight_scene_known = false;
        clear_controls();
    }

    bool scene_active() const {
        SharedLock::Guard guard(lock_);
        return flight_scene_active;
    }

    bool publish_control(const ControlEvent& event) {
        SharedLock::Guard guard(lock_);
        if (!flight_scene_active) {
            return false;
        }
        return control_event_queue.try_push(event);
    }

    bool receive_control(ControlEvent& event) {
        SharedLock::Guard guard(lock_);
        return control_event_queue.try_pop(event);
    }

    bool publish_joystick(const JoystickEvent& event) {
        SharedLock::Guard guard(lock_);
        if (!flight_scene_active) {
            return false;
        }
        const std::size_t index =
            static_cast<std::size_t>(event.joystick);
        if (index >= joystick_mailbox.size()) {
            return false;
        }
        joystick_mailbox[index].event = event;
        joystick_mailbox[index].pending = true;
        return true;
    }

    bool receive_joystick(JoystickEvent& event) {
        SharedLock::Guard guard(lock_);
        for (JoystickSlot& slot : joystick_mailbox) {
            if (slot.pending) {
                event = slot.event;
                slot.pending = false;
                return true;
            }
        }
        return false;
    }

    void request_resource_snapshot() {
        resource_snapshot_requested.store(true, std::memory_order_release);
    }

    bool receive_resource_snapshot_request() {
        return resource_snapshot_requested.exchange(
            false, std::memory_order_acq_rel);
    }

private:
    struct JoystickSlot {
        JoystickEvent event{};
        bool pending = false;
    };

    template <std::size_t Capacity>
    struct SmallQueue {
        std::array<ControlEvent, Capacity> events{};
        std::size_t head = 0;
        std::size_t tail = 0;
        std::size_t count = 0;

        bool try_push(const ControlEvent& event) {
            if (count == Capacity) {
                return false;
            }
            events[tail] = event;
            tail = (tail + 1) % Capacity;
            ++count;
            return true;
        }

        bool try_pop(ControlEvent& event) {
            if (count == 0) {
                return false;
            }
            event = events[head];
            head = (head + 1) % Capacity;
            --count;
            return true;
        }

        void clear() {
            head = 0;
            tail = 0;
            count = 0;
        }
    };

    void clear_controls() {
        control_event_queue.clear();
        for (JoystickSlot& slot : joystick_mailbox) {
            slot.pending = false;
        }
    }

    mutable SharedLock lock_;
    bool flight_scene_active = false;
    bool flight_scene_known = false;
    kcan::Scene known_scene = kcan::Scene::SpaceCenter;
    std::atomic<bool> resource_snapshot_requested{false};
    std::array<JoystickSlot, 2> joystick_mailbox{};
    SmallQueue<32> control_event_queue;
};

}  // namespace kcan
