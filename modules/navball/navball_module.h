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

    // Enables data aging. Call with the current millisecond time before
    // on_frame() and render(). Until the first call the module never expires
    // data, which keeps simple hosts and tests working without a clock.
    void tick(std::uint32_t now_ms);

    // Why the display may be incomplete, in priority order: no CAN traffic,
    // no controller status, controller without Wi-Fi or kRPC, or a healthy
    // controller that is not delivering navball data.
    enum class Link : std::uint8_t {
        Ok,
        NoBus,
        NoController,
        NoWifi,
        NoKrpc,
        NoData,
    };
    Link link() const;

    // True while a snapshot request would help: scene unknown, or in Flight
    // with no usable navball data while the controller is reachable.
    bool needs_snapshot() const;

private:
    static constexpr std::size_t kMarkerCount = 5;
    // The controller sends navball data every 250 ms while it is fresh.
    static constexpr std::uint32_t kNavballFreshMs = 1000;
    static constexpr std::uint32_t kNavballAlarmMs = 3000;
    // ControllerStatus arrives once per second.
    static constexpr std::uint32_t kControllerFreshMs = 2500;
    static constexpr std::uint32_t kControllerAlarmMs = 5000;

    struct MarkerState {
        kcan::NormalizedVector3 direction;
        bool available;
        kcan::SignalFreshness age{kNavballFreshMs, kNavballAlarmMs};
    };

    // Everything received during Flight; reset as a unit on any scene change.
    // Only the navball status (SAS, RCS, target) and the direction markers are
    // used; altitude, speed, vertical speed, delta-v and stage are not decoded.
    struct FlightData {
        kcan::NavballStatus status{};
        bool has_status = false;
        kcan::SignalFreshness status_age{kNavballFreshMs, kNavballAlarmMs};
        MarkerState markers[kMarkerCount]{};
    };

    struct Sphere {
        std::int16_t center_x;
        std::int16_t center_y;
        std::int16_t radius;
    };

    bool on_vector_frame(const kcan::Frame& frame);
    void draw_scene_placeholder();
    bool is_usable(const kcan::SignalFreshness& age) const;
    bool has_usable_data() const;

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
    bool timing_enabled_ = false;
    std::uint32_t now_ms_ = 0;
    kcan::SignalFreshness controller_age_{kControllerFreshMs,
                                          kControllerAlarmMs};
    kcan::ControllerStatus controller_status_{};
};

}  // namespace kcan::modules
