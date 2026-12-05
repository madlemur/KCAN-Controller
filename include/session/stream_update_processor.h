/*
 * KCAN Controller kRPC stream update processing.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/vessel_session.h"
#include "session/vessel_stream_manager.h"

#include <cstdint>
#include <vector>

namespace kcan {

class FeatureHost;

class StreamUpdateHooks {
public:
    virtual ~StreamUpdateHooks() = default;

    virtual bool publish_scene_change(std::uint32_t scene) = 0;
    virtual void clear_vessel_streams(VesselSession& session,
                                      StreamOperations& operations) = 0;
    virtual bool configure_vessel(VesselSession& session,
                                  std::uint64_t vessel_id,
                                  StreamOperations& operations,
                                  VesselStreamManager& manager) = 0;
    virtual void invalidate_feature(FeatureKind feature,
                                    VesselSession& session,
                                    StreamOperations& operations) = 0;
};

std::vector<StreamBinding> telemetry_refresh_bindings(
    const VesselSession& session);
bool process_telemetry_refresh(
    const std::vector<std::uint8_t>& response,
    const std::vector<StreamBinding>& bindings,
    VesselSession& session,
    StreamOperations& stream_operations,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks);

bool process_stream_update(
    const std::vector<std::uint8_t>& update,
    VesselSession& session,
    StreamOperations& stream_operations,
    VesselStreamManager& stream_manager,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks);

}  // namespace kcan
