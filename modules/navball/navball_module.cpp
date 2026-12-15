/*
 * MCU-independent KCAN navball module implementation.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "navball_module.h"

#include <algorithm>
#include <cmath>

namespace kcan::modules {
namespace {

constexpr float kDegreesToRadians = 0.017453292519943295f;

// The sphere fills min(width, height) / kSphereSizeDivisor of the display.
constexpr double kSphereSizeDivisor = 2.5;
constexpr float kIndicatorOffset = 14.0f;
constexpr int kHeadingTickStepDegrees = 15;
constexpr int kMajorHeadingTickStepDegrees = 45;
constexpr int kMajorHeadingTickLength = 9;
constexpr int kMinorHeadingTickLength = 4;
constexpr int kPitchTickStepDegrees = 15;
constexpr int kPitchTickMaxDegrees = 75;
constexpr int kMajorPitchTickStepDegrees = 30;
constexpr std::int16_t kMajorPitchHalfWidth = 6;
constexpr std::int16_t kMinorPitchHalfWidth = 3;

static_assert(kcan::kNavballMarkerSignalIds[static_cast<std::size_t>(
                  NavballMarker::Prograde)] == kcan::kNavballProgradeSignalId);
static_assert(kcan::kNavballMarkerSignalIds[static_cast<std::size_t>(
                  NavballMarker::Retrograde)] == kcan::kNavballRetrogradeSignalId);
static_assert(kcan::kNavballMarkerSignalIds[static_cast<std::size_t>(
                  NavballMarker::Target)] == kcan::kNavballTargetSignalId);
static_assert(kcan::kNavballMarkerSignalIds[static_cast<std::size_t>(
                  NavballMarker::AntiTarget)] == kcan::kNavballAntiTargetSignalId);
static_assert(kcan::kNavballMarkerSignalIds[static_cast<std::size_t>(
                  NavballMarker::Maneuver)] == kcan::kNavballManeuverSignalId);
static_assert(static_cast<std::size_t>(NavballMarker::Maneuver) + 1 ==
              kcan::kNavballMarkerCount);

/// Maps a known marker signal to its display marker, leaving output unchanged on failure.
bool find_marker(std::uint16_t signal_id, NavballMarker& marker) {
    for (std::size_t i = 0; i < kcan::kNavballMarkerCount; ++i) {
        if (kcan::kNavballMarkerSignalIds[i] == signal_id) {
            marker = static_cast<NavballMarker>(i);
            return true;
        }
    }
    return false;
}

}  // namespace

NavballModule::NavballModule(NavballDisplay& display) : display_(display) {}

bool NavballModule::uses_identifier(const kcan::Identifier& identifier) {
    switch (identifier.type) {
        case kcan::MessageType::Telemetry:
            return identifier.signal_id == kcan::kNavballStatusSignalId ||
                   identifier.signal_id == kcan::kSceneStatusSignalId;
        case kcan::MessageType::Vector3: {
            NavballMarker marker{};
            return find_marker(identifier.signal_id, marker);
        }
        case kcan::MessageType::Quaternion:
            return identifier.signal_id ==
                   kcan::kNavballVesselAttitudeSignalId;
        default:
            return false;
    }
}

bool NavballModule::on_frame(const kcan::Frame& frame) {
    kcan::Identifier identifier{};
    if (!kcan::decode_identifier(frame.id, identifier)) {
        return false;
    }

    if (identifier.type == kcan::MessageType::Telemetry &&
        identifier.signal_id == kcan::kSceneStatusSignalId) {
        kcan::SceneStatus status{};
        if (!kcan::decode_scene_status(frame, status)) {
            return false;
        }
        const bool known = status.scene != kcan::Scene::Unknown;
        if (!known || !scene_known_ || active_scene_ != status.scene) {
            flight_ = FlightData{};
        }
        active_scene_ = status.scene;
        scene_known_ = known;
        return true;
    }

    if (!in_flight() || !uses_identifier(identifier)) {
        return false;
    }
    if (identifier.type == kcan::MessageType::Telemetry) {
        if (!kcan::decode_navball_status(frame, flight_.status)) {
            return false;
        }
        flight_.status_age.mark(now_ms_);
        return true;
    }
    if (identifier.type == kcan::MessageType::Quaternion) {
        return on_attitude_frame(frame);
    }
    return on_vector_frame(frame);
}

bool NavballModule::on_attitude_frame(const kcan::Frame& frame) {
    std::uint16_t signal_id = 0;
    kcan::UnitQuaternion attitude{};
    if (!kcan::decode_quaternion(frame, signal_id, attitude) ||
        signal_id != kcan::kNavballVesselAttitudeSignalId) {
        return false;
    }
    flight_.attitude.attitude = attitude;
    flight_.attitude.age.mark(now_ms_);
    return true;
}

bool NavballModule::on_vector_frame(const kcan::Frame& frame) {
    std::uint16_t signal_id = 0;
    kcan::NormalizedVector3 direction{};
    if (!kcan::decode_vector3(frame, signal_id, direction)) {
        return false;
    }
    NavballMarker marker{};
    if (!find_marker(signal_id, marker)) {
        return false;
    }
    MarkerState& state = flight_.markers[static_cast<std::size_t>(marker)];
    state.direction = direction;
    state.age.mark(now_ms_);
    return true;
}

bool NavballModule::in_flight() const {
    return scene_known_ && kcan::is_flight_scene(active_scene_);
}

void NavballModule::set_can_link_stale(bool stale) {
    can_link_stale_ = stale;
}

void NavballModule::tick(std::uint32_t now_ms) {
    timing_enabled_ = true;
    now_ms_ = now_ms;
}

bool NavballModule::is_usable(const kcan::SignalFreshness& age) const {
    return !timing_enabled_ || age.state(now_ms_) != kcan::Freshness::Alarm;
}

bool NavballModule::has_usable_data() const {
    if (flight_.status_age.seen() && is_usable(flight_.status_age)) {
        return true;
    }
    for (const MarkerState& marker : flight_.markers) {
        if (marker.age.seen() && is_usable(marker.age)) {
            return true;
        }
    }
    return false;
}

NavballModule::Link NavballModule::link() const {
    if (can_link_stale_) {
        return Link::NoBus;
    }
    if (!timing_enabled_) {
        return Link::Ok;
    }
    if (in_flight() && !has_usable_data()) {
        return Link::NoData;
    }
    return Link::Ok;
}

bool NavballModule::needs_snapshot() const {
    return timing_enabled_ && in_flight() && !has_usable_data();
}

bool NavballModule::needs_scene_status() const {
    return !scene_known_;
}

void NavballModule::draw_scene_placeholder() {
    display_.draw_text(2, 2, kcan::scene_name(active_scene_), DisplayColor::Text);
}

void NavballModule::render() {
    display_.clear(DisplayColor::Background);
    if (!in_flight()) {
        if (!scene_known_) {
            display_.draw_text(2, 2, "WAITING FOR SCENE",
                               DisplayColor::Text);
        } else {
            draw_scene_placeholder();
        }
        display_.present();
        return;
    }

    const std::int16_t width = static_cast<std::int16_t>(display_.width());
    const std::int16_t height = static_cast<std::int16_t>(display_.height());
    const Sphere sphere = {
        static_cast<std::int16_t>(width / 2),
        static_cast<std::int16_t>(height / 2),
        static_cast<std::int16_t>(std::min(width, height) /
                                  kSphereSizeDivisor),
    };

    draw_sphere(sphere);
    draw_heading_ticks(sphere);
    draw_pitch_ticks(sphere);
    draw_markers(sphere);
    draw_status_pills(sphere);
    display_.present();
}

void NavballModule::draw_sphere(const Sphere& s) {
    float pitch = 0.0f;
    float roll = 0.0f;
    if (flight_.attitude.age.seen() &&
        is_usable(flight_.attitude.age)) {
        const kcan::UnitQuaternion& q = flight_.attitude.attitude;
        const float pitch_sin =
            std::clamp(2.0f * (q.w * q.y - q.z * q.x), -1.0f, 1.0f);
        pitch = std::asin(pitch_sin);
        roll = std::atan2(
            2.0f * (q.w * q.x + q.y * q.z),
            1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    }
    display_.fill_horizon(s.center_x, s.center_y, s.radius,
                          pitch, roll);
    display_.draw_circle(s.center_x, s.center_y, s.radius,
                         DisplayColor::Sphere);
    display_.draw_ellipse(s.center_x, s.center_y, s.radius, s.radius / 2,
                          DisplayColor::Grid);
    display_.draw_ellipse(s.center_x, s.center_y, s.radius / 2, s.radius,
                          DisplayColor::Grid);
    display_.draw_line(s.center_x - s.radius, s.center_y,
                       s.center_x + s.radius, s.center_y, DisplayColor::Grid);
}

void NavballModule::draw_heading_ticks(const Sphere& s) {
    for (int degrees = 0; degrees < 360; degrees += kHeadingTickStepDegrees) {
        const float angle = degrees * kDegreesToRadians;
        const bool major = degrees % kMajorHeadingTickStepDegrees == 0;
        const std::int16_t inner_radius = static_cast<std::int16_t>(
            s.radius -
            (major ? kMajorHeadingTickLength : kMinorHeadingTickLength));
        display_.draw_line(
            static_cast<std::int16_t>(
                s.center_x + std::lround(std::sin(angle) * s.radius)),
            static_cast<std::int16_t>(
                s.center_y - std::lround(std::cos(angle) * s.radius)),
            static_cast<std::int16_t>(
                s.center_x + std::lround(std::sin(angle) * inner_radius)),
            static_cast<std::int16_t>(
                s.center_y - std::lround(std::cos(angle) * inner_radius)),
            DisplayColor::Grid);
    }
}

void NavballModule::draw_pitch_ticks(const Sphere& s) {
    for (int degrees = -kPitchTickMaxDegrees; degrees <= kPitchTickMaxDegrees;
         degrees += kPitchTickStepDegrees) {
        const float angle = degrees * kDegreesToRadians;
        const std::int16_t half_width =
            degrees % kMajorPitchTickStepDegrees == 0 ? kMajorPitchHalfWidth
                                                      : kMinorPitchHalfWidth;
        const std::int16_t y = static_cast<std::int16_t>(
            s.center_y - std::lround(std::sin(angle) * s.radius));
        display_.draw_line(s.center_x - half_width, y,
                           s.center_x + half_width, y, DisplayColor::Grid);
    }
}

void NavballModule::draw_markers(const Sphere& s) {
    for (std::size_t i = 0; i < kcan::kNavballMarkerCount; ++i) {
        const MarkerState& state = flight_.markers[i];
        if (!state.age.seen() || !is_usable(state.age)) {
            continue;
        }
        const std::int16_t x = static_cast<std::int16_t>(
            s.center_x + std::lround(state.direction.x * s.radius));
        const std::int16_t y = static_cast<std::int16_t>(
            s.center_y - std::lround(state.direction.y * s.radius));
        display_.draw_marker(static_cast<NavballMarker>(i), x, y,
                             state.direction.z >= 0.0f);
    }
}

void NavballModule::draw_status_pills(const Sphere& s) {
    if (flight_.status_age.seen() && is_usable(flight_.status_age)) {
        draw_arc_pill(s, -135.0f, "SAS",
                      flight_.status.sas_active ? NavballPillStyle::SasActive
                                                : NavballPillStyle::Inactive,
                      -45);
        draw_arc_pill(s, -90.0f, "RCS",
                      flight_.status.rcs_active ? NavballPillStyle::RcsActive
                                                : NavballPillStyle::Inactive,
                      0);
        if (flight_.status.has_target) {
            draw_arc_pill(s, -45.0f, "TGT", NavballPillStyle::Target, 45);
        }
    }
    const char* warning = nullptr;
    switch (link()) {
        case Link::Ok: break;
        case Link::NoBus: warning = "NO CAN"; break;
        case Link::NoData: warning = "NO DATA"; break;
    }
    if (warning != nullptr) {
        draw_arc_pill(s, 135.0f, warning, NavballPillStyle::Warning, 45);
    }
}

void NavballModule::draw_arc_pill(const Sphere& s, float angle_degrees,
                                  const char* text, NavballPillStyle style,
                                  std::int16_t rotation_degrees) {
    const float indicator_radius = s.radius + kIndicatorOffset;
    const float angle = angle_degrees * kDegreesToRadians;
    const std::int16_t x = static_cast<std::int16_t>(
        s.center_x + std::lround(std::cos(angle) * indicator_radius));
    const std::int16_t y = static_cast<std::int16_t>(
        s.center_y + std::lround(std::sin(angle) * indicator_radius));
    display_.draw_pill(x, y, text, style, rotation_degrees);
}

}  // namespace kcan::modules
