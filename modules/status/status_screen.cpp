/*
 * Lays out a StatusSnapshot on a 128x64 monochrome canvas.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "status_screen.h"

#include <cstdio>
#include <cstring>

namespace kcan::modules {

namespace {

constexpr int kBigScale = 2;
constexpr int kSmallScale = 1;
constexpr int kLineBig = 12;
constexpr int kLineSmall = 8;

// Draws at double size when the text fits, otherwise at normal size.
void draw_fitting(MonoCanvas& canvas, int y, const char* text) {
    const int scale =
        MonoCanvas::text_width(std::strlen(text), kBigScale) <= canvas.width()
            ? kBigScale
            : kSmallScale;
    canvas.draw_text(0, y, text, scale);
}

void heartbeat_text(const StatusSnapshot& snapshot, char* out,
                    std::size_t size) {
    if (!snapshot.heartbeat_seen) {
        std::snprintf(out, size, "CTRL NONE");
        return;
    }
    const std::uint32_t tenths = snapshot.heartbeat_age_ms / 100U;
    const char* label = snapshot.heartbeat == kcan::Freshness::Fresh ? "OK"
                        : snapshot.heartbeat == kcan::Freshness::Stale
                            ? "STALE"
                            : "LOST";
    if (tenths > 999U) {
        std::snprintf(out, size, "CTRL %s", label);
    } else {
        std::snprintf(out, size, "CTRL %s %u.%uS", label,
                      static_cast<unsigned>(tenths / 10U),
                      static_cast<unsigned>(tenths % 10U));
    }
}

}  // namespace

void render_status(const StatusSnapshot& snapshot, MonoCanvas& canvas) {
    canvas.clear();
    char line[32];

    draw_fitting(canvas, 0,
                 snapshot.scene_known ? scene_name(snapshot.scene)
                                      : "SCENE ?");

    heartbeat_text(snapshot, line, sizeof(line));
    draw_fitting(canvas, kLineBig + 2, line);

    int y = 2 * kLineBig + 6;
    std::snprintf(line, sizeof(line), "BUS %s",
                  bus_state_name(snapshot.bus.state));
    canvas.draw_text(0, y, line, kSmallScale);
    y += kLineSmall;
    std::snprintf(line, sizeof(line), "FRAMES/S %u",
                  static_cast<unsigned>(snapshot.frames_per_second));
    canvas.draw_text(0, y, line, kSmallScale);
    y += kLineSmall;
    std::snprintf(line, sizeof(line), "ERR TX %u RX %u MISS %u",
                  static_cast<unsigned>(snapshot.bus.tx_errors),
                  static_cast<unsigned>(snapshot.bus.rx_errors),
                  static_cast<unsigned>(snapshot.bus.rx_missed > 9999U
                                            ? 9999U
                                            : snapshot.bus.rx_missed));
    canvas.draw_text(0, y, line, kSmallScale);
}

}  // namespace kcan::modules
