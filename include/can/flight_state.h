/*
 * KCAN Controller periodic CAN flight snapshot.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <atomic>
#include <cstdint>

namespace kcan {

struct FlightSnapshot {
    std::uint32_t altitude_cm = 0;
    std::uint32_t speed_cm_per_s = 0;
    std::int32_t vertical_speed_cm_per_s = 0;
    std::uint32_t maneuver_delta_v_cm_per_s = 0;
    std::uint8_t navball_flags = 0;
    std::uint8_t stage = 0;
};

class FlightState {
public:
    void clear() {
        snapshot_.altitude_cm.store(0, std::memory_order_release);
        snapshot_.speed_cm_per_s.store(0, std::memory_order_release);
        snapshot_.vertical_speed_cm_per_s.store(
            0, std::memory_order_release);
        snapshot_.maneuver_delta_v_cm_per_s.store(
            0, std::memory_order_release);
        snapshot_.navball_flags.store(0, std::memory_order_release);
        snapshot_.stage.store(0, std::memory_order_release);
    }

    void set_altitude(std::uint32_t altitude_cm) {
        snapshot_.altitude_cm.store(altitude_cm,
                                    std::memory_order_release);
    }

    void set_speed(std::uint32_t speed_cm_per_s) {
        snapshot_.speed_cm_per_s.store(speed_cm_per_s,
                                       std::memory_order_release);
    }

    void set_vertical_speed(std::int32_t speed_cm_per_s) {
        snapshot_.vertical_speed_cm_per_s.store(
            speed_cm_per_s, std::memory_order_release);
    }

    void set_maneuver_delta_v(std::uint32_t delta_v_cm_per_s) {
        snapshot_.maneuver_delta_v_cm_per_s.store(
            delta_v_cm_per_s, std::memory_order_release);
    }

    void set_navball_status(const NavballStatus& status) {
        const std::uint8_t flags = static_cast<std::uint8_t>(
            (status.sas_active ? 1U : 0U) |
            (status.rcs_active ? 2U : 0U) |
            (status.has_target ? 4U : 0U));
        snapshot_.navball_flags.store(flags,
                                      std::memory_order_release);
    }

    void set_stage(std::uint8_t stage) {
        snapshot_.stage.store(stage, std::memory_order_release);
    }

    FlightSnapshot load() const {
        FlightSnapshot state;
        state.altitude_cm =
            snapshot_.altitude_cm.load(std::memory_order_acquire);
        state.speed_cm_per_s =
            snapshot_.speed_cm_per_s.load(std::memory_order_acquire);
        state.vertical_speed_cm_per_s =
            snapshot_.vertical_speed_cm_per_s.load(
                std::memory_order_acquire);
        state.maneuver_delta_v_cm_per_s =
            snapshot_.maneuver_delta_v_cm_per_s.load(
                std::memory_order_acquire);
        state.navball_flags =
            snapshot_.navball_flags.load(std::memory_order_acquire);
        state.stage =
            snapshot_.stage.load(std::memory_order_acquire);
        return state;
    }

private:
    struct AtomicSnapshot {
        std::atomic<std::uint32_t> altitude_cm{0};
        std::atomic<std::uint32_t> speed_cm_per_s{0};
        std::atomic<std::int32_t> vertical_speed_cm_per_s{0};
        std::atomic<std::uint32_t> maneuver_delta_v_cm_per_s{0};
        std::atomic<std::uint8_t> navball_flags{0};
        std::atomic<std::uint8_t> stage{0};
    } snapshot_;
};

}  // namespace kcan
