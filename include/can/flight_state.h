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
    bool altitude_fresh = false;
    bool speed_fresh = false;
    bool vertical_speed_fresh = false;
    bool maneuver_delta_v_fresh = false;
    bool stage_fresh = false;
    bool navball_status_fresh = false;
    NavballMarkerSnapshot navball_markers[kNavballMarkerCount]{};
};

class FlightState {
public:
    static constexpr std::uint32_t kFreshnessTimeoutMs = 2000;

    void clear() {
        snapshot_.altitude.clear();
        snapshot_.speed.clear();
        snapshot_.vertical_speed.clear();
        snapshot_.maneuver_delta_v.clear();
        snapshot_.stage.clear();
        snapshot_.navball_flags.store(0, std::memory_order_release);
        snapshot_.navball_status_valid.store(0, std::memory_order_release);
        snapshot_.navball_marker_flags.store(0, std::memory_order_release);
    }

    bool set_navball_direction(std::uint16_t signal_id,
                               const NormalizedVector3& direction,
                               std::uint32_t now_ms) {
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
        snapshot_.navball_marker_updated_ms[index].store(
            now_ms, std::memory_order_release);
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

    void set_altitude(std::uint32_t altitude_cm, std::uint32_t now_ms) {
        snapshot_.altitude.set(altitude_cm, now_ms);
    }

    void set_speed(std::uint32_t speed_cm_per_s, std::uint32_t now_ms) {
        snapshot_.speed.set(speed_cm_per_s, now_ms);
    }

    void set_vertical_speed(std::int32_t speed_cm_per_s,
                            std::uint32_t now_ms) {
        snapshot_.vertical_speed.set(speed_cm_per_s, now_ms);
    }

    void set_maneuver_delta_v(std::uint32_t delta_v_cm_per_s,
                              std::uint32_t now_ms) {
        snapshot_.maneuver_delta_v.set(delta_v_cm_per_s, now_ms);
    }

    void clear_maneuver_delta_v() {
        snapshot_.maneuver_delta_v.clear();
    }

    void set_navball_status(const NavballStatus& status,
                            NavballStatusField updated_field,
                            std::uint32_t now_ms) {
        std::uint8_t flag = 0;
        bool active = false;
        std::size_t index = 0;
        switch (updated_field) {
            case NavballStatusField::Sas:
                flag = 1U;
                active = status.sas_active;
                index = 0;
                break;
            case NavballStatusField::Rcs:
                flag = 2U;
                active = status.rcs_active;
                index = 1;
                break;
            case NavballStatusField::Target:
                flag = 4U;
                active = status.has_target;
                index = 2;
                break;
            default:
                return;
        }
        snapshot_.navball_flags.fetch_and(
            static_cast<std::uint8_t>(~flag), std::memory_order_acq_rel);
        if (active) {
            snapshot_.navball_flags.fetch_or(flag, std::memory_order_release);
        }
        snapshot_.navball_status_updated_ms[index].store(
            now_ms, std::memory_order_release);
        snapshot_.navball_status_valid.fetch_or(
            static_cast<std::uint8_t>(1U << index),
            std::memory_order_release);
    }

    void set_stage(std::uint8_t stage, std::uint32_t now_ms) {
        snapshot_.stage.set(stage, now_ms);
    }

    FlightSnapshot load(
        std::uint32_t now_ms,
        std::uint32_t freshness_timeout_ms = kFreshnessTimeoutMs) const {
        FlightSnapshot state;
        state.altitude_fresh =
            snapshot_.altitude.is_fresh(now_ms, freshness_timeout_ms);
        state.speed_fresh =
            snapshot_.speed.is_fresh(now_ms, freshness_timeout_ms);
        state.vertical_speed_fresh =
            snapshot_.vertical_speed.is_fresh(now_ms, freshness_timeout_ms);
        state.maneuver_delta_v_fresh =
            snapshot_.maneuver_delta_v.is_fresh(
                now_ms, freshness_timeout_ms);
        state.stage_fresh =
            snapshot_.stage.is_fresh(now_ms, freshness_timeout_ms);
        if (state.altitude_fresh) {
            state.altitude_cm =
                snapshot_.altitude.value.load(std::memory_order_acquire);
        }
        if (state.speed_fresh) {
            state.speed_cm_per_s =
                snapshot_.speed.value.load(std::memory_order_acquire);
        }
        if (state.vertical_speed_fresh) {
            state.vertical_speed_cm_per_s =
                snapshot_.vertical_speed.value.load(
                    std::memory_order_acquire);
        }
        if (state.maneuver_delta_v_fresh) {
            state.maneuver_delta_v_cm_per_s =
                snapshot_.maneuver_delta_v.value.load(
                    std::memory_order_acquire);
        }
        if (state.stage_fresh) {
            state.stage =
                snapshot_.stage.value.load(std::memory_order_acquire);
        }
        const std::uint8_t marker_flags =
            snapshot_.navball_marker_flags.load(std::memory_order_acquire);
        const std::uint8_t status_valid =
            snapshot_.navball_status_valid.load(std::memory_order_acquire);
        const std::uint8_t status_flags =
            snapshot_.navball_flags.load(std::memory_order_acquire);
        for (std::size_t index = 0; index < 3; ++index) {
            const std::uint8_t mask =
                static_cast<std::uint8_t>(1U << index);
            if ((status_valid & mask) != 0 &&
                is_fresh(now_ms,
                         snapshot_.navball_status_updated_ms[index].load(
                             std::memory_order_acquire),
                         freshness_timeout_ms)) {
                state.navball_status_fresh = true;
                if ((status_flags & mask) != 0) {
                    state.navball_flags |= mask;
                }
            }
        }
        for (std::size_t index = 0; index < kNavballMarkerCount; ++index) {
            NavballMarkerSnapshot& marker = state.navball_markers[index];
            marker.available =
                (marker_flags & (1U << index)) != 0 &&
                is_fresh(
                    now_ms,
                    snapshot_.navball_marker_updated_ms[index].load(
                        std::memory_order_acquire),
                    freshness_timeout_ms);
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
    static bool is_fresh(std::uint32_t now_ms,
                         std::uint32_t updated_ms,
                         std::uint32_t freshness_timeout_ms) {
        return now_ms - updated_ms < freshness_timeout_ms;
    }

    template <typename T>
    struct TimedValue {
        void set(T new_value, std::uint32_t now_ms) {
            value.store(new_value, std::memory_order_release);
            updated_ms.store(now_ms, std::memory_order_release);
            available.store(true, std::memory_order_release);
        }

        void clear() {
            value.store(0, std::memory_order_release);
            available.store(false, std::memory_order_release);
        }

        bool is_fresh(std::uint32_t now_ms,
                      std::uint32_t freshness_timeout_ms) const {
            return available.load(std::memory_order_acquire) &&
                   FlightState::is_fresh(
                       now_ms,
                       updated_ms.load(std::memory_order_acquire),
                       freshness_timeout_ms);
        }

        std::atomic<T> value{0};
        std::atomic<std::uint32_t> updated_ms{0};
        std::atomic<bool> available{false};
    };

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
        TimedValue<std::uint32_t> altitude;
        TimedValue<std::uint32_t> speed;
        TimedValue<std::int32_t> vertical_speed;
        TimedValue<std::uint32_t> maneuver_delta_v;
        TimedValue<std::uint8_t> stage;
        std::atomic<std::uint8_t> navball_flags{0};
        std::atomic<std::uint8_t> navball_status_valid{0};
        std::atomic<std::uint32_t> navball_status_updated_ms[3]{};
        std::atomic<std::uint8_t> navball_marker_flags{0};
        std::atomic<std::uint32_t>
            navball_marker_updated_ms[kNavballMarkerCount]{};
        std::atomic<std::uint32_t> navball_marker_x[kNavballMarkerCount]{};
        std::atomic<std::uint32_t> navball_marker_y[kNavballMarkerCount]{};
        std::atomic<std::uint32_t> navball_marker_z[kNavballMarkerCount]{};
    } snapshot_;
};

}  // namespace kcan
