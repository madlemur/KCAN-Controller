/*
 * MCU-independent KCAN navball module implementation.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "navball_module.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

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
        kcan::Telemetry telemetry{};
        if (!kcan::decode_telemetry(frame, telemetry)) {
            return false;
        }
        telemetry_ = telemetry;
        has_telemetry_ = true;
        return true;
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
        static_cast<std::int16_t>(std::min(width, height) / 3);
    const std::int16_t center_x = width / 2;
    const std::int16_t center_y = height / 2;

    display_.draw_circle(center_x, center_y, radius, DisplayColor::Sphere);
    display_.draw_ellipse(center_x, center_y, radius, radius / 2,
                          DisplayColor::Grid);
    display_.draw_ellipse(center_x, center_y, radius / 2, radius,
                          DisplayColor::Grid);
    display_.draw_line(center_x - radius, center_y, center_x + radius,
                       center_y, DisplayColor::Grid);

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

    if (has_telemetry_) {
        char text[32] = {};
        std::snprintf(text, sizeof(text), "ALT %lu cm",
                      static_cast<unsigned long>(telemetry_.altitude_cm));
        display_.draw_text(2, height - 20, text, DisplayColor::Text);
        std::snprintf(text, sizeof(text), "SPD %lu cm/s",
                      static_cast<unsigned long>(telemetry_.speed_cm_per_s));
        display_.draw_text(2, height - 10, text, DisplayColor::Text);
    }

    display_.present();
}

void NavballModule::clear_flight_data() {
    has_telemetry_ = false;
    for (MarkerState& marker : markers_) {
        marker.available = false;
    }
}

}  // namespace kcan::modules
