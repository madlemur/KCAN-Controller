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
#include <utility>

namespace kcan {

namespace {

bool dispatch_stream_value(
    std::uint64_t stream_id,
    const std::vector<std::uint8_t>& stream_value,
    bool stream_is_null,
    VesselSession& session,
    StreamOperations& stream_operations,
    VesselStreamManager& stream_manager,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks) {
    const FeatureKind feature = feature_host.route(stream_id, session);
    if (feature != FeatureKind::Unknown &&
        feature != FeatureKind::Scene &&
        feature != FeatureKind::ActiveVessel) {
        if (!feature_host.handle(
            stream_id, stream_value, stream_is_null,
            session, stream_operations)) {
            std::printf("Invalid or unhandled value for kRPC stream %llu\n",
                        static_cast<unsigned long long>(stream_id));
            if (feature == FeatureKind::ControlNodes) {
                feature_host.handle(stream_id, {}, true, session, stream_operations);
            }
            hooks.invalidate_feature(feature, session, stream_operations);
        }
        return true;
    }
    if (feature == FeatureKind::Scene) {
        if (stream_is_null || stream_value.empty()) {
            return true;
        }
        std::size_t position = 0;
        std::uint64_t encoded_scene = 0;
        if (stream_value.size() > 5 ||
            !krpc::read_varint(
                stream_value.data(), stream_value.size(), position,
                encoded_scene) ||
            position != stream_value.size() || (encoded_scene & 1U) != 0 ||
            encoded_scene > 2U * static_cast<std::uint32_t>(
                                     Scene::Administration)) {
            std::printf("Received invalid kRPC scene encoding\n");
            return true;
        }
        // kRPC enum values use protobuf sint32 zigzag encoding.
        const std::uint32_t scene =
            static_cast<std::uint32_t>(encoded_scene >> 1);
        const SceneTransition transition = session.update_scene(scene);
        if (transition.changed) {
            hooks.publish_scene_change(scene);
        }
        if (transition.clear_vessel_streams) {
            hooks.clear_vessel_streams(session, stream_operations);
        }
        return true;
    }

    if (feature == FeatureKind::ActiveVessel) {
        if (stream_is_null) {
            if (session.has_vessel_streams()) {
                hooks.clear_vessel_streams(session, stream_operations);
            }
            return true;
        }
        std::uint64_t new_vessel_id = 0;
        if (stream_value.empty() ||
            !krpc::decode_u64(stream_value, new_vessel_id) ||
            !session.is_flight_scene()) {
            return true;
        }
        if (session.update_active_vessel(new_vessel_id)) {
            hooks.clear_vessel_streams(session, stream_operations);
            if (!hooks.configure_vessel(
                    session, new_vessel_id, stream_operations,
                    stream_manager)) {
                std::printf(
                    "Failed to add streams for active vessel\n");
                return false;
            }
        }
    }
    return true;
}

bool dispatch_stream_update_result(
    const std::uint8_t* result,
    std::size_t result_length,
    VesselSession& session,
    StreamOperations& stream_operations,
    VesselStreamManager& stream_manager,
    FeatureHost& feature_host,
    StreamUpdateHooks& hooks) {
    std::size_t result_position = 0;
    std::uint64_t stream_id = 0;
    std::vector<std::uint8_t> stream_value;
    bool stream_is_null = false;
    bool stream_error = false;
    bool has_result = false;
    krpc::RpcErrorInfo error;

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
            std::size_t procedure_position = 0;
            while (procedure_position < procedure_result_length) {
                std::uint64_t procedure_key = 0;
                if (!krpc::read_varint(
                        procedure_result, procedure_result_length,
                        procedure_position, procedure_key)) {
                    std::printf("Malformed kRPC procedure result field\n");
                    return false;
                }
                const std::uint32_t procedure_field =
                    static_cast<std::uint32_t>(procedure_key >> 3);
                const std::uint32_t procedure_wire =
                    static_cast<std::uint32_t>(procedure_key & 7);
                if (procedure_field == 1 && procedure_wire == 2) {
                    stream_error = true;
                    if (!krpc::parse_procedure_error(
                            procedure_result, procedure_result_length, error) ||
                        !krpc::skip_field(
                            procedure_result, procedure_result_length,
                            procedure_position, procedure_wire)) {
                        std::printf("Malformed kRPC stream error\n");
                        return false;
                    }
                } else if (procedure_field == 2 && procedure_wire == 2) {
                    const std::uint8_t* bytes = nullptr;
                    std::size_t bytes_length = 0;
                    if (!krpc::read_bytes_field(
                            procedure_result, procedure_result_length,
                            procedure_position, bytes, bytes_length)) {
                        std::printf("Malformed kRPC stream value\n");
                        return false;
                    }
                    stream_value.clear();
                    if (bytes_length != 0) {
                        stream_value.assign(bytes, bytes + bytes_length);
                    }
                } else if (procedure_field == 3 && procedure_wire == 0) {
                    std::uint64_t null_value = 0;
                    if (!krpc::read_varint(
                        procedure_result, procedure_result_length,
                        procedure_position, null_value)) {
                        std::printf("Malformed kRPC stream null flag\n");
                        return false;
                    }
                    stream_is_null = null_value != 0;
                } else if (!krpc::skip_field(
                               procedure_result, procedure_result_length,
                               procedure_position, procedure_wire)) {
                    std::printf("Malformed kRPC procedure result field\n");
                    return false;
                }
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
    if (stream_error) {
        std::printf("kRPC stream %llu error in %s.%s: %s\n",
                    static_cast<unsigned long long>(stream_id),
                    error.service.c_str(), error.exception.c_str(),
                    error.description.c_str());
#ifdef KCAN_FEATURE_READOUT
        const FeatureKind feature = feature_host.route(stream_id, session);
        if (feature == FeatureKind::ControlNodes) {
            feature_host.handle(stream_id, {}, true, session, stream_operations);
            hooks.invalidate_feature(feature, session, stream_operations);
            // The server ends failed streams; the refresh poll can still
            // query the node list and recover when nodes become available.
            return true;
        }
        if (feature == FeatureKind::ReadoutManeuverTime) {
            const auto nodes = session.flight_streams.find(
                FeatureKind::ControlNodes);
            if (nodes != kInvalidStreamId) {
                feature_host.handle(nodes, {}, true, session, stream_operations);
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
#endif
        return feature_host.route(stream_id, session) == FeatureKind::Unknown;
    }
    return dispatch_stream_value(
        stream_id, stream_value, stream_is_null,
        session, stream_operations, stream_manager, feature_host, hooks);
}

}  // namespace

std::vector<StreamBinding> telemetry_refresh_bindings(
    const VesselSession& session) {
    std::vector<StreamBinding> result;
    const StreamRegistry* registries[] = {
        &session.flight_streams, &session.navball_streams,
        &session.readout_streams,
    };
    for (const StreamRegistry* registry : registries) {
        for (const StreamBinding& binding : registry->bindings()) {
            switch (binding.spec.feature) {
            case FeatureKind::FlightAltitude:
            case FeatureKind::FlightSpeed:
            case FeatureKind::FlightVerticalSpeed:
            case FeatureKind::ControlStage:
            case FeatureKind::ManeuverDeltaV:
            case FeatureKind::NavballSAS:
            case FeatureKind::NavballRCS:
            case FeatureKind::NavballStatusTargetVessel:
            case FeatureKind::NavballStatusTargetBody:
            case FeatureKind::NavballStatusTargetDockingPort:
            case FeatureKind::NavballProgradeDirection:
            case FeatureKind::NavballRetrogradeDirection:
            case FeatureKind::NavballTargetDirection:
            case FeatureKind::NavballManeuverDirection:
#ifdef KCAN_FEATURE_READOUT
            case FeatureKind::ControlNodes:
            case FeatureKind::ReadoutGroundAltitude:
            case FeatureKind::ReadoutOrbitalSpeed:
            case FeatureKind::ReadoutSurfaceSpeed:
            case FeatureKind::ReadoutMissionTime:
            case FeatureKind::ReadoutApoapsis:
            case FeatureKind::ReadoutPeriapsis:
            case FeatureKind::ReadoutTargetSpeed:
            case FeatureKind::ReadoutManeuverTime:
            case FeatureKind::ReadoutSeaLevelAltitude:
            case FeatureKind::ReadoutTargetDistance:
            case FeatureKind::ReadoutTargetVessel:
            case FeatureKind::ReadoutTargetBody:
            case FeatureKind::ReadoutTargetDockingPort:
#endif
                result.push_back(binding);
                break;
            default:
                break;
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
    struct Result {
        krpc::RpcResult value;
        krpc::RpcErrorInfo error;
        bool failed = false;
    };
    std::vector<Result> results;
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
            std::vector<std::uint8_t> one_response;
            krpc::append_bytes(one_response, 2, data, length);
            std::vector<std::uint8_t> envelope;
            krpc::append_bytes(envelope, 2, one_response);
            Result result;
            if (!krpc::parse_rpc_result(envelope, result.value)) {
                if (!krpc::parse_procedure_error(data, length, result.error)) {
                    std::printf("Malformed telemetry refresh result\n");
                    return false;
                }
                result.failed = true;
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
        const Result& result = results[index];
        if (result.failed) {
            std::printf("Telemetry refresh failed in %s.%s: %s\n",
                        result.error.service.c_str(),
                        result.error.exception.c_str(),
                        result.error.description.c_str());
            if (binding.spec.feature == FeatureKind::ControlNodes) {
                feature_host.handle(binding.stream_id, {}, true,
                                    session, stream_operations);
            }
            hooks.invalidate_feature(binding.spec.feature, session, stream_operations);
        } else if (!feature_host.handle(
                       binding.stream_id, result.value.value,
                       result.value.is_null, session, stream_operations)) {
            std::printf("Invalid telemetry refresh value for stream %llu\n",
                        static_cast<unsigned long long>(binding.stream_id));
            if (binding.spec.feature == FeatureKind::ControlNodes) {
                feature_host.handle(binding.stream_id, {}, true,
                                    session, stream_operations);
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
    VesselStreamManager& stream_manager,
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
                stream_manager, feature_host, hooks)) {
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
