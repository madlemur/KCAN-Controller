/*
 * KCAN Controller Pico stream update hooks.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/clock.h"
#include "session/stream_update_processor.h"
#include "app/pico_vessel_configuration_operations.h"

namespace kcan {
namespace app {

class PicoStreamUpdateHooks final : public StreamUpdateHooks {
public:
    PicoStreamUpdateHooks(
        krpc::Clock& clock,
        VesselConfigurationOperations& configuration_operations);

    bool publish_scene_change(std::uint32_t scene) override;
    void clear_vessel_streams(
        VesselSession& session,
        StreamOperations& operations) override;
    bool configure_vessel(
        VesselSession& session,
        std::uint64_t vessel_id,
        StreamOperations& operations,
        VesselStreamManager& manager) override;
    void invalidate_feature(FeatureKind feature,
                            VesselSession& session,
                            StreamOperations& operations) override;

private:
    krpc::Clock& clock_;
    VesselConfigurationOperations& configuration_operations_;
};

}  // namespace app
}  // namespace kcan
