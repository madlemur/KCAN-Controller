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

enum class ReadoutValue : std::uint8_t {
    GroundAltitude,
    OrbitalSpeed,
    SurfaceSpeed,
    MissionTime,
    Apoapsis,
    Periapsis,
    TargetSpeed,
    ManeuverTime,
    SeaLevelAltitude,
    TargetDistance,
    Count,
};

enum class ReadoutUnit : std::uint8_t {
    Metres,
    Kilometres,
    MetresPerSecond,
    KilometresPerSecond,
    Seconds,
    Kiloseconds,
    Megaseconds,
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
    ReadoutUnit unit = ReadoutUnit::Metres;
    ReadoutState state = ReadoutState::Unavailable;
};

class ReadoutModule {
public:
    static constexpr std::size_t kRows = 4;
    static constexpr std::uint32_t kDataTimeoutMs = 3000;

    // Selection is local to this module; duplicate selections are allowed.
    bool select(std::size_t row, ReadoutValue value);
    ReadoutValue selection(std::size_t row) const;

    // Measurements are in metres, metres/second, or seconds, respectively.
    // The adapter must supply the specific reference frame indicated by value.
    bool update(ReadoutValue value, double measurement, std::uint32_t now_ms);
    // Consumes scene and existing vessel telemetry frames.
    bool on_frame(const kcan::Frame& frame, std::uint32_t now_ms);
    bool invalidate(ReadoutValue value);
    void clear();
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
