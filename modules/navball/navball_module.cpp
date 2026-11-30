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

bool marker_index(std::uint16_t signal_id, std::size_t& index) {
    switch (signal_id) {
        case kcan::kNavballProgradeSignalId:
            index = 0;
            return true;
        case kcan::kNavballRetrogradeSignalId:
            index = 1;
            return true;
        case kcan::kNavballTargetSignalId:
            index = 2;
            return true;
        case kcan::kNavballAntiTargetSignalId:
            index = 3;
            return true;
        case kcan::kNavballManeuverSignalId:
            index = 4;
            return true;
        default:
            return false;
    }
}

NavballMarker marker_type(std::size_t index) {
    switch (index) {
        case 0:
            return NavballMarker::Prograde;
        case 1:
            return NavballMarker::Retrograde;
        case 2:
            return NavballMarker::Target;
        case 3:
            return NavballMarker::AntiTarget;
        default:
            return NavballMarker::Maneuver;
    }
}

}  // namespace

NavballModule::NavballModule(NavballDisplay& display) : display_(display) {}

bool NavballModule::on_frame(const kcan::Frame& frame) {
    kcan::Identifier identifier{};
    if (!kcan::decode_identifier(frame.id, identifier)) {
        return false;
    }

    if (identifier.type == kcan::MessageType::SceneChange) {
        kcan::SceneChange change{};
        if (!kcan::decode_scene_change(frame, change)) {
            return false;
        }

        flight_active_ = kcan::is_flight_scene(change.scene);
        clear_flight_data();
        return true;
    }

    if (!flight_active_) {
        return false;
    }

    if (identifier.type == kcan::MessageType::Telemetry) {
        switch (identifier.signal_id) {
            case kcan::kVesselTelemetrySignalId:
                if (!kcan::decode_telemetry(frame, telemetry_)) {
                    return false;
                }
                has_telemetry_ = true;
                return true;
            case kcan::kNavballStatusSignalId:
                if (!kcan::decode_navball_status(frame, status_)) {
                    return false;
                }
                has_status_ = true;
                return true;
            case kcan::kNavballFlightReadoutSignalId:
                if (!kcan::decode_navball_flight_readout(frame,
                                                         flight_readout_)) {
                    return false;
                }
                has_flight_readout_ = true;
                return true;
            case kcan::kNavballManeuverDeltaVSignalId:
                if (!kcan::decode_navball_maneuver_delta_v(
                        frame, maneuver_delta_v_)) {
                    return false;
                }
                has_maneuver_delta_v_ = true;
                return true;
            case kcan::kNavballStageSignalId:
                if (!kcan::decode_navball_stage(frame, stage_)) {
                    return false;
                }
                has_stage_ = true;
                return true;
            default:
                return false;
        }
    }

    if (identifier.type == kcan::MessageType::Vector3) {
        std::uint16_t signal_id = 0;
        kcan::NormalizedVector3 direction{};
        if (!kcan::decode_vector3(frame, signal_id, direction)) {
            return false;
        }

        std::size_t index = 0;
        if (!marker_index(signal_id, index)) {
            return false;
        }
        markers_[index] = {direction, true};
        return true;
    }

    return false;
}

void NavballModule::set_can_link_stale(bool stale) {
    can_link_stale_ = stale;
}

void NavballModule::render() {
    display_.clear(DisplayColor::Background);
    if (!flight_active_) {
        display_.draw_text(2, 2, "WAITING FOR FLIGHT", DisplayColor::Text);
        display_.present();
        return;
    }

    const std::int16_t width = static_cast<std::int16_t>(display_.width());
    const std::int16_t height = static_cast<std::int16_t>(display_.height());
    const std::int16_t radius =
        static_cast<std::int16_t>(std::min(width, height) / 2.5);
    const std::int16_t center_x = width / 2;
    const std::int16_t center_y = height / 2;

    display_.fill_hemisphere(center_x, center_y, radius, true,
                             DisplayColor::Sky);
    display_.fill_hemisphere(center_x, center_y, radius, false,
                             DisplayColor::Ground);
    display_.draw_circle(center_x, center_y, radius, DisplayColor::Sphere);
    display_.draw_ellipse(center_x, center_y, radius, radius / 2,
                          DisplayColor::Grid);
    display_.draw_ellipse(center_x, center_y, radius / 2, radius,
                          DisplayColor::Grid);
    display_.draw_line(center_x - radius, center_y, center_x + radius,
                       center_y, DisplayColor::Grid);

    constexpr float kDegreesToRadians = 0.017453292519943295f;
    for (int degrees = 0; degrees < 360; degrees += 15) {
        const float angle = degrees * kDegreesToRadians;
        const std::int16_t inner_radius =
            static_cast<std::int16_t>(radius - (degrees % 45 == 0 ? 9 : 4));
        display_.draw_line(
            static_cast<std::int16_t>(
                center_x + std::lround(std::sin(angle) * radius)),
            static_cast<std::int16_t>(
                center_y - std::lround(std::cos(angle) * radius)),
            static_cast<std::int16_t>(
                center_x + std::lround(std::sin(angle) * inner_radius)),
            static_cast<std::int16_t>(
                center_y - std::lround(std::cos(angle) * inner_radius)),
            DisplayColor::Grid);
    }

    for (int degrees = -75; degrees <= 75; degrees += 15) {
        const float angle = degrees * kDegreesToRadians;
        const std::int16_t half_width =
            degrees % 30 == 0 ? 6 : 3;
        const std::int16_t y = static_cast<std::int16_t>(
            center_y - std::lround(std::sin(angle) * radius));
        display_.draw_line(center_x - half_width, y, center_x + half_width, y,
                           DisplayColor::Grid);
    }

    for (std::size_t i = 0; i < 5; ++i) {
        if (!markers_[i].available) {
            continue;
        }

        const kcan::NormalizedVector3& direction = markers_[i].direction;
        const std::int16_t x = static_cast<std::int16_t>(
            center_x + std::lround(direction.x * radius));
        const std::int16_t y = static_cast<std::int16_t>(
            center_y - std::lround(direction.y * radius));
        display_.draw_marker(marker_type(i), x, y, direction.z >= 0.0f);
    }

    const float indicator_radius = radius + 14.0f;
    const auto draw_arc_pill = [&](float angle_degrees, const char* text,
                                   NavballPillStyle style,
                                   std::int16_t rotation_degrees) {
        const float angle = angle_degrees * kDegreesToRadians;
        const std::int16_t x = static_cast<std::int16_t>(
            center_x + std::lround(std::cos(angle) * indicator_radius));
        const std::int16_t y = static_cast<std::int16_t>(
            center_y + std::lround(std::sin(angle) * indicator_radius));
        display_.draw_pill(x, y, text, style, rotation_degrees);
    };

    if (has_status_) {
        draw_arc_pill(-135.0f, "SAS",
                      status_.sas_active ? NavballPillStyle::SasActive
                                         : NavballPillStyle::Inactive,
                      -45);
        draw_arc_pill(-90.0f, "RCS",
                      status_.rcs_active ? NavballPillStyle::RcsActive
                                         : NavballPillStyle::Inactive,
                      0);
        if (status_.has_target) {
            draw_arc_pill(-45.0f, "TGT", NavballPillStyle::Target, 45);
        }
    }
    if (can_link_stale_) {
        draw_arc_pill(135.0f, "NO CAN", NavballPillStyle::Warning, 45);
    }

    display_.present();
}

void NavballModule::clear_flight_data() {
    has_telemetry_ = false;
    has_status_ = false;
    has_flight_readout_ = false;
    has_maneuver_delta_v_ = false;
    has_stage_ = false;
    for (MarkerState& marker : markers_) {
        marker.available = false;
    }
}

}  // namespace kcan::modules
