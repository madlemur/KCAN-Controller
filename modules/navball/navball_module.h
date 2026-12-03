/*
 * MCU-independent KCAN navball module interface.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstddef>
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
    bool scene_received() const;
    bool navball_status_received() const;

    // True for the identifiers this module consumes: scene changes, the
    // navball status signal, and the five navball marker vectors. Receivers can
    // use this to avoid queueing frames the module would ignore.
    static bool uses_identifier(const kcan::Identifier& identifier);

    // Call outside the CAN receive path so display I/O cannot block reception.
    void render();
    void set_can_link_stale(bool stale);

private:
    static constexpr std::size_t kMarkerCount = 5;

    struct MarkerState {
        kcan::NormalizedVector3 direction;
        bool available;
    };

    // Everything received during Flight; reset as a unit on any scene change.
    // Only the navball status (SAS, RCS, target) and the direction markers are
    // used; altitude, speed, vertical speed, delta-v and stage are not decoded.
    struct FlightData {
        kcan::NavballStatus status{};
        bool has_status = false;
        MarkerState markers[kMarkerCount]{};
    };

    struct Sphere {
        std::int16_t center_x;
        std::int16_t center_y;
        std::int16_t radius;
    };

    bool on_vector_frame(const kcan::Frame& frame);
    void draw_scene_placeholder();

    void draw_sphere(const Sphere& sphere);
    void draw_heading_ticks(const Sphere& sphere);
    void draw_pitch_ticks(const Sphere& sphere);
    void draw_markers(const Sphere& sphere);
    void draw_status_pills(const Sphere& sphere);
    void draw_arc_pill(const Sphere& sphere, float angle_degrees,
                       const char* text, NavballPillStyle style,
                       std::int16_t rotation_degrees);

    NavballDisplay& display_;
    FlightData flight_{};
    kcan::Scene active_scene_ = kcan::Scene::SpaceCenter;
    bool scene_known_ = false;
    bool can_link_stale_ = false;
    bool flight_active_ = false;
};

}  // namespace kcan::modules
