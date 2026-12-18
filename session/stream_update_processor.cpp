/*
 * KCAN Controller kRPC stream update processing implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/stream_update_processor.h"

#include "krpc/feature.h"
#include "krpc/messages.h"
#include "krpc/wire.h"
#include "session/feature_host.h"

#include <cstdio>
#include <limits>
#include <utility>

namespace kcan {

namespace {

bool configure_observed_vessel(
    VesselSession& session, StreamOperations& stream_operations,
    StreamUpdateHooks& hooks) {
    if (!session.needs_vessel_configuration()) return true;
    hooks.clear_vessel_streams(session, stream_operations);
    if (!hooks.configure_vessel(
            session, session.observed_active_vessel_id, stream_operations)) {
        std::printf("Failed to add streams for active vessel; will retry\n");
        session.active_vessel_id = 0;
        session.flight_streams_added = false;
        return false;
    }
    return true;
}

std::uint32_t decode_scene(const std::vector<std::uint8_t>& value) {
    std::size_t position = 0;
    std::uint64_t encoded_scene = 0;
    if (value.empty() || value.size() > 5 ||
        !krpc::read_varint(value.data(), value.size(), position, encoded_scene) ||
        position != value.size() || (encoded_scene & 1U) != 0 ||
        encoded_scene > 2U * static_cast<std::uint32_t>(Scene::Administration)) {
        return std::numeric_limits<std::uint32_t>::max();
    }
    return static_cast<std::uint32_t>(encoded_scene >> 1);
}

/// Routes one value to its feature, handling scene and vessel transitions.
/// Logs invalid values and invokes hooks; vessel configuration failure is fatal.
bool dispatch_stream_value(
    std::uint64_t stream_id,
    const std::vector<std::uint8_t>& stream_value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& stream_operations,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks) {
    const FeatureKind feature = feature_host.route(stream_id, session);
    if (feature != FeatureKind::Unknown &&
        feature != FeatureKind::Scene &&
        feature != FeatureKind::ActiveVessel) {
        if (!feature_host.handle(
            feature, stream_id, stream_value, stream_is_null,
            session, stream_operations)) {
            std::printf("Invalid or unhandled value for kRPC stream %llu\n",
                        static_cast<unsigned long long>(stream_id));
            if (feature == FeatureKind::ControlNodes) {
                feature_host.handle(feature, stream_id, {}, true,
                                    session, stream_operations);
            }
            hooks.invalidate_feature(feature, session, stream_operations);
        }
        return true;
    }
    if (feature == FeatureKind::Scene || feature == FeatureKind::ActiveVessel) {
        return process_session_value(
            feature, stream_value, stream_is_null, session, stream_operations,
            hooks);
    }
    return true;
}

/// Parses and dispatches one stream result, including feature-specific errors.
/// Logs malformed input or RPC errors; some known feature errors are recoverable.
bool dispatch_stream_update_result(
    const std::uint8_t* result,
    std::size_t result_length,
    VesselSession& session,
    StreamOperations& stream_operations,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks) {
    std::size_t result_position = 0;
    std::uint64_t stream_id = 0;
    krpc::ProcedureResult parsed;
    bool has_result = false;

    while (result_position < result_length) {
        std::uint64_t result_key = 0;
        if (!krpc::read_varint(
                result, result_length, result_position, result_key)) {
            std::printf("Malformed kRPC stream result\n");
            return false;
        }
        const std::uint32_t result_field =
            static_cast<std::uint32_t>(result_key >> 3);
        const std::uint32_t result_wire =
            static_cast<std::uint32_t>(result_key & 7);
        if (result_field == 1 && result_wire == 0) {
            if (!krpc::read_varint(
                    result, result_length, result_position, stream_id)) {
                std::printf("Malformed kRPC stream ID\n");
                return false;
            }
        } else if (result_field == 2 && result_wire == 2) {
            const std::uint8_t* procedure_result = nullptr;
            std::size_t procedure_result_length = 0;
            if (!krpc::read_bytes_field(
                    result, result_length, result_position,
                    procedure_result, procedure_result_length)) {
                std::printf("Malformed kRPC procedure result\n");
                return false;
            }
            has_result = true;
            if (!krpc::parse_procedure_result(
                    procedure_result, procedure_result_length, parsed)) {
                std::printf("Malformed kRPC procedure result\n");
                return false;
            }
        } else if (!krpc::skip_field(
                       result, result_length, result_position, result_wire)) {
            std::printf("Malformed kRPC stream result field\n");
            return false;
        }
    }

    if (!has_result) {
        std::printf("Missing kRPC procedure result\n");
        return false;
    }
    if (parsed.has_error) {
        std::printf("kRPC stream %llu error in %s.%s: %s\n",
                    static_cast<unsigned long long>(stream_id),
                    parsed.error.service.c_str(), parsed.error.exception.c_str(),
                    parsed.error.description.c_str());
        const FeatureKind feature = feature_host.route(stream_id, session);
        if (feature == FeatureKind::ControlNodes) {
            feature_host.handle(feature, stream_id, {}, true,
                                session, stream_operations);
            hooks.invalidate_feature(feature, session, stream_operations);
            // The server ends failed streams; the refresh poll can still
            // query the node list and recover when nodes become available.
            return true;
        }
        if (feature == FeatureKind::ReadoutManeuverTime) {
            const auto nodes = session.flight_streams.find(
                FeatureKind::ControlNodes);
            if (nodes != kInvalidStreamId) {
                feature_host.handle(FeatureKind::ControlNodes, nodes, {}, true,
                                    session, stream_operations);
            }
            hooks.invalidate_feature(feature, session, stream_operations);
            return true;
        }
        if (feature == FeatureKind::ReadoutTargetSpeed ||
            feature == FeatureKind::ReadoutTargetDistance) {
            hooks.invalidate_feature(FeatureKind::ReadoutTargetVessel,
                                     session, stream_operations);
            return true;
        }
        if (feature == FeatureKind::ActiveVessel) {
            if (!session.session_streams.remove_feature(feature, stream_operations)) {
                std::printf("Failed to remove ended active-vessel stream\n");
            }
            if (!ensure_active_vessel_stream(session, stream_operations)) {
                std::printf("Failed to restart active-vessel stream; polling will retry\n");
            }
            return true;
        }
        return feature_host.route(stream_id, session) == FeatureKind::Unknown;
    }
    return dispatch_stream_value(
        stream_id, parsed.result.value, parsed.result.is_null,
        session, stream_operations, feature_host, hooks);
}

}  // namespace

bool process_session_value(
    FeatureKind feature, const std::vector<std::uint8_t>& value, bool is_null,
    VesselSession& session, StreamOperations& stream_operations,
    StreamUpdateHooks& hooks) {
    if (feature == FeatureKind::Scene) {
        if (is_null || value.empty()) return true;
        const std::uint32_t scene = decode_scene(value);
        if (scene == std::numeric_limits<std::uint32_t>::max()) {
            std::printf("Received invalid kRPC scene encoding\n");
            return true;
        }
        static bool first_scene_logged = false;
        if (!first_scene_logged) {
            first_scene_logged = true;
            std::printf("First kRPC scene value: decoded=%lu\n",
                        static_cast<unsigned long>(scene));
        }
        const SceneTransition transition = session.update_scene(scene);
        if (transition.changed) {
            hooks.publish_scene_change(scene);
        }
        if (transition.clear_vessel_streams) {
            hooks.clear_vessel_streams(session, stream_operations);
        }
        if (transition.changed && session.is_flight_scene()) {
            configure_observed_vessel(session, stream_operations, hooks);
        }
        return true;
    }
    if (feature == FeatureKind::ActiveVessel) {
        std::uint64_t vessel_id = 0;
        if (!is_null &&
            (value.empty() || !krpc::decode_u64(value, vessel_id))) {
            std::printf("Received invalid kRPC active-vessel encoding\n");
            return true;
        }
        const bool changed = session.set_observed_active_vessel(vessel_id);
        if (vessel_id == 0) {
            if (changed && (session.has_vessel_streams() ||
                            session.active_vessel_id != 0)) {
                hooks.clear_vessel_streams(session, stream_operations);
            }
        } else if (session.is_flight_scene() && (changed ||
                   session.needs_vessel_configuration())) {
            configure_observed_vessel(session, stream_operations, hooks);
        }
        return true;
    }
    return false;
}

bool reconcile_active_vessel(
    VesselSession& session, StreamOperations& stream_operations,
    StreamUpdateHooks& hooks) {
    return configure_observed_vessel(session, stream_operations, hooks);
}

bool ensure_active_vessel_stream(
    VesselSession& session, StreamOperations& stream_operations) {
    if (session.session_streams.find(FeatureKind::ActiveVessel) !=
        kInvalidStreamId) return true;
    return session.session_streams.add(
        {FeatureKind::ActiveVessel, "SpaceCenter", "get_ActiveVessel", 0.0f},
        {}, stream_operations);
}

std::vector<StreamBinding> telemetry_refresh_bindings(
    const VesselSession& session) {
    std::vector<StreamBinding> result;
    const StreamRegistry* registries[] = {
        &session.flight_streams, &session.navball_streams,
        &session.readout_streams,
    };
    for (const StreamRegistry* registry : registries) {
        for (const StreamBinding& binding : registry->bindings()) {
            if (feature_metadata(binding.spec.feature).telemetry_refresh) {
                result.push_back(binding);
            }
        }
    }
    return result;
}

bool process_telemetry_refresh(
    const std::vector<std::uint8_t>& response,
    const std::vector<StreamBinding>& bindings,
    VesselSession& session,
    StreamOperations& stream_operations,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks) {
    const std::uint8_t* rpc = nullptr;
    std::size_t rpc_length = 0;
    if (!krpc::find_nested_field(response, 2, rpc, rpc_length)) {
        std::printf("Malformed telemetry refresh response\n");
        return false;
    }
    std::vector<krpc::ProcedureResult> results;
    krpc::FieldReader reader(rpc, rpc_length);
    std::uint32_t field = 0;
    std::uint32_t wire = 0;
    while (reader.next(field, wire)) {
        if (field == 1 && wire == 2) {
            krpc::RpcErrorInfo error;
            if (krpc::parse_rpc_error(response, error)) {
                std::printf("Telemetry refresh error in %s.%s: %s\n",
                            error.service.c_str(), error.exception.c_str(),
                            error.description.c_str());
            } else {
                std::printf("Malformed telemetry refresh error\n");
            }
            return false;
        }
        if (field == 2 && wire == 2) {
            const std::uint8_t* data = nullptr;
            std::size_t length = 0;
            if (!reader.read_bytes(data, length) ||
                results.size() >= bindings.size()) {
                return false;
            }
            krpc::ProcedureResult result;
            if (!krpc::parse_procedure_result(data, length, result)) {
                std::printf("Malformed telemetry refresh result\n");
                return false;
            }
            results.push_back(std::move(result));
        } else if (!reader.skip(wire)) {
            return false;
        }
    }
    if (!reader.done() || results.size() != bindings.size()) {
        std::printf("Incomplete telemetry refresh response\n");
        return false;
    }
    for (std::size_t index = 0; index < bindings.size(); ++index) {
        const StreamBinding& binding = bindings[index];
        if (feature_host.route(binding.stream_id, session) !=
            binding.spec.feature) {
            continue;
        }
        const krpc::ProcedureResult& result = results[index];
        if (result.has_error) {
            std::printf("Telemetry refresh failed in %s.%s: %s\n",
                        result.error.service.c_str(),
                        result.error.exception.c_str(),
                        result.error.description.c_str());
            if (binding.spec.feature == FeatureKind::ControlNodes) {
                feature_host.handle(binding.spec.feature, binding.stream_id,
                                    {}, true, session, stream_operations);
            }
            hooks.invalidate_feature(binding.spec.feature, session, stream_operations);
        } else if (!feature_host.handle(
                       binding.spec.feature, binding.stream_id, result.result.value,
                       result.result.is_null, session, stream_operations)) {
            std::printf("Invalid telemetry refresh value for stream %llu\n",
                        static_cast<unsigned long long>(binding.stream_id));
            if (binding.spec.feature == FeatureKind::ControlNodes) {
                feature_host.handle(binding.spec.feature, binding.stream_id,
                                    {}, true, session, stream_operations);
            }
            hooks.invalidate_feature(binding.spec.feature, session, stream_operations);
        }
    }
    return true;
}

bool process_stream_update(
    const std::vector<std::uint8_t>& update,
    VesselSession& session,
    StreamOperations& stream_operations,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks) {
    const std::uint8_t* stream_update = nullptr;
    std::size_t stream_update_length = 0;
    if (!krpc::find_nested_field(
            update.data(), update.size(), 3,
            stream_update, stream_update_length)) {
        return true;
    }

    std::size_t position = 0;
    while (position < stream_update_length) {
        std::uint64_t key = 0;
        if (!krpc::read_varint(
                stream_update, stream_update_length, position, key)) {
            std::printf("Malformed kRPC stream update\n");
            return false;
        }
        const std::uint32_t field =
            static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type =
            static_cast<std::uint32_t>(key & 7);
        if (field == 1 && wire_type == 2) {
            const std::uint8_t* result = nullptr;
            std::size_t result_length = 0;
            if (!krpc::read_bytes_field(
                    stream_update, stream_update_length,
                    position, result, result_length)) {
                std::printf("Malformed kRPC stream result\n");
                return false;
            }
            if (!dispatch_stream_update_result(
                result, result_length, session, stream_operations,
                feature_host, hooks)) {
                return false;
            }
        } else if (!krpc::skip_field(
                       stream_update, stream_update_length,
                       position, wire_type)) {
            std::printf("Malformed kRPC stream update field\n");
            return false;
        }
    }
    return true;
}

}  // namespace kcan
