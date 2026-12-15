/*
 * MCU-independent KCAN navball module interface.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/freshness.h"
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
    /// Destroys the display interface.
    virtual ~NavballDisplay() = default;

    /// Returns display width in pixels.
    virtual std::uint16_t width() const = 0;
    /// Returns display height in pixels.
    virtual std::uint16_t height() const = 0;
    /// Clears the drawing surface to color.
    virtual void clear(DisplayColor color) = 0;
    /// Fills the upper or lower half of a circle.
    virtual void fill_hemisphere(std::int16_t x, std::int16_t y,
                                 std::int16_t radius, bool upper,
                                 DisplayColor color) = 0;
    /// Draws the sky/ground split rotated by vessel attitude.
    /// Implementations may ignore attitude angles and retain a static horizon.
    virtual void fill_horizon(std::int16_t x, std::int16_t y,
                              std::int16_t radius, float pitch,
                              float roll) {
        static_cast<void>(pitch);
        static_cast<void>(roll);
        fill_hemisphere(x, y, radius, true, DisplayColor::Sky);
        fill_hemisphere(x, y, radius, false, DisplayColor::Ground);
    }
    /// Draws a circle outline.
    virtual void draw_circle(std::int16_t x, std::int16_t y,
                             std::int16_t radius, DisplayColor color) = 0;
    /// Draws an ellipse outline.
    virtual void draw_ellipse(std::int16_t x, std::int16_t y,
                              std::int16_t radius_x,
                              std::int16_t radius_y,
                              DisplayColor color) = 0;
    /// Draws a line between two pixel coordinates.
    virtual void draw_line(std::int16_t x0, std::int16_t y0,
                           std::int16_t x1, std::int16_t y1,
                           DisplayColor color) = 0;
    /// Draws a marker, using front_hemisphere to distinguish its depth.
    virtual void draw_marker(NavballMarker marker, std::int16_t x,
                             std::int16_t y, bool front_hemisphere) = 0;
    /// Draws a null-terminated text string.
    virtual void draw_text(std::int16_t x, std::int16_t y, const char* text,
                           DisplayColor color) = 0;
    /// Draws a styled, rotated text pill centered at the given coordinates.
    virtual void draw_pill(std::int16_t center_x, std::int16_t center_y,
                           const char* text, NavballPillStyle style,
                           std::int16_t angle_degrees) = 0;
    /// Presents the completed drawing surface.
    virtual void present() = 0;
};

class NavballModule {
public:
    /// Borrows a display, which must outlive the module.
    explicit NavballModule(NavballDisplay& display);

    /// Consumes scene, status, or marker frames and updates cached state.
    /// Flight data requires a known Flight scene; scene changes clear cached data.
    /// Returns false for invalid or unused frames.
    bool on_frame(const kcan::Frame& frame);

    /// Reports whether an identifier belongs to a supported scene, status, or marker frame.
    /// This filter does not validate the frame payload or current scene.
    static bool uses_identifier(const kcan::Identifier& identifier);

    /// Draws and presents a scene placeholder or the navball.
    /// Call outside the CAN receive path because display I/O may block.
    void render();
    /// Sets the externally measured CAN-link stale flag.
    void set_can_link_stale(bool stale);

    /// Enables data aging and sets the time used by frame updates and rendering.
    /// Before the first tick, received data never expires.
    void tick(std::uint32_t now_ms);

    // The navball's own link problems: no CAN traffic, or no usable navball
    // data in Flight. Controller problems (Wi-Fi, kRPC, silent controller) are
    // reported by the controller's own status display, not here.
    enum class Link : std::uint8_t {
        Ok,
        NoBus,
        NoData,
    };
    /// Reports NoBus before NoData; without timing, only the CAN flag affects link.
    Link link() const;

    /// Reports whether timed Flight data is missing or expired.
    /// Does not check CAN-link state or send a request itself.
    bool needs_snapshot() const;
    /// Reports whether the module has not received any scene-status heartbeat.
    bool needs_scene_status() const;

private:
    // The controller sends navball data every 250 ms while it is fresh.
    static constexpr std::uint32_t kNavballFreshMs = 1000;
    static constexpr std::uint32_t kNavballAlarmMs = 3000;

    struct MarkerState {
        kcan::NormalizedVector3 direction{};
        kcan::SignalFreshness age{kNavballFreshMs, kNavballAlarmMs};
    };

    struct AttitudeState {
        kcan::UnitQuaternion attitude{1.0f, 0.0f, 0.0f, 0.0f};
        kcan::SignalFreshness age{kNavballFreshMs, kNavballAlarmMs};
    };

    // Everything received during Flight; reset as a unit on any scene change.
    // Only the navball status (SAS, RCS, target) and the direction markers are
    // used; altitude, speed, vertical speed, delta-v and stage are not decoded.
    struct FlightData {
        kcan::NavballStatus status{};
        kcan::SignalFreshness status_age{kNavballFreshMs, kNavballAlarmMs};
        MarkerState markers[kcan::kNavballMarkerCount]{};
        AttitudeState attitude{};
    };

    struct Sphere {
        std::int16_t center_x;
        std::int16_t center_y;
        std::int16_t radius;
    };

    /// Decodes and records a recognized marker and its current timestamp.
    bool on_vector_frame(const kcan::Frame& frame);
    /// Decodes and records the vessel-attitude quaternion.
    bool on_attitude_frame(const kcan::Frame& frame);
    /// Reports whether a known Flight scene is active.
    bool in_flight() const;
    /// Draws the active scene name outside Flight.
    void draw_scene_placeholder();
    /// Reports whether data is below the alarm age, or timing is disabled.
    bool is_usable(const kcan::SignalFreshness& age) const;
    /// Reports whether any seen status or marker remains usable.
    bool has_usable_data() const;

    /// Draws the static sky, ground, outline, and grid.
    void draw_sphere(const Sphere& sphere);
    /// Draws heading ticks around the sphere.
    void draw_heading_ticks(const Sphere& sphere);
    /// Draws pitch ticks along the sphere's vertical centerline.
    void draw_pitch_ticks(const Sphere& sphere);
    /// Draws seen, usable marker vectors projected onto the sphere.
    void draw_markers(const Sphere& sphere);
    /// Draws usable status pills and a module-local link warning.
    void draw_status_pills(const Sphere& sphere);
    /// Positions and draws a rotated pill on an arc outside the sphere.
    void draw_arc_pill(const Sphere& sphere, float angle_degrees,
                       const char* text, NavballPillStyle style,
                       std::int16_t rotation_degrees);

    NavballDisplay& display_;
    FlightData flight_{};
    kcan::Scene active_scene_ = kcan::Scene::SpaceCenter;
    bool scene_known_ = false;
    bool can_link_stale_ = false;
    bool timing_enabled_ = false;
    std::uint32_t now_ms_ = 0;
};

}  // namespace kcan::modules
