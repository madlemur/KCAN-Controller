/*
 * KCAN navball module tests.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "navball_module.h"

#include <cassert>
#include <cstdint>
#include <string>

namespace {

class TestDisplay final : public kcan::modules::NavballDisplay {
public:
    std::uint16_t width() const override { return 128; }
    std::uint16_t height() const override { return 128; }
    void clear(kcan::modules::DisplayColor) override { ++clear_count; }
    void draw_circle(std::int16_t, std::int16_t, std::int16_t,
                     kcan::modules::DisplayColor) override {
        ++circle_count;
    }
    void draw_ellipse(std::int16_t, std::int16_t, std::int16_t, std::int16_t,
                      kcan::modules::DisplayColor) override {
        ++ellipse_count;
    }
    void draw_line(std::int16_t, std::int16_t, std::int16_t, std::int16_t,
                   kcan::modules::DisplayColor) override {
        ++line_count;
    }
    void draw_marker(kcan::modules::NavballMarker marker, std::int16_t x,
                     std::int16_t y, bool front_hemisphere) override {
        last_marker = marker;
        last_marker_x = x;
        last_marker_y = y;
        last_marker_front = front_hemisphere;
        ++marker_count;
    }
    void draw_text(std::int16_t, std::int16_t, const char* text,
                   kcan::modules::DisplayColor) override {
        last_text = text;
        ++text_count;
    }
    void present() override { ++present_count; }

    unsigned clear_count = 0;
    unsigned circle_count = 0;
    unsigned ellipse_count = 0;
    unsigned line_count = 0;
    unsigned marker_count = 0;
    unsigned text_count = 0;
    unsigned present_count = 0;
    std::int16_t last_marker_x = 0;
    std::int16_t last_marker_y = 0;
    bool last_marker_front = false;
    kcan::modules::NavballMarker last_marker =
        kcan::modules::NavballMarker::Prograde;
    std::string last_text;
};

}  // namespace

int main() {
    TestDisplay display;
    kcan::modules::NavballModule module(display);

    module.render();
    assert(display.text_count == 1);
    assert(display.last_text == "WAITING FOR FLIGHT");
    assert(display.circle_count == 0);

    kcan::Frame frame{};
    assert(kcan::encode_telemetry({123456, 789}, frame));
    assert(!module.on_frame(frame));

    assert(kcan::encode_scene_change({kcan::Scene::Flight}, frame));
    assert(module.on_frame(frame));
    assert(kcan::encode_telemetry({123456, 789}, frame));
    assert(module.on_frame(frame));

    assert(kcan::encode_vector3(
        kcan::kNavballProgradeSignalId, {1.0f, 0.0f, 0.0f}, frame));
    assert(module.on_frame(frame));

    module.render();
    assert(display.circle_count == 1);
    assert(display.ellipse_count == 2);
    assert(display.line_count == 1);
    assert(display.marker_count == 1);
    assert(display.last_marker == kcan::modules::NavballMarker::Prograde);
    assert(display.last_marker_x == 64 + 42);
    assert(display.last_marker_y == 64);
    assert(display.last_marker_front);
    assert(display.last_text == "SPD 789 cm/s");

    assert(kcan::encode_vector3(99, {0.0f, 1.0f, 0.0f}, frame));
    assert(!module.on_frame(frame));

    assert(kcan::encode_scene_change({kcan::Scene::SpaceCenter}, frame));
    assert(module.on_frame(frame));
    const unsigned marker_count = display.marker_count;
    module.render();
    assert(display.marker_count == marker_count);
    assert(display.last_text == "WAITING FOR FLIGHT");

    frame.length = 5;
    assert(!module.on_frame(frame));
    return 0;
}
