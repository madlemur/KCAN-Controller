/*
 * MCU-independent KCAN navball module interface.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>

namespace kcan::modules {

enum class NavballMarker : std::uint8_t {
    Prograde,
    Retrograde,
    Target,
    AntiTarget,
    Maneuver,
};

enum class DisplayColor : std::uint8_t {
    Background,
    Sky,
    Ground,
    Sphere,
    Grid,
    Text,
};

enum class NavballPillStyle : std::uint8_t {
    Inactive,
    SasActive,
    RcsActive,
    Target,
    Warning,
};

class NavballDisplay {
public:
    virtual ~NavballDisplay() = default;

    virtual std::uint16_t width() const = 0;
    virtual std::uint16_t height() const = 0;
    virtual void clear(DisplayColor color) = 0;
    virtual void fill_hemisphere(std::int16_t x, std::int16_t y,
                                 std::int16_t radius, bool upper,
                                 DisplayColor color) = 0;
    virtual void draw_circle(std::int16_t x, std::int16_t y,
                             std::int16_t radius, DisplayColor color) = 0;
    virtual void draw_ellipse(std::int16_t x, std::int16_t y,
                              std::int16_t radius_x,
                              std::int16_t radius_y,
                              DisplayColor color) = 0;
    virtual void draw_line(std::int16_t x0, std::int16_t y0,
                           std::int16_t x1, std::int16_t y1,
                           DisplayColor color) = 0;
    virtual void draw_marker(NavballMarker marker, std::int16_t x,
                             std::int16_t y, bool front_hemisphere) = 0;
    virtual void draw_text(std::int16_t x, std::int16_t y, const char* text,
                           DisplayColor color) = 0;
    virtual void draw_pill(std::int16_t center_x, std::int16_t center_y,
                           const char* text, NavballPillStyle style,
                           std::int16_t angle_degrees) = 0;
    virtual void present() = 0;
};

class NavballModule {
public:
    explicit NavballModule(NavballDisplay& display);

    // Returns true only when a valid frame used by this module was consumed.
    bool on_frame(const kcan::Frame& frame);

    // Call outside the CAN receive path so display I/O cannot block reception.
    void render();
    void set_can_link_stale(bool stale);

private:
    struct MarkerState {
        kcan::NormalizedVector3 direction;
        bool available;
    };

    void clear_flight_data();

    NavballDisplay& display_;
    kcan::Telemetry telemetry_{};
    kcan::NavballStatus status_{};
    kcan::NavballFlightReadout flight_readout_{};
    kcan::NavballManeuverDeltaV maneuver_delta_v_{};
    kcan::NavballStage stage_{};
    bool has_telemetry_ = false;
    bool has_status_ = false;
    bool has_flight_readout_ = false;
    bool has_maneuver_delta_v_ = false;
    bool has_stage_ = false;
    bool can_link_stale_ = false;
    bool flight_active_ = false;
    MarkerState markers_[5]{};
};

}  // namespace kcan::modules
