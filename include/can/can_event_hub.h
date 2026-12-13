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
    /// Records a known scene and gates input on Flight.
    /// Every non-flight scene clears queued controls and joystick mailboxes.
    void set_scene(kcan::Scene scene) {
        SharedLock::Guard guard(lock_);
        known_scene = scene;
        flight_scene_known = true;
        flight_scene_active = kcan::is_flight_scene(scene);
        if (!flight_scene_active) {
            clear_controls();
        }
    }

    /// Reports whether a scene has been recorded since the last reset.
    bool scene_known() const {
        SharedLock::Guard guard(lock_);
        return flight_scene_known;
    }

    /// Copies the known scene into scene, or returns false without modifying it.
    bool scene(kcan::Scene& scene) const {
        SharedLock::Guard guard(lock_);
        if (!flight_scene_known) {
            return false;
        }
        scene = known_scene;
        return true;
    }

    /// Forgets the scene and clears controls; pending resource snapshots remain.
    void clear_scene_state() {
        SharedLock::Guard guard(lock_);
        flight_scene_active = false;
        flight_scene_known = false;
        clear_controls();
    }

    /// Reports whether the current scene allows flight controls.
    bool scene_active() const {
        SharedLock::Guard guard(lock_);
        return flight_scene_active;
    }

    /// Queues a control event in Flight, returning false if inactive or full.
    bool publish_control(const ControlEvent& event) {
        SharedLock::Guard guard(lock_);
        if (!flight_scene_active) {
            return false;
        }
        return control_event_queue.try_push(event);
    }

    /// Removes the oldest queued control event, if one is available.
    bool receive_control(ControlEvent& event) {
        SharedLock::Guard guard(lock_);
        return control_event_queue.try_pop(event);
    }

    /// Stores the latest event for a joystick in Flight, overwriting any pending one.
    /// Returns false outside Flight or for an unsupported joystick.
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

    /// Removes the first pending joystick event in slot order.
    /// A continuously pending earlier slot can delay a later slot.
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

    /// Sets the atomic resource-snapshot request flag; repeated requests coalesce.
    void request_resource_snapshot() {
        resource_snapshot_requested.store(true, std::memory_order_release);
    }

    /// Atomically consumes and returns the resource-snapshot request flag.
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

        /// Appends an event if capacity remains; caller must hold the hub lock.
        bool try_push(const ControlEvent& event) {
            if (count == Capacity) {
                return false;
            }
            events[tail] = event;
            tail = (tail + 1) % Capacity;
            ++count;
            return true;
        }

        /// Removes the oldest event if present; caller must hold the hub lock.
        bool try_pop(ControlEvent& event) {
            if (count == 0) {
                return false;
            }
            event = events[head];
            head = (head + 1) % Capacity;
            --count;
            return true;
        }

        /// Empties the queue without destroying its stored slots; caller holds the lock.
        void clear() {
            head = 0;
            tail = 0;
            count = 0;
        }
    };

    /// Empties queued controls and marks joystick slots not pending; caller holds the lock.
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
