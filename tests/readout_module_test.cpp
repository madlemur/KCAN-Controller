/*
 * Tests for the hardware-independent telemetry readout.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "readout_module.h"
#include "max7219.h"
#include "legend.h"
#include "demo.h"

#include <cassert>
#include <cstring>
#include <limits>

using namespace kcan::modules;

/// Check selection, freshness, scene gating, formatting, display encoding,
/// demo updates, and legend initialization retries.
int main() {
    ReadoutModule module;
    ReadoutRow row;
    assert(module.selection(0) == ReadoutValue::GroundAltitude);
    assert(module.selection(1) == ReadoutValue::OrbitalSpeed);
    assert(module.selection(2) == ReadoutValue::SurfaceSpeed);
    assert(module.selection(3) == ReadoutValue::MissionTime);
    assert(module.row(0, 0, row));
    assert(row.state == ReadoutState::Unavailable);
    assert(row.unit == ReadoutUnit::None);
    assert(std::strcmp(row.label, "AGL ") == 0);

    assert(module.previous_selection(0));
    assert(module.selection(0) == ReadoutValue::TargetDistance);
    assert(module.next_selection(0));
    assert(module.selection(0) == ReadoutValue::GroundAltitude);
    assert(!module.next_selection(4));
    assert(!module.previous_selection(4));

    assert(module.update(ReadoutValue::GroundAltitude, 1234.5, 100));
    assert(module.row(0, 100, row));
    assert(row.state == ReadoutState::Available);
    assert(row.unit == ReadoutUnit::Kilometres);
    assert(std::strcmp(row.digits, "     123") == 0);
    assert(row.decimal_after == 5);
    assert(module.row(0, 3100, row));
    assert(row.state == ReadoutState::Unavailable);

    assert(module.select(0, ReadoutValue::Periapsis));
    assert(module.update(ReadoutValue::Periapsis, -125.25, 0xfffffff0U));
    assert(module.row(0, 10, row));
    assert(std::strcmp(row.digits, "  -12525") == 0);
    assert(row.decimal_after == 5);

    assert(module.select(3, ReadoutValue::Periapsis));
    assert(module.row(3, 10, row));
    assert(std::strcmp(row.label, "PE  ") == 0);
    assert(std::strcmp(row.digits, "  -12525") == 0);

    assert(module.select(1, ReadoutValue::ManeuverTime));
    assert(module.update(ReadoutValue::ManeuverTime, -1500, 50));
    assert(module.row(1, 50, row));
    assert(row.state == ReadoutState::Overflow);

    assert(module.update(ReadoutValue::ManeuverTime, 3661, 50));
    assert(module.row(1, 50, row));
    assert(row.state == ReadoutState::Available);
    assert(row.unit == ReadoutUnit::HoursMinutesSeconds);
    assert(std::strcmp(row.digits, "01-01-01") == 0);

    assert(module.update(ReadoutValue::ManeuverTime, 90061, 50));
    assert(module.row(1, 50, row));
    assert(row.state == ReadoutState::Available);
    assert(row.unit == ReadoutUnit::DaysHours);
    assert(std::strcmp(row.digits, "00001-01") == 0);

    assert(module.select(3, ReadoutValue::OrbitalSpeed));
    assert(module.update(ReadoutValue::OrbitalSpeed, 2500, 50));
    assert(module.row(3, 50, row));
    assert(row.unit == ReadoutUnit::KilometresPerSecond);
    assert(std::strcmp(row.digits, "     250") == 0);

    assert(module.select(2, ReadoutValue::TargetDistance));
    assert(!module.update(ReadoutValue::TargetDistance, -1, 50));
    assert(!module.update(ReadoutValue::TargetDistance,
                          std::numeric_limits<double>::quiet_NaN(), 50));
    assert(module.update(ReadoutValue::TargetDistance, 1e15, 50));
    assert(module.row(2, 50, row));
    assert(row.state == ReadoutState::Overflow);
    assert(module.invalidate(ReadoutValue::TargetDistance));
    assert(module.row(2, 50, row));
    assert(row.state == ReadoutState::Unavailable);
    assert(row.unit == ReadoutUnit::None);

    assert(!module.select(4, ReadoutValue::MissionTime));
    assert(!module.select(0, ReadoutValue::Count));
    assert(!module.row(4, 50, row));
    assert(module.selection(4) == ReadoutValue::Count);
    module.clear();
    assert(module.row(1, 50, row));
    assert(row.state == ReadoutState::Unavailable);

    ReadoutModule receiver;
    kcan::Frame frame{};
    assert(kcan::encode_readout_telemetry(
        {ReadoutValue::SurfaceSpeed, 25.0, true}, frame));
    assert(!receiver.on_frame(frame, 100));
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    assert(receiver.on_frame(frame, 100));
    assert(kcan::encode_readout_telemetry(
        {ReadoutValue::SurfaceSpeed, 25.0, true}, frame));
    assert(receiver.on_frame(frame, 100));
    assert(receiver.row(2, 100, row));
    assert(row.unit == ReadoutUnit::MetresPerSecond);
    assert(std::strcmp(row.digits, "    2500") == 0);
    assert(receiver.select(0, ReadoutValue::SeaLevelAltitude));
    assert(kcan::encode_readout_telemetry(
        {ReadoutValue::SeaLevelAltitude, 1234.5, true}, frame));
    assert(receiver.on_frame(frame, 100));
    assert(receiver.row(0, 100, row));
    assert(row.unit == ReadoutUnit::Kilometres);
    assert(std::strcmp(row.digits, "     123") == 0);
    for (std::size_t i = 0; i < kcan::kReadoutValueCount; ++i) {
        const auto value = static_cast<ReadoutValue>(i);
        const double measurement = value == ReadoutValue::Periapsis ? -42.5 : 42.5;
        assert(kcan::encode_readout_telemetry({value, measurement, true}, frame));
        kcan::ReadoutTelemetry decoded{};
        assert(kcan::decode_readout_telemetry(frame, decoded));
        assert(decoded.value == value && decoded.available &&
               decoded.measurement == measurement);
        assert(receiver.select(0, value));
        assert(receiver.on_frame(frame, 110));
        assert(receiver.row(0, 110, row));
        assert(row.state == ReadoutState::Available);
        assert(kcan::encode_readout_telemetry({value, 0, false}, frame));
        assert(receiver.on_frame(frame, 120));
        assert(receiver.row(0, 120, row));
        assert(row.state == ReadoutState::Unavailable);
    }
    assert(receiver.select(0, ReadoutValue::SeaLevelAltitude));
    frame = {0x08010001U, 8, {}};
    assert(!receiver.on_frame(frame, 130));
    assert(receiver.row(0, 130, row));
    assert(row.state == ReadoutState::Unavailable);
    assert(kcan::encode_readout_telemetry(
        {ReadoutValue::SeaLevelAltitude, -20.0, true}, frame));
    assert(receiver.on_frame(frame, 150));
    assert(kcan::encode_readout_telemetry(
        {ReadoutValue::Periapsis, -1.0, true}, frame));
    const std::uint8_t expected[] = {0, 0, 0, 0, 0, 0, 0xf0, 0xbf};
    assert(std::memcmp(frame.data, expected, sizeof(expected)) == 0);
    kcan::ReadoutTelemetry decoded{};
    frame.length = 7;
    assert(!kcan::decode_readout_telemetry(frame, decoded));
    assert(!kcan::encode_readout_telemetry(
        {ReadoutValue::Periapsis, std::numeric_limits<double>::quiet_NaN(), true},
        frame));
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    assert(receiver.on_frame(frame, 200));
    assert(receiver.row(0, 200, row));
    assert(row.state == ReadoutState::Available);
    assert(kcan::encode_scene_status({kcan::Scene::Unknown}, frame));
    assert(receiver.on_frame(frame, 200));
    assert(receiver.row(0, 200, row));
    assert(row.state == ReadoutState::Unavailable);
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    assert(receiver.on_frame(frame, 200));
    assert(receiver.row(0, 200, row));
    assert(row.state == ReadoutState::Unavailable);
    assert(kcan::encode_readout_telemetry(
        {ReadoutValue::SeaLevelAltitude, -20.0, true}, frame));
    assert(receiver.on_frame(frame, 200));
    assert(kcan::encode_scene_status({kcan::Scene::SpaceCenter}, frame));
    assert(receiver.on_frame(frame, 200));
    assert(receiver.row(0, 200, row));
    assert(row.state == ReadoutState::Unavailable);

    ReadoutModule display_module;
    assert(display_module.update(ReadoutValue::GroundAltitude, 1234.5, 0));
    assert(display_module.update(ReadoutValue::OrbitalSpeed, 12.34, 0));
    assert(display_module.update(ReadoutValue::MissionTime, 1e15, 0));
    ReadoutRow rows[ReadoutModule::kRows];
    for (std::size_t i = 0; i < ReadoutModule::kRows; ++i) {
        assert(display_module.row(i, 0, rows[i]));
    }
    std::uint8_t command[kMax7219ChainBytes];
    assert(max7219_digit_command(rows, 0, command));
    const std::uint8_t rightmost[] = {1, 0x0a, 1, 0x0f, 1, 4, 1, 3};
    assert(std::memcmp(command, rightmost, sizeof(command)) == 0);
    assert(max7219_digit_command(rows, 2, command));
    const std::uint8_t decimal[] = {3, 0x0a, 3, 0x0f, 3, 0x82, 3, 0x81};
    assert(std::memcmp(command, decimal, sizeof(command)) == 0);
    assert(max7219_digit_command(rows, 7, command));
    const std::uint8_t leftmost[] = {8, 0x0a, 8, 0x0f, 8, 0x0f, 8, 0x0f};
    assert(std::memcmp(command, leftmost, sizeof(command)) == 0);
    assert(display_module.select(2, ReadoutValue::Periapsis));
    assert(display_module.update(ReadoutValue::Periapsis, -125.25, 0));
    assert(display_module.row(2, 0, rows[2]));
    assert(max7219_digit_command(rows, 5, command));
    assert(command[3] == 0x0a);
    assert(display_module.row(0, 3000, rows[0]));
    assert(max7219_digit_command(rows, 2, command));
    assert(command[7] == 0x0f);
    assert(!max7219_digit_command(rows, 8, command));
    rows[1].digits[7] = '?';
    assert(!max7219_digit_command(rows, 0, command));
    assert(max7219_broadcast_command(0x0b, 7, command));
    const std::uint8_t broadcast[] = {0x0b, 7, 0x0b, 7, 0x0b, 7, 0x0b, 7};
    assert(std::memcmp(command, broadcast, sizeof(command)) == 0);

    assert(display_module.update(ReadoutValue::GroundAltitude, 123.45, 4000));
    assert(display_module.update(ReadoutValue::OrbitalSpeed, 42, 4000));
    assert(display_module.row(0, 4000, rows[0]));
    assert(display_module.row(1, 4000, rows[1]));
    assert(max7219_digit_command(rows, 2, command, 1));
    assert(command[0] == 3 && command[1] == (0x80 | 3));
    assert(max7219_digit_command(rows, 2, command, 2));
    assert(command[0] == 3 && command[1] == (0x80 | 2));
    assert(command[2] == 3 && command[3] == (0x80 | 3));
    assert(max7219_broadcast_command(0x0a, 3, command, 1));
    assert(command[0] == 0x0a && command[1] == 3);
    assert(!max7219_digit_command(rows, 0, command, 0));
    assert(!max7219_broadcast_command(0, 0, command, 5));

    std::uint8_t legend[kLegendBytes];
    assert(encode_legend(rows[0].label, legend));
    const std::uint8_t agl[] = {0, 0xf7, 0, 0xbd, 0, 0x38, 0, 0, 0};
    assert(std::memcmp(legend, agl, sizeof(legend)) == 0);
    const char orbit[5] = "ORBT";
    assert(encode_legend(orbit, legend));
    const std::uint8_t orbit_glyphs[] = {0, 0x3f, 0, 0xf3, 0x20,
                                         0x8f, 0x12, 0x01, 0x12};
    assert(std::memcmp(legend, orbit_glyphs, sizeof(legend)) == 0);
    const char unsupported[5] = "Z   ";
    assert(!encode_legend(unsupported, legend));

    ReadoutModule demo;
    const char* labels[] = {"AGL ", "ORBT", "SURF", "MET ", "AP  ",
                            "PE  ", "TSPD", "NODE", "ASL ", "DIST"};
    for (std::size_t i = 0; i < kcan::kReadoutValueCount; ++i) {
        const auto elapsed = static_cast<std::uint32_t>(i * 5000);
        assert(update_readout_demo(demo, elapsed, elapsed));
        for (std::size_t j = 0; j < ReadoutModule::kRows; ++j) {
            assert(demo.row(j, elapsed, row));
            assert(row.state == ReadoutState::Available);
            assert(std::strcmp(row.label, labels[(i + j) % kcan::kReadoutValueCount]) == 0);
            assert(encode_legend(row.label, legend));
        }
    }
    assert(update_readout_demo(demo, 0, 0xfffffff0U));
    assert(demo.row(0, 0xfffffff0U, row));
    char initial_digits[sizeof(row.digits)];
    std::memcpy(initial_digits, row.digits, sizeof(initial_digits));
    assert(update_readout_demo(demo, 100, 84));
    assert(demo.row(0, 84, row));
    assert(std::strcmp(row.digits, initial_digits) != 0);
    assert(update_readout_demo(demo, 50000, 50000));
    assert(demo.selection(0) == ReadoutValue::GroundAltitude);

    int attempts = 0;
    int waits = 0;
    /// Verify the retry delay and count waits without sleeping.
    const auto wait = [&waits](std::uint32_t ms) {
        assert(ms == 1500);
        ++waits;
    };
    /// Succeed immediately while checking the attempt number.
    assert(retry_legend_init([&attempts](int number) {
        assert(number == ++attempts);
        return 0;
    }, wait) == 0);
    assert(attempts == 1 && waits == 0);
    attempts = waits = 0;
    /// Succeed on the second numbered attempt.
    assert(retry_legend_init([&attempts](int number) {
        assert(number == ++attempts);
        return attempts == 2 ? 0 : 7;
    }, wait) == 0);
    assert(attempts == 2 && waits == 1);
    attempts = waits = 0;
    /// Fail every numbered attempt to exercise exhaustion.
    assert(retry_legend_init([&attempts](int number) {
        assert(number == ++attempts);
        return 7;
    }, wait) == 7);
    assert(attempts == 3 && waits == 2);
}
