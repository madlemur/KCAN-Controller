/*
 * Characterization test: records every display call the navball module makes
 * for several scenarios and compares them with a stored golden file.
 * Usage: navball_golden_test <golden-file>   (compare)
 *        navball_golden_test --print          (write the recording to stdout)
 */
#include "navball_module.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
using namespace kcan::modules;

class RecordingDisplay final : public NavballDisplay {
public:
    std::ostringstream log;
    std::uint16_t width() const override { return 412; }
    std::uint16_t height() const override { return 412; }
    void clear(DisplayColor c) override { log << "clear " << int(c) << "\n"; }
    void fill_hemisphere(std::int16_t x, std::int16_t y, std::int16_t r,
                         bool upper, DisplayColor c) override {
        log << "hemi " << x << " " << y << " " << r << " " << upper << " "
            << int(c) << "\n";
    }
    void draw_circle(std::int16_t x, std::int16_t y, std::int16_t r,
                     DisplayColor c) override {
        log << "circle " << x << " " << y << " " << r << " " << int(c) << "\n";
    }
    void draw_ellipse(std::int16_t x, std::int16_t y, std::int16_t rx,
                      std::int16_t ry, DisplayColor c) override {
        log << "ellipse " << x << " " << y << " " << rx << " " << ry << " "
            << int(c) << "\n";
    }
    void draw_line(std::int16_t a, std::int16_t b, std::int16_t c,
                   std::int16_t d, DisplayColor col) override {
        log << "line " << a << " " << b << " " << c << " " << d << " "
            << int(col) << "\n";
    }
    void draw_marker(NavballMarker m, std::int16_t x, std::int16_t y,
                     bool front) override {
        log << "marker " << int(m) << " " << x << " " << y << " " << front
            << "\n";
    }
    void draw_text(std::int16_t x, std::int16_t y, const char* t,
                   DisplayColor c) override {
        log << "text " << x << " " << y << " " << t << " " << int(c) << "\n";
    }
    void draw_pill(std::int16_t x, std::int16_t y, const char* t,
                   NavballPillStyle s, std::int16_t a) override {
        log << "pill " << x << " " << y << " " << t << " " << int(s) << " "
            << a << "\n";
    }
    void present() override { log << "present\n"; }
};

void feed_scene(NavballModule& m, kcan::Scene s) {
    kcan::Frame f{};
    kcan::encode_scene_status({s}, f);
    m.on_frame(f);
}

void feed_vector(NavballModule& m, std::uint16_t id, float x, float y,
                 float z) {
    kcan::Frame f{};
    kcan::encode_vector3(id, {x, y, z}, f);
    m.on_frame(f);
}

void feed_status(NavballModule& m, bool sas, bool rcs, bool target) {
    kcan::Frame f{};
    kcan::encode_navball_status({sas, rcs, target}, f);
    m.on_frame(f);
}

std::string record() {
    RecordingDisplay d;
    NavballModule m(d);
    auto section = [&](const char* name) { d.log << "== " << name << "\n"; };

    section("before flight");
    m.render();

    section("flight, no data");
    feed_scene(m, kcan::Scene::Flight);
    m.render();

    section("all markers, front and back, sas+target");
    feed_vector(m, kcan::kNavballProgradeSignalId, 0.3f, 0.4f, 0.8f);
    feed_vector(m, kcan::kNavballRetrogradeSignalId, -0.3f, -0.4f, -0.8f);
    feed_vector(m, kcan::kNavballTargetSignalId, 0.6f, -0.2f, 0.5f);
    feed_vector(m, kcan::kNavballAntiTargetSignalId, -0.6f, 0.2f, -0.5f);
    feed_vector(m, kcan::kNavballManeuverSignalId, 0.0f, 0.9f, 0.0f);
    feed_status(m, true, false, true);
    m.render();

    section("rcs only, stale");
    feed_status(m, false, true, false);
    m.set_can_link_stale(true);
    m.render();

    section("unknown vector ignored");
    feed_vector(m, 99, 0.1f, 0.1f, 0.1f);
    m.render();

    section("leave flight");
    feed_scene(m, kcan::Scene::SpaceCenter);
    m.render();

    section("re-enter flight clears markers");
    feed_scene(m, kcan::Scene::Flight);
    m.set_can_link_stale(false);
    m.render();
    return d.log.str();
}
}  // namespace

int main(int argc, char** argv) {
    const std::string actual = record();
    if (argc == 2 && std::string(argv[1]) == "--print") {
        std::cout << actual;
        return 0;
    }
    if (argc != 2) {
        std::cerr << "usage: navball_golden_test <golden-file>|--print\n";
        return 2;
    }
    std::ifstream in(argv[1]);
    std::stringstream expected;
    expected << in.rdbuf();
    if (expected.str() != actual) {
        std::cerr << "navball output differs from golden file " << argv[1]
                  << "\n";
        return 1;
    }
    return 0;
}
