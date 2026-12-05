/*
 * Table of the controller's periodic flight frames.
 *
 * One row per frame (or per family of frames) gives its snapshot group, its
 * period and an encoder that reads a FlightSnapshot. Periodic transmission
 * and snapshot replies both walk this table, so a new periodic frame is one
 * row. The optional KCAN_FEATURE_* flags are applied here, and only here.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "can/flight_state.h"
#include "kcan/protocol.h"

#include <cstddef>
#include <cstdint>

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
    SignalEncoder encode;    // nullptr ends the table.
};

namespace periodic_signals_detail {

constexpr std::uint32_t kFlightPeriodMs = 250;

inline EncodeResult result(bool encoded) {
    return encoded ? EncodeResult::Encoded : EncodeResult::Error;
}

// Combined frames are sent only when every field they carry is fresh.
inline EncodeResult encode_telemetry_row(const FlightSnapshot& snapshot,
                                         std::size_t, Frame& frame) {
    if (!snapshot.altitude_fresh || !snapshot.speed_fresh) {
        return EncodeResult::Skip;
    }
    return result(encode_telemetry(
        {snapshot.altitude_cm, snapshot.speed_cm_per_s}, frame));
}

inline EncodeResult encode_flight_readout_row(const FlightSnapshot& snapshot,
                                              std::size_t, Frame& frame) {
    if (!snapshot.altitude_fresh || !snapshot.vertical_speed_fresh) {
        return EncodeResult::Skip;
    }
    return result(encode_navball_flight_readout(
        {snapshot.altitude_cm, snapshot.vertical_speed_cm_per_s}, frame));
}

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

inline EncodeResult encode_stage_row(const FlightSnapshot& snapshot,
                                     std::size_t, Frame& frame) {
    if (!snapshot.stage_fresh) {
        return EncodeResult::Skip;
    }
    return result(encode_navball_stage({snapshot.stage}, frame));
}

inline EncodeResult encode_readout_row(const FlightSnapshot& snapshot,
                                       std::size_t instance, Frame& frame) {
    if (instance >= kReadoutValueCount) return EncodeResult::Error;
    ReadoutTelemetry value = snapshot.readout[instance];
    value.value = static_cast<ReadoutValue>(instance);
    return result(encode_readout_telemetry(value, frame));
}

}  // namespace periodic_signals_detail

// Ends with a row whose encoder is nullptr so the table is never empty, even
// with every optional feature turned off.
inline const PeriodicSignal* periodic_signal_table() {
    using namespace periodic_signals_detail;
    static const PeriodicSignal table[] = {
#ifdef KCAN_FEATURE_FLIGHT_TELEMETRY
        {"Failed to send CAN telemetry", SnapshotGroup::Flight,
         kFlightPeriodMs, 1, encode_telemetry_row},
        {"Failed to send navball flight readout", SnapshotGroup::Flight,
         kFlightPeriodMs, 1, encode_flight_readout_row},
#endif
#ifdef KCAN_FEATURE_NAVBALL
        {"Failed to send navball status", SnapshotGroup::Navball,
         kFlightPeriodMs, 1, encode_navball_status_row},
        {"Failed to send navball direction", SnapshotGroup::Navball,
         kFlightPeriodMs, kNavballMarkerCount, encode_navball_marker_row},
#endif
#ifdef KCAN_FEATURE_MANEUVER_TELEMETRY
        {"Failed to send maneuver delta-v", SnapshotGroup::Maneuver,
         kFlightPeriodMs, 1, encode_maneuver_delta_v_row},
        {"Failed to send current stage", SnapshotGroup::Maneuver,
         kFlightPeriodMs, 1, encode_stage_row},
#endif
#ifdef KCAN_FEATURE_READOUT
        {"Failed to send readout telemetry", SnapshotGroup::Flight,
         kFlightPeriodMs, kReadoutValueCount, encode_readout_row},
#endif
        {nullptr, SnapshotGroup::Scene, 0, 0, nullptr},
    };
    return table;
}

constexpr std::size_t kMaxPeriodicSignalRows = 8;

// Walks the table, tracking when each row last went out.
class PeriodicSignalSender {
public:
    // True when at least one row is due; lets the caller skip loading a
    // snapshot on most passes.
    bool any_due(std::uint32_t now_ms) const {
        std::size_t row = 0;
        for (const PeriodicSignal* signal = periodic_signal_table();
             signal->encode != nullptr; ++signal, ++row) {
            if (is_due(row, *signal, now_ms)) {
                return true;
            }
        }
        return false;
    }

    // Sends every due row. Returns false if a value could not be encoded.
    // emit is called as emit(const Frame&, const char* send_error).
    template <typename Emit>
    bool send_due(const FlightSnapshot& snapshot, std::uint32_t now_ms,
                  Emit&& emit) {
        bool ok = true;
        std::size_t row = 0;
        for (const PeriodicSignal* signal = periodic_signal_table();
             signal->encode != nullptr; ++signal, ++row) {
            if (!is_due(row, *signal, now_ms)) {
                continue;
            }
            sent_[row] = true;
            last_sent_ms_[row] = now_ms;
            ok = send_row(*signal, snapshot, emit) && ok;
        }
        return ok;
    }

    // Sends every row in a group now, regardless of timing, for snapshot
    // replies. Returns false if a value could not be encoded.
    template <typename Emit>
    static bool send_group(const FlightSnapshot& snapshot,
                           SnapshotGroup group, Emit&& emit) {
        bool ok = true;
        for (const PeriodicSignal* signal = periodic_signal_table();
             signal->encode != nullptr; ++signal) {
            if (signal->group == group) {
                ok = send_row(*signal, snapshot, emit) && ok;
            }
        }
        return ok;
    }

private:
    bool is_due(std::size_t row, const PeriodicSignal& signal,
                std::uint32_t now_ms) const {
        return row < kMaxPeriodicSignalRows &&
               (!sent_[row] || now_ms - last_sent_ms_[row] >= signal.period_ms);
    }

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

    bool sent_[kMaxPeriodicSignalRows] = {};
    std::uint32_t last_sent_ms_[kMaxPeriodicSignalRows] = {};
};

}  // namespace kcan
