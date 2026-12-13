/*
 * Hardware-independent four-row telemetry readout.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/freshness.h"
#include "kcan/protocol.h"

#include <cstddef>
#include <cstdint>

namespace kcan::modules {

using ReadoutValue = kcan::ReadoutValue;

enum class ReadoutUnit : std::uint8_t {
    Metres,
    Kilometres,
    MetresPerSecond,
    KilometresPerSecond,
    Seconds,
    Kiloseconds,
    Megaseconds,
    None,
};

enum class ReadoutState : std::uint8_t {
    Available,
    Unavailable,
    Overflow,
};

struct ReadoutRow {
    char label[5] = {};
    char digits[9] = {};
    // Decimal point follows this digit position (0..7), or -1 if absent.
    int decimal_after = -1;
    ReadoutUnit unit = ReadoutUnit::None;
    ReadoutState state = ReadoutState::Unavailable;
};

class ReadoutModule {
public:
    static constexpr std::size_t kRows = 4;
    static constexpr std::uint32_t kDataTimeoutMs = 3000;

    /// Select a value for a row; duplicate selections are allowed.
    /// Return false without changing selection for an invalid row or value.
    bool select(std::size_t row, ReadoutValue value);
    /// Advance the row's selection in enum order, wrapping at the end.
    /// Return false for an invalid row.
    bool next_selection(std::size_t row);
    /// Move the row's selection backward in enum order, wrapping at the start.
    /// Return false for an invalid row.
    bool previous_selection(std::size_t row);
    /// Return the row's selection, or Count for an invalid row.
    ReadoutValue selection(std::size_t row) const;

    /// Store and timestamp a finite measurement in metres, metres/second, or
    /// seconds, using the reference frame indicated by value.
    /// Reject invalid values and negative measurements for unsigned quantities
    /// without changing an earlier measurement; this bypasses scene gating.
    bool update(ReadoutValue value, double measurement, std::uint32_t now_ms);
    /// Consume scene status or Flight-only readout telemetry.
    /// Scene changes and Unknown clear cached measurements; repeated known
    /// scenes preserve them. Unavailable readings invalidate their value, as
    /// do decoded readings rejected by update. Return false for rejected,
    /// malformed, or unrelated frames.
    bool on_frame(const kcan::Frame& frame, std::uint32_t now_ms);
    /// Mark a measurement unavailable without changing its stored numeric value.
    /// Return false for an invalid value.
    bool invalidate(ReadoutValue value);
    /// Mark all measurements unavailable, retaining selections and scene.
    void clear();
    /// Format a selected row at now_ms, returning false for an invalid index
    /// without modifying out. Unseen or three-second-old readings are
    /// unavailable; values that do not fit eight digits report overflow.
    bool row(std::size_t index, std::uint32_t now_ms, ReadoutRow& out) const;

private:
    static constexpr std::size_t kValueCount =
        static_cast<std::size_t>(ReadoutValue::Count);

    struct Measurement {
        double value = 0.0;
        kcan::SignalFreshness age{kDataTimeoutMs, kDataTimeoutMs};
    };

    ReadoutValue selected_[kRows] = {
        ReadoutValue::GroundAltitude, ReadoutValue::OrbitalSpeed,
        ReadoutValue::SurfaceSpeed, ReadoutValue::MissionTime,
    };
    Measurement measurements_[kValueCount]{};
    bool scene_known_ = false;
    kcan::Scene scene_ = kcan::Scene::SpaceCenter;
};

}  // namespace kcan::modules
