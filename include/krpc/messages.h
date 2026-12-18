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

/// Finds the first length-delimited field and returns a view into message.
/// The view is invalidated when the message buffer changes or is destroyed.
bool find_nested_field(const std::vector<std::uint8_t>& message,
                       std::uint32_t field_number,
                       const std::uint8_t*& nested,
                       std::size_t& nested_length);
/// Finds the first length-delimited field and returns a view into the input.
/// Returns false when the field is absent or parsing fails before it is found.
bool find_nested_field(const std::uint8_t* message,
                       std::size_t message_length,
                       std::uint32_t field_number,
                       const std::uint8_t*& nested,
                       std::size_t& nested_length);

/// Accepts a parsed connection response with status zero and the expected protocol.
/// A missing status defaults to zero; the protocol field must be present.
bool parse_connection_response(const std::vector<std::uint8_t>& message,
                               unsigned int expected_protocol);
/// Parses a connection response into response, leaving it unchanged on failure.
bool parse_connection_response_info(
    const std::vector<std::uint8_t>& message,
    ConnectionResponseInfo& response);
/// Parses a server disconnect into disconnect, leaving it unchanged on failure.
bool parse_disconnect(const std::vector<std::uint8_t>& message,
                      DisconnectInfo& disconnect);
/// Extracts the last parsed response-level or procedure-level RPC error.
/// Returns false if no error is found or the response envelope is malformed.
bool parse_rpc_error(const std::vector<std::uint8_t>& message,
                     RpcErrorInfo& error);
/// Extracts the first embedded error from a procedure result, if present.
bool parse_procedure_error(const std::uint8_t* result,
                           std::size_t result_length,
                           RpcErrorInfo& error);
/// Merges parsed fields into result so repeated embedded results retain earlier fields.
/// Returns false on malformed input; result may already have been modified.
bool parse_procedure_result(const std::uint8_t* data,
                            std::size_t length,
                            ProcedureResult& result);
/// Reads the first response ID, resetting response_id to zero before parsing.
/// Failure can leave a partially decoded value.
bool parse_response_id(const std::vector<std::uint8_t>& envelope,
                       std::uint64_t& response_id);
/// Extracts the first procedure result from a response, rejecting procedure errors.
/// Resets result before parsing and does not validate later procedure results.
bool parse_rpc_result(const std::vector<std::uint8_t>& response,
                      RpcResult& result);
/// Checks the result count and rejects embedded procedure errors or malformed fields.
bool parse_rpc_batch_result(const std::vector<std::uint8_t>& response,
                            std::size_t expected_result_count);

/// Decodes a varint only if it occupies the entire input; failure may modify decoded.
bool decode_u64(const std::vector<std::uint8_t>& value,
                std::uint64_t& decoded);
/// Decodes a stream ID from a message or the legacy raw-varint representation.
/// An empty message yields ID zero; failure may modify stream_id.
bool decode_stream_id(const std::vector<std::uint8_t>& value,
                      std::uint64_t& stream_id);
/// Decodes a finite little-endian float; non-finite values are written but rejected.
bool decode_float(const std::vector<std::uint8_t>& value,
                  float& decoded);
/// Decodes a finite little-endian double; wrong-length input sets decoded to zero.
/// Non-finite values are written but rejected.
bool decode_double(const std::vector<std::uint8_t>& value,
                   double& decoded);
/// Decodes exactly three finite double components, writing outputs only on success.
bool decode_vector3(const std::vector<std::uint8_t>& value,
                    double& x, double& y, double& z);
/// Decodes a kRPC Tuple4 quaternion in X, Y, Z, W order and normalizes it.
bool decode_quaternion(const std::vector<std::uint8_t>& value,
                       double& w, double& x, double& y, double& z);
/// Decodes a vector and writes its magnitude; rejects a non-finite magnitude.
bool decode_vector_magnitude(const std::vector<std::uint8_t>& value,
                             double& magnitude);
/// Extracts the first nonzero object ID, validating every encoded list item.
/// A later invalid item can cause failure after object_id was set.
bool decode_first_object_id(const std::vector<std::uint8_t>& value,
                            std::uint64_t& object_id);
/// Clears names and appends decoded resource names in order.
/// Returns false on malformed input; previously parsed names remain on failure.
bool parse_resource_names(const std::vector<std::uint8_t>& value,
                          std::vector<std::string>& names);

}  // namespace krpc
