/*
 * Table of the controller's periodic flight frames.
 *
 * One row per frame (or per family of frames) gives its snapshot group, its
 * period and an encoder that reads a FlightSnapshot. Periodic transmission
 * and snapshot replies both walk this table, so a new periodic frame is one
 * row.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "can/flight_state.h"
#include "kcan/protocol.h"

#include <cstddef>
#include <cstdint>
#include <iterator>

namespace kcan {

enum class EncodeResult : std::uint8_t {
    Skip,     // Source values are missing or expired; send nothing.
    Encoded,  // The frame is ready to send.
    Error,    // The values could not be encoded.
};

using SignalEncoder = EncodeResult (*)(const FlightSnapshot& snapshot,
                                       std::size_t instance, Frame& frame);

struct PeriodicSignal {
    const char* send_error;  // Log text when transmission fails.
    SnapshotGroup group;
    std::uint32_t period_ms;
    std::size_t instances;   // Frames in the family, e.g. one per marker.
    SignalEncoder encode;
};

namespace periodic_signals_detail {

constexpr std::uint32_t kFlightPeriodMs = 250;

/// Converts a protocol encoder's boolean result to a row encoding result.
inline EncodeResult result(bool encoded) {
    return encoded ? EncodeResult::Encoded : EncodeResult::Error;
}

/// Encodes combined flight values only when altitude and vertical speed are fresh.
inline EncodeResult encode_flight_readout_row(const FlightSnapshot& snapshot,
                                              std::size_t, Frame& frame) {
    if (!snapshot.altitude_fresh || !snapshot.vertical_speed_fresh) {
        return EncodeResult::Skip;
    }
    return result(encode_navball_flight_readout(
        {snapshot.altitude_cm, snapshot.vertical_speed_cm_per_s}, frame));
}

/// Encodes navball status only when all status fields are fresh.
inline EncodeResult encode_navball_status_row(const FlightSnapshot& snapshot,
                                              std::size_t, Frame& frame) {
    if (!snapshot.navball_status_fresh) {
        return EncodeResult::Skip;
    }
    const NavballStatus status = {
        (snapshot.navball_flags & 1U) != 0,
        (snapshot.navball_flags & 2U) != 0,
        (snapshot.navball_flags & 4U) != 0,
    };
    return result(encode_navball_status(status, frame));
}

/// Encodes an available marker; skips missing or out-of-range instances.
inline EncodeResult encode_navball_marker_row(const FlightSnapshot& snapshot,
                                              std::size_t instance,
                                              Frame& frame) {
    if (instance >= kNavballMarkerCount ||
        !snapshot.navball_markers[instance].available) {
        return EncodeResult::Skip;
    }
    return result(encode_vector3(kNavballMarkerSignalIds[instance],
                                 snapshot.navball_markers[instance].direction,
                                 frame));
}

/// Encodes the vessel-attitude quaternion when it is fresh.
inline EncodeResult encode_navball_attitude_row(
    const FlightSnapshot& snapshot, std::size_t, Frame& frame) {
    if (!snapshot.navball_attitude_fresh) {
        return EncodeResult::Skip;
    }
    return result(encode_quaternion(kNavballVesselAttitudeSignalId,
                                    snapshot.navball_attitude, frame));
}

/// Converts fresh delta-v from centimetres per second and encodes it.
inline EncodeResult encode_maneuver_delta_v_row(const FlightSnapshot& snapshot,
                                                std::size_t, Frame& frame) {
    if (!snapshot.maneuver_delta_v_fresh) {
        return EncodeResult::Skip;
    }
    const NavballManeuverDeltaV delta_v = {
        static_cast<float>(snapshot.maneuver_delta_v_cm_per_s) / 100.0f,
    };
    return result(encode_navball_maneuver_delta_v(delta_v, frame));
}

/// Encodes the stage when its source value is fresh.
inline EncodeResult encode_stage_row(const FlightSnapshot& snapshot,
                                     std::size_t, Frame& frame) {
    if (!snapshot.stage_fresh) {
        return EncodeResult::Skip;
    }
    return result(encode_navball_stage({snapshot.stage}, frame));
}

/// Encodes a readout slot, including unavailable readings; rejects an invalid index.
inline EncodeResult encode_readout_row(const FlightSnapshot& snapshot,
                                       std::size_t instance, Frame& frame) {
    if (instance >= kReadoutValueCount) return EncodeResult::Error;
    ReadoutTelemetry value = snapshot.readout[instance];
    value.value = static_cast<ReadoutValue>(instance);
    return result(encode_readout_telemetry(value, frame));
}

inline constexpr PeriodicSignal kTable[] = {
    {"Failed to send navball flight readout", SnapshotGroup::Flight,
     kFlightPeriodMs, 1, encode_flight_readout_row},
    {"Failed to send navball status", SnapshotGroup::Navball,
     kFlightPeriodMs, 1, encode_navball_status_row},
    {"Failed to send navball direction", SnapshotGroup::Navball,
     kFlightPeriodMs, kNavballMarkerCount, encode_navball_marker_row},
    {"Failed to send navball attitude", SnapshotGroup::Navball,
     kFlightPeriodMs, 1, encode_navball_attitude_row},
    {"Failed to send maneuver delta-v", SnapshotGroup::Maneuver,
     kFlightPeriodMs, 1, encode_maneuver_delta_v_row},
    {"Failed to send current stage", SnapshotGroup::Maneuver,
     kFlightPeriodMs, 1, encode_stage_row},
    {"Failed to send readout telemetry", SnapshotGroup::Flight,
     kFlightPeriodMs, kReadoutValueCount, encode_readout_row},
};

}  // namespace periodic_signals_detail

// Walks the table, tracking when each row last went out.
class PeriodicSignalSender {
public:
    /// Reports whether at least one row is due without loading a snapshot.
    bool any_due(std::uint32_t now_ms) const {
        std::size_t row = 0;
        for (const PeriodicSignal& signal : periodic_signals_detail::kTable) {
            if (is_due(row++, signal, now_ms)) {
                return true;
            }
        }
        return false;
    }

    /// Emits all due rows and returns false if any value could not be encoded.
    /// Marks each row sent before encoding, even when it is skipped or fails.
    /// emit(frame, send_error) handles transmission; its return value is ignored.
    template <typename Emit>
    bool send_due(const FlightSnapshot& snapshot, std::uint32_t now_ms,
                  Emit&& emit) {
        bool ok = true;
        const auto& table = periodic_signals_detail::kTable;
        for (std::size_t row = 0; row < std::size(table); ++row) {
            const PeriodicSignal& signal = table[row];
            if (!is_due(row, signal, now_ms)) {
                continue;
            }
            sent_[row] = true;
            last_sent_ms_[row] = now_ms;
            ok = send_row(signal, snapshot, emit) && ok;
        }
        return ok;
    }

    /// Emits rows in group immediately without changing periodic timing.
    /// Returns false for encoding errors; the emitter handles transmission errors.
    template <typename Emit>
    static bool send_group(const FlightSnapshot& snapshot,
                           SnapshotGroup group, Emit&& emit) {
        bool ok = true;
        for (const PeriodicSignal& signal : periodic_signals_detail::kTable) {
            if (signal.group == group) {
                ok = send_row(signal, snapshot, emit) && ok;
            }
        }
        return ok;
    }

private:
    /// Reports whether a row has never been sent or its period has elapsed.
    bool is_due(std::size_t row, const PeriodicSignal& signal,
                std::uint32_t now_ms) const {
        return !sent_[row] || now_ms - last_sent_ms_[row] >= signal.period_ms;
    }

    /// Encodes each instance, emitting successful frames and accumulating errors.
    template <typename Emit>
    static bool send_row(const PeriodicSignal& signal,
                         const FlightSnapshot& snapshot, Emit& emit) {
        bool ok = true;
        for (std::size_t instance = 0; instance < signal.instances;
             ++instance) {
            Frame frame{};
            switch (signal.encode(snapshot, instance, frame)) {
                case EncodeResult::Encoded:
                    emit(frame, signal.send_error);
                    break;
                case EncodeResult::Error:
                    ok = false;
                    break;
                case EncodeResult::Skip:
                    break;
            }
        }
        return ok;
    }

    bool sent_[std::size(periodic_signals_detail::kTable)] = {};
    std::uint32_t last_sent_ms_[std::size(periodic_signals_detail::kTable)] = {};
};

}  // namespace kcan
