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
    /// Stores references to the clock and configuration operations, which must outlive this object.
    PicoStreamUpdateHooks(
        krpc::Clock& clock,
        VesselConfigurationOperations& configuration_operations);

    /// Validates and attempts to enqueue a scene change.
    /// Returns true for valid scenes even if the enqueue times out.
    bool publish_scene_change(std::uint32_t scene) override;
    /// Clears CAN flight state and vessel state, removes streams and hybrid
    /// frames, and publishes an empty catalog. Cleanup failures are logged.
    void clear_vessel_streams(
        VesselSession& session,
        StreamOperations& operations) override;
    /// Delegates vessel setup to the shared configurator.
    bool configure_vessel(
        VesselSession& session,
        std::uint64_t vessel_id,
        StreamOperations& operations) override;
    /// Clears the CAN state or target streams associated with an invalid feature.
    /// Unhandled features have no effect; individual clear failures are not reported.
    void invalidate_feature(FeatureKind feature,
                            VesselSession& session,
                            StreamOperations& operations) override;

private:
    krpc::Clock& clock_;
    VesselConfigurationOperations& configuration_operations_;
};

}  // namespace app
}  // namespace kcan
