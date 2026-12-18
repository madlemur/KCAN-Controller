/*
 * KCAN Controller kRPC stream update processing.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/vessel_session.h"

#include <cstdint>
#include <vector>

namespace kcan {

class FeatureHost;

class StreamUpdateHooks {
public:
    /// Destroys the update hook interface.
    virtual ~StreamUpdateHooks() = default;

    /// Publishes a scene change and reports whether publication succeeded.
    virtual bool publish_scene_change(std::uint32_t scene) = 0;
    /// Clears vessel-specific streams using the supplied session and operations.
    virtual void clear_vessel_streams(VesselSession& session,
                                      StreamOperations& operations) = 0;
    /// Configures streams for a vessel and reports whether setup succeeded.
    virtual bool configure_vessel(VesselSession& session,
                                  std::uint64_t vessel_id,
                                  StreamOperations& operations) = 0;
    /// Invalidates a feature after a failed or unusable update.
    virtual void invalidate_feature(FeatureKind feature,
                                    VesselSession& session,
                                    StreamOperations& operations) = 0;
};

/// Copies the currently bound telemetry features selected for refresh.
std::vector<StreamBinding> telemetry_refresh_bindings(
    const VesselSession& session);
/// Parses a batch refresh and dispatches results for bindings still current.
/// Logs and invalidates individual failed values but returns false for malformed
/// or incomplete responses; dispatched values and hooks can mutate session state.
bool process_telemetry_refresh(
    const std::vector<std::uint8_t>& response,
    const std::vector<StreamBinding>& bindings,
    VesselSession& session,
    StreamOperations& stream_operations,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks);

/// Dispatches a scene or active-vessel value received from a stream or direct RPC.
bool process_session_value(
    FeatureKind feature, const std::vector<std::uint8_t>& value, bool is_null,
    VesselSession& session, StreamOperations& stream_operations,
    StreamUpdateHooks& hooks, bool direct = false);

/// Retries setup for the observed vessel when flight is active and setup is incomplete.
/// Returns false when setup fails; the session remains available for another attempt.
bool reconcile_active_vessel(
    VesselSession& session, StreamOperations& stream_operations,
    StreamUpdateHooks& hooks);

/// Restores the active-vessel stream when it has ended or failed to restart.
bool ensure_active_vessel_stream(
    VesselSession& session, StreamOperations& stream_operations);

/// Processes stream results, updating session state and invoking feature hooks.
/// Returns false for malformed results or unrecoverable dispatch failures.
/// A missing or unreadable outer update field is treated as no update.
bool process_stream_update(
    const std::vector<std::uint8_t>& update,
    VesselSession& session,
    StreamOperations& stream_operations,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks);

}  // namespace kcan
