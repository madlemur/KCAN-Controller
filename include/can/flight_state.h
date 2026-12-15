/*
 * KCAN Controller periodic CAN flight snapshot.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "can/flight_snapshot.h"
#include "can/shared_lock.h"
#include "kcan/protocol.h"

#include <cstddef>
#include <cstdint>

namespace kcan {

// Latest flight values published by Core 0 and read by Core 1.
//
// The lock protects both writers and the snapshot copy.
class FlightState {
public:
    static constexpr std::uint32_t kFreshnessTimeoutMs = 2000;

    /// Clears all stored values and availability under the state lock.
    void clear() {
        update([](Data& data) { data = Data{}; });
    }

    /// Stores a finite readout measurement and timestamp; rejects invalid slots or values.
    bool set_readout(ReadoutValue value, double measurement,
                     std::uint32_t now_ms) {
        const auto index = static_cast<std::size_t>(value);
        if (index >= kReadoutValueCount || !std::isfinite(measurement)) {
            return false;
        }
        update([&](Data& data) { data.readout[index].set(measurement, now_ms); });
        return true;
    }

    /// Clears a readout slot, returning false for an invalid slot.
    bool clear_readout(ReadoutValue value) {
        const auto index = static_cast<std::size_t>(value);
        if (index >= kReadoutValueCount) return false;
        update([&](Data& data) { data.readout[index].clear(); });
        return true;
    }

    /// Normalizes and wire-quantizes a marker direction before storing it.
    /// Returns false for an unknown marker or a direction that cannot be encoded.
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

    /// Marks a known marker unavailable; returns false for an unknown signal ID.
    bool clear_navball_direction(std::uint16_t signal_id) {
        const std::size_t index = marker_index(signal_id);
        if (index >= kNavballMarkerCount) {
            return false;
        }
        update([&](Data& data) { data.markers[index].available = false; });
        return true;
    }

    /// Normalizes and quantizes a vessel-attitude quaternion.
    bool set_navball_attitude(const UnitQuaternion& attitude,
                              std::uint32_t now_ms) {
        Frame frame{};
        if (!encode_quaternion(kNavballVesselAttitudeSignalId,
                               attitude, frame)) {
            return false;
        }
        std::uint16_t signal_id = 0;
        UnitQuaternion normalized{};
        if (!decode_quaternion(frame, signal_id, normalized) ||
            signal_id != kNavballVesselAttitudeSignalId) {
            return false;
        }
        update([&](Data& data) {
            data.attitude.set(normalized, now_ms);
        });
        return true;
    }

    /// Marks the vessel-attitude quaternion unavailable.
    void clear_navball_attitude() {
        update([](Data& data) { data.attitude.clear(); });
    }

    /// Stores altitude in centimetres with its update timestamp.
    void set_altitude(std::uint32_t altitude_cm, std::uint32_t now_ms) {
        update([&](Data& data) { data.altitude.set(altitude_cm, now_ms); });
    }

    /// Clears the stored altitude and marks it unavailable.
    void clear_altitude() {
        update([](Data& data) { data.altitude.clear(); });
    }

    /// Clears the stored vertical speed and marks it unavailable.
    void clear_vertical_speed() {
        update([](Data& data) { data.vertical_speed.clear(); });
    }

    /// Clears the stored stage and marks it unavailable.
    void clear_stage() {
        update([](Data& data) { data.stage.clear(); });
    }

    /// Stores vertical speed in centimetres per second with its timestamp.
    void set_vertical_speed(std::int32_t speed_cm_per_s,
                            std::uint32_t now_ms) {
        update([&](Data& data) {
            data.vertical_speed.set(speed_cm_per_s, now_ms);
        });
    }

    /// Stores maneuver delta-v in centimetres per second with its timestamp.
    void set_maneuver_delta_v(std::uint32_t delta_v_cm_per_s,
                              std::uint32_t now_ms) {
        update([&](Data& data) {
            data.maneuver_delta_v.set(delta_v_cm_per_s, now_ms);
        });
    }

    /// Clears the stored maneuver delta-v and marks it unavailable.
    void clear_maneuver_delta_v() {
        update([](Data& data) { data.maneuver_delta_v.clear(); });
    }

    /// Stores only the selected navball status field with its timestamp.
    /// An unsupported field is ignored.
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

    /// Stores the current stage with its timestamp.
    void set_stage(std::uint8_t stage, std::uint32_t now_ms) {
        update([&](Data& data) { data.stage.set(stage, now_ms); });
    }

    /// Marks the selected status field invalid; an unsupported field is ignored.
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

    /// Copies state under the lock and evaluates freshness at now_ms.
    /// Values expire at the timeout boundary; aggregate navball status is fresh
    /// only when all three fields are fresh. Unavailable readouts retain their
    /// stored measurement, so consumers must check their availability flag.
    FlightSnapshot load(
        std::uint32_t now_ms,
        std::uint32_t freshness_timeout_ms = kFreshnessTimeoutMs) const {
        const Data data = read();
        FlightSnapshot state;
        state.altitude_fresh = data.altitude.is_fresh(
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
        state.navball_attitude_fresh =
            data.attitude.is_fresh(now_ms, freshness_timeout_ms);
        if (state.navball_attitude_fresh) {
            state.navball_attitude = data.attitude.value;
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

    /// Tests elapsed time against the exclusive freshness limit using wraparound arithmetic.
    static bool is_fresh(std::uint32_t now_ms,
                         std::uint32_t updated_ms,
                         std::uint32_t freshness_timeout_ms) {
        return now_ms - updated_ms < freshness_timeout_ms;
    }

    template <typename T>
    struct TimedValue {
        /// Replaces the value and timestamp and marks it available.
        void set(T new_value, std::uint32_t now_ms) {
            value = new_value;
            updated_ms = now_ms;
            available = true;
        }

        /// Resets the value and marks it unavailable.
        void clear() {
            value = T{};
            available = false;
        }

        /// Reports whether the value is available and younger than the timeout.
        bool is_fresh(std::uint32_t now_ms,
                      std::uint32_t freshness_timeout_ms) const {
            return available &&
                   FlightState::is_fresh(
                       now_ms, updated_ms, freshness_timeout_ms);
        }

        T value{};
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
        TimedValue<std::int32_t> vertical_speed;
        TimedValue<std::uint32_t> maneuver_delta_v;
        TimedValue<std::uint8_t> stage;
        StatusField status[kStatusFieldCount];
        Marker markers[kNavballMarkerCount];
        TimedValue<UnitQuaternion> attitude;
        TimedValue<double> readout[kReadoutValueCount];
    };
    /// Returns the marker index, or kNavballMarkerCount for an unknown ID.
    static std::size_t marker_index(std::uint16_t signal_id) {
        for (std::size_t index = 0;
             index < kNavballMarkerCount; ++index) {
            if (kNavballMarkerSignalIds[index] == signal_id) {
                return index;
            }
        }
        return kNavballMarkerCount;
    }

    /// Runs a state mutation while holding the shared lock.
    template <typename Mutator>
    void update(Mutator&& mutate) {
        SharedLock::Guard guard(lock_);
        mutate(data_);
    }

    /// Copies the complete internal state while holding the shared lock.
    Data read() const {
        SharedLock::Guard guard(lock_);
        return data_;
    }

    Data data_;
    mutable SharedLock lock_;
};

}  // namespace kcan
