/*
 * KCAN Controller periodic CAN flight snapshot.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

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
    ReadoutTelemetry readout[kReadoutValueCount]{};
};

// Latest flight values published by Core 0 and read by Core 1.
//
// All values live in one plain struct guarded by a seqlock, so load() returns
// a consistent copy: a frame never mixes values from different update
// batches. Writers are serialized with a small spin lock, so any number of
// producers can publish. A reader retries while a write is in progress.
class FlightState {
public:
    static constexpr std::uint32_t kFreshnessTimeoutMs = 2000;

    void clear() {
        update([](Data& data) { data = Data{}; });
    }

    bool set_readout(ReadoutValue value, double measurement,
                     std::uint32_t now_ms) {
        const auto index = static_cast<std::size_t>(value);
        if (index >= kReadoutValueCount || !std::isfinite(measurement)) {
            return false;
        }
        update([&](Data& data) { data.readout[index].set(measurement, now_ms); });
        return true;
    }

    bool clear_readout(ReadoutValue value) {
        const auto index = static_cast<std::size_t>(value);
        if (index >= kReadoutValueCount) return false;
        update([&](Data& data) { data.readout[index].clear(); });
        return true;
    }

    bool set_navball_direction(std::uint16_t signal_id,
                               const NormalizedVector3& direction,
                               std::uint32_t now_ms) {
        const std::size_t index = marker_index(signal_id);
        if (index >= kNavballMarkerCount) {
            return false;
        }

        // Quantize through the wire format so Core 1 sends what it stores.
        Frame frame{};
        if (!encode_vector3(signal_id, direction, frame)) {
            return false;
        }
        std::uint16_t normalized_signal_id = 0;
        NormalizedVector3 normalized{};
        if (!decode_vector3(frame, normalized_signal_id, normalized)) {
            return false;
        }

        update([&](Data& data) {
            data.markers[index] = {normalized, true, now_ms};
        });
        return true;
    }

    bool clear_navball_direction(std::uint16_t signal_id) {
        const std::size_t index = marker_index(signal_id);
        if (index >= kNavballMarkerCount) {
            return false;
        }
        update([&](Data& data) { data.markers[index].available = false; });
        return true;
    }

    void set_altitude(std::uint32_t altitude_cm, std::uint32_t now_ms) {
        update([&](Data& data) { data.altitude.set(altitude_cm, now_ms); });
    }

    void set_speed(std::uint32_t speed_cm_per_s, std::uint32_t now_ms) {
        update([&](Data& data) { data.speed.set(speed_cm_per_s, now_ms); });
    }

    void clear_altitude() {
        update([](Data& data) { data.altitude.clear(); });
    }

    void clear_speed() {
        update([](Data& data) { data.speed.clear(); });
    }

    void clear_vertical_speed() {
        update([](Data& data) { data.vertical_speed.clear(); });
    }

    void clear_stage() {
        update([](Data& data) { data.stage.clear(); });
    }

    void set_vertical_speed(std::int32_t speed_cm_per_s,
                            std::uint32_t now_ms) {
        update([&](Data& data) {
            data.vertical_speed.set(speed_cm_per_s, now_ms);
        });
    }

    void set_maneuver_delta_v(std::uint32_t delta_v_cm_per_s,
                              std::uint32_t now_ms) {
        update([&](Data& data) {
            data.maneuver_delta_v.set(delta_v_cm_per_s, now_ms);
        });
    }

    void clear_maneuver_delta_v() {
        update([](Data& data) { data.maneuver_delta_v.clear(); });
    }

    void set_navball_status(const NavballStatus& status,
                            NavballStatusField updated_field,
                            std::uint32_t now_ms) {
        std::size_t index = 0;
        bool active = false;
        switch (updated_field) {
            case NavballStatusField::Sas:
                index = 0;
                active = status.sas_active;
                break;
            case NavballStatusField::Rcs:
                index = 1;
                active = status.rcs_active;
                break;
            case NavballStatusField::Target:
                index = 2;
                active = status.has_target;
                break;
            default:
                return;
        }
        update([&](Data& data) {
            data.status[index] = {active, true, now_ms};
        });
    }

    void set_stage(std::uint8_t stage, std::uint32_t now_ms) {
        update([&](Data& data) { data.stage.set(stage, now_ms); });
    }

    void clear_navball_status(NavballStatusField field) {
        std::size_t index = 0;
        switch (field) {
            case NavballStatusField::Sas: index = 0; break;
            case NavballStatusField::Rcs: index = 1; break;
            case NavballStatusField::Target: index = 2; break;
            default: return;
        }
        update([&](Data& data) { data.status[index].valid = false; });
    }

    FlightSnapshot load(
        std::uint32_t now_ms,
        std::uint32_t freshness_timeout_ms = kFreshnessTimeoutMs) const {
        const Data data = read();
        FlightSnapshot state;
        state.altitude_fresh = data.altitude.is_fresh(
            now_ms, freshness_timeout_ms);
        state.speed_fresh = data.speed.is_fresh(
            now_ms, freshness_timeout_ms);
        state.vertical_speed_fresh = data.vertical_speed.is_fresh(
            now_ms, freshness_timeout_ms);
        state.maneuver_delta_v_fresh = data.maneuver_delta_v.is_fresh(
            now_ms, freshness_timeout_ms);
        state.stage_fresh = data.stage.is_fresh(
            now_ms, freshness_timeout_ms);
        if (state.altitude_fresh) {
            state.altitude_cm = data.altitude.value;
        }
        if (state.speed_fresh) {
            state.speed_cm_per_s = data.speed.value;
        }
        if (state.vertical_speed_fresh) {
            state.vertical_speed_cm_per_s = data.vertical_speed.value;
        }
        if (state.maneuver_delta_v_fresh) {
            state.maneuver_delta_v_cm_per_s = data.maneuver_delta_v.value;
        }
        if (state.stage_fresh) {
            state.stage = data.stage.value;
        }
        state.navball_status_fresh = true;
        for (std::size_t index = 0; index < kStatusFieldCount; ++index) {
            const StatusField& field = data.status[index];
            if (field.valid &&
                is_fresh(now_ms, field.updated_ms, freshness_timeout_ms)) {
                if (field.active) {
                    state.navball_flags |=
                        static_cast<std::uint8_t>(1U << index);
                }
            } else {
                state.navball_status_fresh = false;
            }
        }
        for (std::size_t index = 0; index < kNavballMarkerCount; ++index) {
            const Marker& marker = data.markers[index];
            NavballMarkerSnapshot& out = state.navball_markers[index];
            out.available =
                marker.available &&
                is_fresh(now_ms, marker.updated_ms, freshness_timeout_ms);
            if (out.available) {
                out.direction = marker.direction;
            }
        }
        for (std::size_t index = 0; index < kReadoutValueCount; ++index) {
            state.readout[index] = {
                static_cast<ReadoutValue>(index),
                data.readout[index].value,
                data.readout[index].is_fresh(now_ms, freshness_timeout_ms)};
        }
        return state;
    }

private:
    static constexpr std::size_t kStatusFieldCount = 3;

    static bool is_fresh(std::uint32_t now_ms,
                         std::uint32_t updated_ms,
                         std::uint32_t freshness_timeout_ms) {
        return now_ms - updated_ms < freshness_timeout_ms;
    }

    template <typename T>
    struct TimedValue {
        void set(T new_value, std::uint32_t now_ms) {
            value = new_value;
            updated_ms = now_ms;
            available = true;
        }

        void clear() {
            value = 0;
            available = false;
        }

        bool is_fresh(std::uint32_t now_ms,
                      std::uint32_t freshness_timeout_ms) const {
            return available &&
                   FlightState::is_fresh(
                       now_ms, updated_ms, freshness_timeout_ms);
        }

        T value = 0;
        std::uint32_t updated_ms = 0;
        bool available = false;
    };

    struct StatusField {
        bool active = false;
        bool valid = false;
        std::uint32_t updated_ms = 0;
    };

    struct Marker {
        NormalizedVector3 direction{};
        bool available = false;
        std::uint32_t updated_ms = 0;
    };

    struct Data {
        TimedValue<std::uint32_t> altitude;
        TimedValue<std::uint32_t> speed;
        TimedValue<std::int32_t> vertical_speed;
        TimedValue<std::uint32_t> maneuver_delta_v;
        TimedValue<std::uint8_t> stage;
        StatusField status[kStatusFieldCount];
        Marker markers[kNavballMarkerCount];
        TimedValue<double> readout[kReadoutValueCount];
    };
    static_assert(std::is_trivially_copyable<Data>::value,
                  "Data is copied byte-wise by the seqlock reader");

    static std::size_t marker_index(std::uint16_t signal_id) {
        for (std::size_t index = 0;
             index < kNavballMarkerCount; ++index) {
            if (kNavballMarkerSignalIds[index] == signal_id) {
                return index;
            }
        }
        return kNavballMarkerCount;
    }

    template <typename Mutator>
    void update(Mutator&& mutate) {
        std::uint32_t expected = 0;
        while (!writer_lock_.compare_exchange_weak(
            expected, 1, std::memory_order_acquire,
            std::memory_order_relaxed)) {
            expected = 0;
        }
        const std::uint32_t sequence =
            sequence_.load(std::memory_order_relaxed);
        sequence_.store(sequence + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        mutate(data_);
        sequence_.store(sequence + 2, std::memory_order_release);
        writer_lock_.store(0, std::memory_order_release);
    }

    Data read() const {
        Data copy;
        while (true) {
            const std::uint32_t before =
                sequence_.load(std::memory_order_acquire);
            if ((before & 1U) != 0) {
                continue;
            }
            std::memcpy(&copy, &data_, sizeof(copy));
            std::atomic_thread_fence(std::memory_order_acquire);
            if (sequence_.load(std::memory_order_relaxed) == before) {
                return copy;
            }
        }
    }

    Data data_;
    std::atomic<std::uint32_t> sequence_{0};
    std::atomic<std::uint32_t> writer_lock_{0};
};

}  // namespace kcan
