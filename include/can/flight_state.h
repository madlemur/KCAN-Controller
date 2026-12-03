/*
 * KCAN Controller periodic CAN flight snapshot.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace kcan {

struct NavballMarkerSnapshot {
    NormalizedVector3 direction{};
    bool available = false;
};

struct FlightSnapshot {
    std::uint32_t altitude_cm = 0;
    std::uint32_t speed_cm_per_s = 0;
    std::int32_t vertical_speed_cm_per_s = 0;
    std::uint32_t maneuver_delta_v_cm_per_s = 0;
    std::uint8_t navball_flags = 0;
    std::uint8_t stage = 0;
    NavballMarkerSnapshot navball_markers[kNavballMarkerCount]{};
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
        snapshot_.navball_marker_flags.store(0, std::memory_order_release);
    }

    bool set_navball_direction(std::uint16_t signal_id,
                               const NormalizedVector3& direction) {
        const std::size_t index = marker_index(signal_id);
        if (index >= kNavballMarkerCount) {
            return false;
        }

        Frame frame{};
        if (!encode_vector3(signal_id, direction, frame)) {
            return false;
        }
        std::uint16_t normalized_signal_id = 0;
        NormalizedVector3 normalized{};
        if (!decode_vector3(frame, normalized_signal_id, normalized)) {
            return false;
        }

        store_float(snapshot_.navball_marker_x[index], normalized.x);
        store_float(snapshot_.navball_marker_y[index], normalized.y);
        store_float(snapshot_.navball_marker_z[index], normalized.z);
        snapshot_.navball_marker_flags.fetch_or(
            static_cast<std::uint8_t>(1U << index),
            std::memory_order_release);
        return true;
    }

    bool clear_navball_direction(std::uint16_t signal_id) {
        const std::size_t index = marker_index(signal_id);
        if (index >= kNavballMarkerCount) {
            return false;
        }
        snapshot_.navball_marker_flags.fetch_and(
            static_cast<std::uint8_t>(~(1U << index)),
            std::memory_order_release);
        return true;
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
        const std::uint8_t marker_flags =
            snapshot_.navball_marker_flags.load(std::memory_order_acquire);
        for (std::size_t index = 0; index < kNavballMarkerCount; ++index) {
            NavballMarkerSnapshot& marker = state.navball_markers[index];
            marker.available = (marker_flags & (1U << index)) != 0;
            if (marker.available) {
                marker.direction = {
                    load_float(snapshot_.navball_marker_x[index]),
                    load_float(snapshot_.navball_marker_y[index]),
                    load_float(snapshot_.navball_marker_z[index]),
                };
            }
        }
        return state;
    }

private:
    static std::size_t marker_index(std::uint16_t signal_id) {
        for (std::size_t index = 0;
             index < kNavballMarkerCount; ++index) {
            if (kNavballMarkerSignalIds[index] == signal_id) {
                return index;
            }
        }
        return kNavballMarkerCount;
    }

    static void store_float(std::atomic<std::uint32_t>& target,
                            float value) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        target.store(bits, std::memory_order_release);
    }

    static float load_float(const std::atomic<std::uint32_t>& source) {
        const std::uint32_t bits = source.load(std::memory_order_acquire);
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    struct AtomicSnapshot {
        std::atomic<std::uint32_t> altitude_cm{0};
        std::atomic<std::uint32_t> speed_cm_per_s{0};
        std::atomic<std::int32_t> vertical_speed_cm_per_s{0};
        std::atomic<std::uint32_t> maneuver_delta_v_cm_per_s{0};
        std::atomic<std::uint8_t> navball_flags{0};
        std::atomic<std::uint8_t> stage{0};
        std::atomic<std::uint8_t> navball_marker_flags{0};
        std::atomic<std::uint32_t> navball_marker_x[kNavballMarkerCount]{};
        std::atomic<std::uint32_t> navball_marker_y[kNavballMarkerCount]{};
        std::atomic<std::uint32_t> navball_marker_z[kNavballMarkerCount]{};
    } snapshot_;
};

}  // namespace kcan
