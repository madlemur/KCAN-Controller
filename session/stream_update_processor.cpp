/*
 * KCAN Controller kRPC stream update processing implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/stream_update_processor.h"

#include "krpc/feature.h"
#include "krpc/wire.h"
#include "session/feature_host.h"

#include <cstdio>

namespace kcan {

namespace {

void dispatch_stream_value(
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
        feature_host.handle(
            stream_id, stream_value, stream_is_null,
            session, stream_operations);
        return;
    }

    if (feature == FeatureKind::Scene) {
        if (stream_is_null || stream_value.empty()) {
            return;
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
            return;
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
        return;
    }

    if (feature == FeatureKind::ActiveVessel) {
        std::uint64_t new_vessel_id = 0;
        if (stream_is_null || stream_value.empty() ||
            !krpc::decode_u64(stream_value, new_vessel_id) ||
            !session.is_flight_scene()) {
            return;
        }
        if (session.update_active_vessel(new_vessel_id)) {
            hooks.clear_vessel_streams(session, stream_operations);
            if (!hooks.configure_vessel(
                    session, new_vessel_id, stream_operations,
                    stream_manager)) {
                std::printf(
                    "Failed to add streams for active vessel\n");
            }
        }
    }
}

void dispatch_stream_update_result(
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

    while (result_position < result_length) {
        std::uint64_t result_key = 0;
        if (!krpc::read_varint(
                result, result_length, result_position, result_key)) {
            break;
        }
        const std::uint32_t result_field =
            static_cast<std::uint32_t>(result_key >> 3);
        const std::uint32_t result_wire =
            static_cast<std::uint32_t>(result_key & 7);
        if (result_field == 1 && result_wire == 0) {
            krpc::read_varint(
                result, result_length, result_position, stream_id);
        } else if (result_field == 2 && result_wire == 2) {
            const std::uint8_t* procedure_result = nullptr;
            std::size_t procedure_result_length = 0;
            if (!krpc::read_bytes_field(
                    result, result_length, result_position,
                    procedure_result, procedure_result_length)) {
                break;
            }
            std::size_t procedure_position = 0;
            while (procedure_position < procedure_result_length) {
                std::uint64_t procedure_key = 0;
                if (!krpc::read_varint(
                        procedure_result, procedure_result_length,
                        procedure_position, procedure_key)) {
                    break;
                }
                const std::uint32_t procedure_field =
                    static_cast<std::uint32_t>(procedure_key >> 3);
                const std::uint32_t procedure_wire =
                    static_cast<std::uint32_t>(procedure_key & 7);
                if (procedure_field == 2 && procedure_wire == 2) {
                    const std::uint8_t* bytes = nullptr;
                    std::size_t bytes_length = 0;
                    if (!krpc::read_bytes_field(
                            procedure_result, procedure_result_length,
                            procedure_position, bytes, bytes_length)) {
                        break;
                    }
                    stream_value.clear();
                    if (bytes_length != 0) {
                        stream_value.assign(bytes, bytes + bytes_length);
                    }
                } else if (procedure_field == 3 && procedure_wire == 0) {
                    std::uint64_t null_value = 0;
                    krpc::read_varint(
                        procedure_result, procedure_result_length,
                        procedure_position, null_value);
                    stream_is_null = null_value != 0;
                } else if (!krpc::skip_field(
                               procedure_result, procedure_result_length,
                               procedure_position, procedure_wire)) {
                    break;
                }
            }
        } else if (!krpc::skip_field(
                       result, result_length, result_position, result_wire)) {
            break;
        }
    }

    dispatch_stream_value(
        stream_id, stream_value, stream_is_null,
        session, stream_operations, stream_manager, feature_host, hooks);
}

}  // namespace

void process_stream_update(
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
        return;
    }

    std::size_t position = 0;
    while (position < stream_update_length) {
        std::uint64_t key = 0;
        if (!krpc::read_varint(
                stream_update, stream_update_length, position, key)) {
            break;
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
                break;
            }
            dispatch_stream_update_result(
                result, result_length, session, stream_operations,
                stream_manager, feature_host, hooks);
        } else if (!krpc::skip_field(
                       stream_update, stream_update_length,
                       position, wire_type)) {
            break;
        }
    }
}

}  // namespace kcan
