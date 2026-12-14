/*
 * Hardware-independent four-row telemetry readout.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "readout_module.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace kcan::modules {
namespace {

enum class Dimension { Distance, Speed, Time };

struct ValueInfo {
    const char* label;
    Dimension dimension;
    bool signed_value;
};

constexpr ValueInfo kValues[] = {
    {"AGL ", Dimension::Distance, true},
    {"ORBT", Dimension::Speed, false},
    {"SURF", Dimension::Speed, false},
    {"MET ", Dimension::Time, false},
    {"AP  ", Dimension::Distance, true},
    {"PE  ", Dimension::Distance, true},
    {"TSPD", Dimension::Speed, false},
    {"NODE", Dimension::Time, true},
    {"ASL ", Dimension::Distance, true},
    {"DIST", Dimension::Distance, false},
};

/// Check whether a value indexes the measurement and metadata arrays.
bool valid_value(ReadoutValue value) {
    return static_cast<std::size_t>(value) <
           static_cast<std::size_t>(ReadoutValue::Count);
}

/// Scale and right-align a finite measurement with up to two decimal places.
/// Set the unit before formatting; failure may leave partial output changes.
bool format_value(double value, Dimension dimension, ReadoutRow& out) {
    double scaled = value;
    const double magnitude = std::fabs(value);
    if (dimension == Dimension::Time) {
        if (value < 0.0) return false;
        if (!std::isfinite(magnitude) ||
            magnitude > 99999.0 * 24.0 * 60.0 * 60.0) {
            return false;
        }
        const unsigned long long total_seconds =
            static_cast<unsigned long long>(magnitude);
        char formatted[32];
        int length;
        if (total_seconds >= 24ULL * 60ULL * 60ULL) {
            const unsigned long long days = total_seconds / (24ULL * 60ULL * 60ULL);
            if (days > 99999ULL) return false;
            const unsigned long long hours =
                (total_seconds / (60ULL * 60ULL)) % 24ULL;
            out.unit = ReadoutUnit::DaysHours;
            length = std::snprintf(formatted, sizeof(formatted),
                                   "%05llu-%02llu", days, hours);
        } else {
            const unsigned long long hours = total_seconds / (60ULL * 60ULL);
            const unsigned long long minutes =
                (total_seconds / 60ULL) % 60ULL;
            const unsigned long long seconds = total_seconds % 60ULL;
            out.unit = ReadoutUnit::HoursMinutesSeconds;
            length = std::snprintf(formatted, sizeof(formatted),
                                   "%02llu-%02llu-%02llu",
                                   hours, minutes, seconds);
        }
        if (length != 8) return false;
        std::memset(out.digits, ' ', 8);
        out.digits[8] = '\0';
        std::memcpy(out.digits, formatted, 8);
        return true;
    } else {
        const bool kilo = magnitude >= 1000.0;
        if (kilo) scaled /= 1000.0;
        out.unit = dimension == Dimension::Speed
                       ? (kilo ? ReadoutUnit::KilometresPerSecond
                               : ReadoutUnit::MetresPerSecond)
                       : (kilo ? ReadoutUnit::Kilometres
                               : ReadoutUnit::Metres);
    }

    // Reject very large values before formatting into a fixed-size buffer.
    if (std::fabs(scaled) >= 100000000.0) return false;
    char formatted[32];
    for (int decimals = 2; decimals >= 0; --decimals) {
        const int length = std::snprintf(
            formatted, sizeof(formatted), "%.*f", decimals, scaled);
        if (length < 0 || static_cast<std::size_t>(length) >= sizeof(formatted)) {
            return false;
        }
        const int glyphs = length - (decimals > 0 ? 1 : 0);
        if (glyphs > 8) continue;

        std::memset(out.digits, ' ', 8);
        out.digits[8] = '\0';
        int position = 8 - glyphs;
        for (int i = 0; i < length; ++i) {
            if (formatted[i] == '.') {
                out.decimal_after = position - 1;
            } else {
                out.digits[position++] = formatted[i];
            }
        }
        return true;
    }
    return false;
}

}  // namespace

bool ReadoutModule::select(std::size_t row, ReadoutValue value) {
    if (row >= kRows || !valid_value(value)) return false;
    selected_[row] = value;
    return true;
}

bool ReadoutModule::next_selection(std::size_t row) {
    if (row >= kRows) return false;
    const std::size_t current = static_cast<std::size_t>(selected_[row]);
    selected_[row] = static_cast<ReadoutValue>((current + 1) % kValueCount);
    return true;
}

bool ReadoutModule::previous_selection(std::size_t row) {
    if (row >= kRows) return false;
    const std::size_t current = static_cast<std::size_t>(selected_[row]);
    selected_[row] = static_cast<ReadoutValue>(
        (current + kValueCount - 1) % kValueCount);
    return true;
}

ReadoutValue ReadoutModule::selection(std::size_t row) const {
    return row < kRows ? selected_[row] : ReadoutValue::Count;
}

bool ReadoutModule::update(ReadoutValue value, double measurement,
                           std::uint32_t now_ms) {
    if (!valid_value(value) || !std::isfinite(measurement)) return false;
    const std::size_t index = static_cast<std::size_t>(value);
    if (!kValues[index].signed_value && measurement < 0.0) return false;
    measurements_[index].value = measurement;
    measurements_[index].age.mark(now_ms);
    return true;
}

bool ReadoutModule::on_frame(const kcan::Frame& frame, std::uint32_t now_ms) {
    kcan::SceneStatus status{};
    if (kcan::decode_scene_status(frame, status)) {
        const bool known = status.scene != kcan::Scene::Unknown;
        if (!known || !scene_known_ || scene_ != status.scene) {
            clear();
        }
        scene_known_ = known;
        scene_ = status.scene;
        return true;
    }

    if (!scene_known_ || !kcan::is_flight_scene(scene_)) {
        return false;
    }
    kcan::ReadoutTelemetry reading{};
    if (kcan::decode_readout_telemetry(frame, reading)) {
        if (!reading.available) return invalidate(reading.value);
        if (!update(reading.value, reading.measurement, now_ms)) {
            invalidate(reading.value);
            return false;
        }
        return true;
    }
    return false;
}

bool ReadoutModule::invalidate(ReadoutValue value) {
    if (!valid_value(value)) return false;
    measurements_[static_cast<std::size_t>(value)].age.reset();
    return true;
}

void ReadoutModule::clear() {
    for (Measurement& measurement : measurements_) measurement.age.reset();
}

bool ReadoutModule::row(std::size_t index, std::uint32_t now_ms,
                        ReadoutRow& out) const {
    if (index >= kRows) return false;
    out = {};
    std::memset(out.digits, ' ', 8);
    out.digits[8] = '\0';
    const std::size_t value_index = static_cast<std::size_t>(selected_[index]);
    const ValueInfo& info = kValues[value_index];
    std::memcpy(out.label, info.label, 4);
    const Measurement& measurement = measurements_[value_index];
    if (measurement.age.state(now_ms) == kcan::Freshness::Alarm) return true;
    out.state = format_value(measurement.value, info.dimension, out)
                    ? ReadoutState::Available : ReadoutState::Overflow;
    return true;
}

}  // namespace kcan::modules
