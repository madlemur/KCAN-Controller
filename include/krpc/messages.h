/*
 * KCAN Controller kRPC protobuf message helpers.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace krpc {

struct RpcResult {
    std::vector<std::uint8_t> value;
    bool is_null = false;
};

struct DisconnectInfo {
    std::uint32_t reason = 0;
    std::string message;
};

struct ConnectionResponseInfo {
    std::uint32_t status = 0;
    std::uint32_t protocol_version = 0;
    std::string message;
    bool has_status = false;
    bool has_protocol_version = false;
};

struct RpcErrorInfo {
    std::string service;
    std::string exception;
    std::string description;
    std::string stack_trace;
};

struct ProcedureResult {
    RpcResult result;
    RpcErrorInfo error;
    bool has_error = false;
};

bool find_nested_field(const std::vector<std::uint8_t>& message,
                       std::uint32_t field_number,
                       const std::uint8_t*& nested,
                       std::size_t& nested_length);
bool find_nested_field(const std::uint8_t* message,
                       std::size_t message_length,
                       std::uint32_t field_number,
                       const std::uint8_t*& nested,
                       std::size_t& nested_length);

bool parse_connection_response(const std::vector<std::uint8_t>& message,
                               unsigned int expected_protocol);
bool parse_connection_response_info(
    const std::vector<std::uint8_t>& message,
    ConnectionResponseInfo& response);
bool parse_disconnect(const std::vector<std::uint8_t>& message,
                      DisconnectInfo& disconnect);
bool parse_rpc_error(const std::vector<std::uint8_t>& message,
                     RpcErrorInfo& error);
bool parse_procedure_error(const std::uint8_t* result,
                           std::size_t result_length,
                           RpcErrorInfo& error);
// Merges fields into result so repeated embedded results retain earlier fields.
bool parse_procedure_result(const std::uint8_t* data,
                            std::size_t length,
                            ProcedureResult& result);
bool parse_response_id(const std::vector<std::uint8_t>& envelope,
                       std::uint64_t& response_id);
bool parse_rpc_result(const std::vector<std::uint8_t>& response,
                      RpcResult& result);
bool parse_rpc_batch_result(const std::vector<std::uint8_t>& response,
                            std::size_t expected_result_count);

bool decode_u64(const std::vector<std::uint8_t>& value,
                std::uint64_t& decoded);
bool decode_stream_id(const std::vector<std::uint8_t>& value,
                      std::uint64_t& stream_id);
bool decode_float(const std::vector<std::uint8_t>& value,
                  float& decoded);
bool decode_double(const std::vector<std::uint8_t>& value,
                   double& decoded);
bool decode_vector3(const std::vector<std::uint8_t>& value,
                    double& x, double& y, double& z);
bool decode_vector_magnitude(const std::vector<std::uint8_t>& value,
                             double& magnitude);
bool decode_first_object_id(const std::vector<std::uint8_t>& value,
                            std::uint64_t& object_id);
bool parse_resource_names(const std::vector<std::uint8_t>& value,
                          std::vector<std::string>& names);

}  // namespace krpc
