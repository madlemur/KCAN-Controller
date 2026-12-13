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
    /// Returns the configured fake display width.
    std::uint16_t width() const override { return display_width; }
    /// Returns the configured fake display height.
    std::uint16_t height() const override { return display_height; }
    /// Counts clear operations without drawing.
    void clear(kcan::modules::DisplayColor) override { ++clear_count; }
    /// Records hemisphere geometry, side, and color.
    void fill_hemisphere(std::int16_t x, std::int16_t y,
                         std::int16_t radius, bool upper,
                         kcan::modules::DisplayColor color) override {
        hemisphere_x = x;
        hemisphere_y = y;
        hemisphere_radius = radius;
        hemisphere_upper[hemisphere_count] = upper;
        hemisphere_colors[hemisphere_count] = color;
        ++hemisphere_count;
    }
    /// Counts circle calls without drawing.
    void draw_circle(std::int16_t, std::int16_t, std::int16_t,
                     kcan::modules::DisplayColor) override {
        ++circle_count;
    }
    /// Counts ellipse calls without drawing.
    void draw_ellipse(std::int16_t, std::int16_t, std::int16_t, std::int16_t,
                      kcan::modules::DisplayColor) override {
        ++ellipse_count;
    }
    /// Counts line calls without drawing.
    void draw_line(std::int16_t, std::int16_t, std::int16_t, std::int16_t,
                   kcan::modules::DisplayColor) override {
        ++line_count;
    }
    /// Records the latest marker and increments the marker count.
    void draw_marker(kcan::modules::NavballMarker marker, std::int16_t x,
                     std::int16_t y, bool front_hemisphere) override {
        last_marker = marker;
        last_marker_x = x;
        last_marker_y = y;
        last_marker_front = front_hemisphere;
        ++marker_count;
    }
    /// Records text and its position with zero rotation.
    void draw_text(std::int16_t x, std::int16_t y, const char* text,
                   kcan::modules::DisplayColor) override {
        record_text(x, y, text, 0);
    }
    /// Records pill geometry and style and saves the latest text.
    void draw_pill(std::int16_t center_x, std::int16_t center_y,
                   const char* text,
                   kcan::modules::NavballPillStyle style,
                   std::int16_t angle_degrees) override {
        last_pill_text = text;
        pill_x[pill_count] = center_x;
        pill_y[pill_count] = center_y;
        pill_angles[pill_count] = angle_degrees;
        pill_styles[pill_count] = style;
        ++pill_count;
    }
    /// Counts present operations without display I/O.
    void present() override { ++present_count; }

    /// Appends a text record to the fixed-size capture arrays.
    void record_text(std::int16_t x, std::int16_t y, const char* text,
                     std::int16_t angle_degrees) {
        last_text = text;
        text_history[text_count] = text;
        text_x[text_count] = x;
        text_y[text_count] = y;
        text_angles[text_count] = angle_degrees;
        ++text_count;
    }

    std::uint16_t display_width = 128;
    std::uint16_t display_height = 128;
    unsigned clear_count = 0;
    unsigned pill_count = 0;
    unsigned hemisphere_count = 0;
    unsigned circle_count = 0;
    unsigned ellipse_count = 0;
    unsigned line_count = 0;
    unsigned marker_count = 0;
    unsigned text_count = 0;
    unsigned present_count = 0;
    std::int16_t hemisphere_x = 0;
    std::int16_t hemisphere_y = 0;
    std::int16_t hemisphere_radius = 0;
    bool hemisphere_upper[2]{};
    kcan::modules::DisplayColor hemisphere_colors[2]{};
    kcan::modules::NavballPillStyle pill_styles[4]{};
    std::int16_t pill_x[4]{};
    std::int16_t pill_y[4]{};
    std::int16_t pill_angles[4]{};
    std::string text_history[8];
    std::int16_t text_x[8]{};
    std::int16_t text_y[8]{};
    std::int16_t text_angles[8]{};
    std::int16_t last_marker_x = 0;
    std::int16_t last_marker_y = 0;
    bool last_marker_front = false;
    kcan::modules::NavballMarker last_marker =
        kcan::modules::NavballMarker::Prograde;
    std::string last_text;
    std::string last_pill_text;
};

}  // namespace

/// Checks scene filtering, drawing calls, link status, and data expiration.
int main() {
    TestDisplay display;
    kcan::modules::NavballModule module(display);

    module.render();
    assert(display.text_count == 1);
    assert(display.last_text == "WAITING FOR SCENE");
    assert(display.circle_count == 0);

    kcan::Frame frame{};
    assert(kcan::encode_readout_telemetry(
        {kcan::ReadoutValue::SurfaceSpeed, 7.89, true}, frame));
    assert(!module.on_frame(frame));

    display.display_width = 412;
    display.display_height = 412;
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    assert(module.on_frame(frame));
    assert(kcan::encode_readout_telemetry(
        {kcan::ReadoutValue::SurfaceSpeed, 7.89, true}, frame));
    assert(!module.on_frame(frame));  // readout values are not used

    assert(kcan::encode_vector3(
        kcan::kNavballProgradeSignalId, {1.0f, 0.0f, 0.0f}, frame));
    assert(module.on_frame(frame));
    assert(kcan::encode_navball_status({true, false, true}, frame));
    assert(module.on_frame(frame));
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    assert(module.on_frame(frame));  // repeated heartbeat preserves data
    assert(kcan::encode_navball_flight_readout({234567, -1234}, frame));
    assert(!module.on_frame(frame));  // not used
    assert(kcan::encode_navball_maneuver_delta_v({123.6f}, frame));
    assert(!module.on_frame(frame));  // not used
    assert(kcan::encode_navball_stage({4}, frame));
    assert(!module.on_frame(frame));  // not used
    module.set_can_link_stale(true);

    module.render();
    assert(display.hemisphere_count == 2);
    assert(display.hemisphere_x == 206);
    assert(display.hemisphere_y == 206);
    assert(display.hemisphere_radius == 164);
    assert(display.hemisphere_upper[0]);
    assert(display.hemisphere_colors[0] == kcan::modules::DisplayColor::Sky);
    assert(!display.hemisphere_upper[1]);
    assert(display.hemisphere_colors[1] ==
           kcan::modules::DisplayColor::Ground);
    assert(display.circle_count == 1);
    assert(display.ellipse_count == 2);
    assert(display.line_count == 36);
    assert(display.marker_count == 1);
    assert(display.last_marker == kcan::modules::NavballMarker::Prograde);
    assert(display.last_marker_x == 206 + 164);
    assert(display.last_marker_y == 206);
    assert(display.last_marker_front);
    assert(display.pill_count == 4);
    assert(display.pill_styles[0] == kcan::modules::NavballPillStyle::SasActive);
    assert(display.pill_styles[1] == kcan::modules::NavballPillStyle::Inactive);
    assert(display.pill_styles[2] == kcan::modules::NavballPillStyle::Target);
    assert(display.pill_styles[3] == kcan::modules::NavballPillStyle::Warning);
    assert(display.pill_x[0] == 80 && display.pill_y[0] == 80);
    assert(display.pill_x[1] == 206 && display.pill_y[1] == 28);
    assert(display.pill_x[2] == 332 && display.pill_y[2] == 80);
    assert(display.pill_x[3] == 80 && display.pill_y[3] == 332);
    assert(display.pill_angles[0] == -45);
    assert(display.pill_angles[1] == 0);
    assert(display.pill_angles[2] == 45);
    assert(display.pill_angles[3] == 45);
    assert(display.text_count == 1);

    assert(kcan::encode_vector3(99, {0.0f, 1.0f, 0.0f}, frame));
    assert(!module.on_frame(frame));

    assert(kcan::encode_scene_status({kcan::Scene::SpaceCenter}, frame));
    assert(module.on_frame(frame));
    const unsigned marker_count = display.marker_count;
    module.render();
    assert(display.marker_count == marker_count);
    assert(display.last_text == "SPACE CENTER");

    frame.length = 5;
    assert(!module.on_frame(frame));

    // Which identifiers the module consumes.
    /// Checks the module's identifier filter for an encoded frame.
    const auto uses = [](const kcan::Frame& f) {
        kcan::Identifier id{};
        return kcan::decode_identifier(f.id, id) &&
               kcan::modules::NavballModule::uses_identifier(id);
    };
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    assert(uses(frame));
    assert(kcan::encode_navball_status({true, true, false}, frame));
    assert(uses(frame));
    assert(kcan::encode_vector3(kcan::kNavballManeuverSignalId,
                                {0.0f, 1.0f, 0.0f}, frame));
    assert(uses(frame));
    assert(kcan::encode_vector3(99, {0.0f, 1.0f, 0.0f}, frame));
    assert(!uses(frame));
    assert(kcan::encode_readout_telemetry(
        {kcan::ReadoutValue::SurfaceSpeed, 2, true}, frame));
    assert(!uses(frame));
    assert(kcan::encode_navball_flight_readout({1, 2}, frame));
    assert(!uses(frame));
    assert(kcan::encode_navball_maneuver_delta_v({1.0f}, frame));
    assert(!uses(frame));
    assert(kcan::encode_navball_stage({1}, frame));
    assert(!uses(frame));

    // Link status and data aging, driven by tick().
    {
        TestDisplay d;
        d.display_width = 412;
        d.display_height = 412;
        kcan::modules::NavballModule m(d);
        using Link = kcan::modules::NavballModule::Link;
        kcan::Frame f{};
        m.tick(1000);
        assert(!m.needs_snapshot());  // scene arrives in the heartbeat
        assert(kcan::encode_scene_status({kcan::Scene::Flight}, f));
        assert(m.on_frame(f));
        assert(m.link() == Link::NoData);
        assert(kcan::encode_vector3(
            kcan::kNavballProgradeSignalId, {1.0f, 0.0f, 0.0f}, f));
        assert(m.on_frame(f));
        assert(kcan::encode_scene_status({kcan::Scene::Unknown}, f));
        assert(m.on_frame(f));
        assert(kcan::encode_scene_status({kcan::Scene::Flight}, f));
        assert(m.on_frame(f));
        assert(m.link() == Link::NoData);
        assert(m.needs_snapshot());

        assert(kcan::encode_vector3(
            kcan::kNavballProgradeSignalId, {1.0f, 0.0f, 0.0f}, f));
        assert(m.on_frame(f));
        assert(m.link() == Link::Ok);
        assert(!m.needs_snapshot());
        d.hemisphere_count = 0;
        d.pill_count = 0;
        m.render();
        assert(d.marker_count == 1);

        // Markers survive a stale period but not an alarm.
        m.tick(1000 + 2000);
        d.marker_count = 0;
        d.hemisphere_count = 0;
        d.pill_count = 0;
        m.render();
        assert(d.marker_count == 1);
        m.tick(1000 + 3500);
        d.marker_count = 0;
        d.pill_count = 0;
        d.hemisphere_count = 0;
        d.pill_count = 0;
        m.render();
        assert(d.marker_count == 0);
        assert(d.last_pill_text == "NO DATA");
        assert(m.needs_snapshot());

        m.set_can_link_stale(true);
        assert(m.link() == Link::NoBus);
    }
    {
        TestDisplay d;
        kcan::modules::NavballModule m(d);
        using Link = kcan::modules::NavballModule::Link;
        kcan::Frame f{};
        m.tick(1000);
        assert(kcan::encode_scene_status({kcan::Scene::Flight}, f));
        assert(m.on_frame(f));
        assert(kcan::encode_vector3(
            kcan::kNavballProgradeSignalId, {1.0f, 0.0f, 0.0f}, f));
        assert(m.on_frame(f));
        assert(kcan::encode_navball_status({true, false, false}, f));
        assert(m.on_frame(f));
        m.tick(2000);
        assert(kcan::encode_scene_status({kcan::Scene::Flight}, f));
        assert(m.on_frame(f));
        assert(m.link() == Link::Ok);
        m.render();
        assert(d.marker_count == 1);
        assert(d.pill_count == 2);
        assert(d.pill_styles[0] == kcan::modules::NavballPillStyle::SasActive);
        m.tick(4000);
        assert(m.on_frame(f));
        assert(m.link() == Link::NoData);
        assert(kcan::encode_vector3(
            kcan::kNavballProgradeSignalId, {1.0f, 0.0f, 0.0f}, f));
        assert(m.on_frame(f));
        assert(kcan::encode_scene_status({kcan::Scene::SpaceCenter}, f));
        assert(m.on_frame(f));
        assert(kcan::encode_scene_status({kcan::Scene::Flight}, f));
        assert(m.on_frame(f));
        assert(m.link() == Link::NoData);
    }
    return 0;
}
