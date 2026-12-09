/*
 * Synthetic frame source for exercising the navball display without a bus.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "demo_feed.h"

#include <cmath>
#include <cstddef>

namespace kcan::modules {

bool feed_demo_frames(NavballModule& navball, std::uint32_t sample) {
    Frame frame{};
    if (sample == 0) {
        const SceneStatus scene = {Scene::Flight};
        if (!encode_scene_status(scene, frame)) {
            return false;
        }
        navball.on_frame(frame);
    }

    const NavballStatus status = {
        true, (sample / 20) % 2 == 0, true,
    };
    if (!encode_navball_status(status, frame)) {
        return false;
    }
    navball.on_frame(frame);

    const float angle = static_cast<float>(sample) * 0.06f;
    const float x = std::cos(angle);
    const float y = std::sin(angle);
    const std::uint16_t signal_ids[] = {
        kNavballProgradeSignalId,
        kNavballRetrogradeSignalId,
        kNavballTargetSignalId,
        kNavballAntiTargetSignalId,
        kNavballManeuverSignalId,
    };
    const NormalizedVector3 vectors[] = {
        {x, y, 0.55f},
        {-x, -y, -0.55f},
        {0.65f * x, 0.65f * y, 0.4f},
        {-0.65f * x, -0.65f * y, -0.4f},
        {0.35f * std::sin(angle * 0.6f),
         0.8f * std::cos(angle * 0.6f), -0.25f},
    };
    for (std::size_t index = 0; index < 5; ++index) {
        if (!encode_vector3(signal_ids[index], vectors[index], frame)) {
            return false;
        }
        navball.on_frame(frame);
    }
    return true;
}

}  // namespace kcan::modules
