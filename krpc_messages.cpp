/*
 * KCAN Controller kRPC protobuf message parser implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/messages.h"

#include "krpc/wire.h"

#include <cmath>
#include <cstring>
#include <utility>

namespace krpc {

bool find_nested_field(const std::vector<std::uint8_t>& message,
                       std::uint32_t field_number,
                       const std::uint8_t*& nested,
                       std::size_t& nested_length) {
    return find_nested_field(message.data(), message.size(),
                             field_number, nested, nested_length);
}

bool find_nested_field(const std::uint8_t* message,
                       std::size_t message_length,
                       std::uint32_t field_number,
                       const std::uint8_t*& nested,
                       std::size_t& nested_length) {
    FieldReader reader(message, message_length);
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field == field_number && wire_type == 2) {
            return reader.read_bytes(nested, nested_length);
        }
        if (!reader.skip(wire_type)) {
            return false;
        }
    }
    return false;
}

namespace {

/// Parses error text fields into error only after the entire message is valid.
bool parse_rpc_error_fields(const std::uint8_t* data,
                            std::size_t length,
                            RpcErrorInfo& error) {
    FieldReader reader(data, length);
    RpcErrorInfo parsed;
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field >= 1 && field <= 4 && wire_type == 2) {
            const std::uint8_t* text = nullptr;
            std::size_t text_length = 0;
            if (!reader.read_bytes(text, text_length)) {
                return false;
            }
            switch (field) {
                case 1:
                    parsed.service.assign(
                        reinterpret_cast<const char*>(text), text_length);
                    break;
                case 2:
                    parsed.exception.assign(
                        reinterpret_cast<const char*>(text), text_length);
                    break;
                case 3:
                    parsed.description.assign(
                        reinterpret_cast<const char*>(text), text_length);
                    break;
                case 4:
                    parsed.stack_trace.assign(
                        reinterpret_cast<const char*>(text), text_length);
                    break;
            }
        } else if (!reader.skip(wire_type)) {
            return false;
        }
    }
    if (!reader.done()) {
        return false;
    }
    error = std::move(parsed);
    return true;
}

/// Finds and parses the first error field within a procedure result.
bool parse_procedure_result_error(const std::uint8_t* data,
                                  std::size_t length,
                                  RpcErrorInfo& error) {
    FieldReader reader(data, length);
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field == 1 && wire_type == 2) {
            const std::uint8_t* encoded = nullptr;
            std::size_t encoded_length = 0;
            return reader.read_bytes(encoded, encoded_length) &&
                   parse_rpc_error_fields(
                       encoded, encoded_length, error);
        }
        if (!reader.skip(wire_type)) {
            return false;
        }
    }
    return false;
}

}  // namespace

bool parse_procedure_error(const std::uint8_t* result,
                           std::size_t result_length,
                           RpcErrorInfo& error) {
    return parse_procedure_result_error(result, result_length, error);
}

bool parse_procedure_result(const std::uint8_t* data,
                            std::size_t length,
                            ProcedureResult& result) {
    FieldReader reader(data, length);
    std::uint32_t field = 0;
    std::uint32_t wire = 0;
    while (reader.next(field, wire)) {
        if (field == 1 && wire == 2) {
            const std::uint8_t* error = nullptr;
            std::size_t error_length = 0;
            if (!reader.read_bytes(error, error_length) ||
                !parse_rpc_error_fields(error, error_length, result.error)) {
                return false;
            }
            result.has_error = true;
        } else if (field == 2 && wire == 2) {
            const std::uint8_t* value = nullptr;
            std::size_t value_length = 0;
            if (!reader.read_bytes(value, value_length)) {
                return false;
            }
            result.result.value.assign(value, value + value_length);
        } else if (field == 3 && wire == 0) {
            std::uint64_t is_null = 0;
            if (!reader.read_varint(is_null)) {
                return false;
            }
            result.result.is_null = is_null != 0;
        } else if (!reader.skip(wire)) {
            return false;
        }
    }
    return reader.done();
}

bool parse_connection_response(const std::vector<std::uint8_t>& message,
                               unsigned int expected_protocol) {
    ConnectionResponseInfo response;
    return parse_connection_response_info(message, response) &&
           response.status == 0 &&
           response.has_protocol_version &&
           response.protocol_version == expected_protocol;
}

bool parse_connection_response_info(
    const std::vector<std::uint8_t>& message,
    ConnectionResponseInfo& response) {
    const std::uint8_t* encoded = nullptr;
    std::size_t encoded_length = 0;
    if (!find_nested_field(message, 5, encoded, encoded_length)) {
        return false;
    }
    FieldReader reader(encoded, encoded_length);
    ConnectionResponseInfo parsed;
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field == 1 && wire_type == 0) {
            std::uint64_t status = 0;
            if (!reader.read_varint(status) ||
                status > UINT32_MAX) {
                return false;
            }
            parsed.status = static_cast<std::uint32_t>(status);
            parsed.has_status = true;
        } else if (field == 4 && wire_type == 0) {
            std::uint64_t protocol = 0;
            if (!reader.read_varint(protocol) ||
                protocol > UINT32_MAX) {
                return false;
            }
            parsed.protocol_version =
                static_cast<std::uint32_t>(protocol);
            parsed.has_protocol_version = true;
        } else if (field == 2 && wire_type == 2) {
            const std::uint8_t* text = nullptr;
            std::size_t text_length = 0;
            if (!reader.read_bytes(text, text_length)) {
                return false;
            }
            parsed.message.assign(
                reinterpret_cast<const char*>(text), text_length);
        } else if (!reader.skip(wire_type)) {
            return false;
        }
    }
    if (!reader.done()) {
        return false;
    }
    response = std::move(parsed);
    return true;
}

bool parse_disconnect(const std::vector<std::uint8_t>& message,
                      DisconnectInfo& disconnect) {
    const std::uint8_t* encoded = nullptr;
    std::size_t encoded_length = 0;
    if (!find_nested_field(message, 6, encoded, encoded_length)) {
        return false;
    }

    DisconnectInfo parsed;
    FieldReader reader(encoded, encoded_length);
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field == 1 && wire_type == 0) {
            std::uint64_t reason = 0;
            if (!reader.read_varint(reason) ||
                reason > UINT32_MAX) {
                return false;
            }
            parsed.reason = static_cast<std::uint32_t>(reason);
        } else if (field == 2 && wire_type == 2) {
            const std::uint8_t* text = nullptr;
            std::size_t text_length = 0;
            if (!reader.read_bytes(text, text_length)) {
                return false;
            }
            parsed.message.assign(
                reinterpret_cast<const char*>(text), text_length);
        } else if (!reader.skip(wire_type)) {
            return false;
        }
    }
    if (!reader.done()) {
        return false;
    }
    disconnect = std::move(parsed);
    return true;
}

bool parse_rpc_error(const std::vector<std::uint8_t>& message,
                     RpcErrorInfo& error) {
    const std::uint8_t* encoded = nullptr;
    std::size_t encoded_length = 0;
    if (!find_nested_field(message, 2, encoded, encoded_length)) {
        return false;
    }

    FieldReader response_reader(encoded, encoded_length);
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    RpcErrorInfo parsed;
    bool found_error = false;
    while (response_reader.next(field, wire_type)) {
        if (field == 1 && wire_type == 2) {
            const std::uint8_t* error_bytes = nullptr;
            std::size_t error_length = 0;
            if (!response_reader.read_bytes(error_bytes, error_length) ||
                !parse_rpc_error_fields(
                    error_bytes, error_length, parsed)) {
                return false;
            }
            found_error = true;
        } else if (field == 2 && wire_type == 2) {
            const std::uint8_t* result_bytes = nullptr;
            std::size_t result_length = 0;
            if (!response_reader.read_bytes(result_bytes, result_length)) {
                return false;
            }
            RpcErrorInfo procedure_error;
            if (parse_procedure_result_error(
                    result_bytes, result_length, procedure_error)) {
                parsed = std::move(procedure_error);
                found_error = true;
            }
        } else if (!response_reader.skip(wire_type)) {
            return false;
        }
    }
    if (!response_reader.done() || !found_error) {
        return false;
    }
    error = std::move(parsed);
    return true;
}

bool parse_response_id(const std::vector<std::uint8_t>& envelope,
                       std::uint64_t& response_id) {
    response_id = 0;
    FieldReader reader(envelope.data(), envelope.size());
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field == 3 && wire_type == 0) {
            return reader.read_varint(response_id);
        }
        if (!reader.skip(wire_type)) {
            return false;
        }
    }
    return false;
}

bool parse_rpc_result(const std::vector<std::uint8_t>& response,
                      RpcResult& result) {
    result = {};
    const std::uint8_t* rpc_response = nullptr;
    std::size_t rpc_response_length = 0;
    bool saw_rpc_response = false;
    bool saw_error = false;
    FieldReader response_reader(response.data(), response.size());
    std::uint32_t outer_field = 0;
    std::uint32_t outer_wire = 0;
    while (response_reader.next(outer_field, outer_wire)) {
        if (outer_field == 1 && outer_wire == 2) {
            saw_error = true;
            if (!response_reader.skip(outer_wire)) {
                return false;
            }
        } else if (outer_field == 2 && outer_wire == 2) {
            if (saw_rpc_response ||
                !response_reader.read_bytes(rpc_response,
                                            rpc_response_length)) {
                return false;
            }
            saw_rpc_response = true;
        } else if (!response_reader.skip(outer_wire)) {
            return false;
        }
    }
    if (!saw_rpc_response || saw_error || !response_reader.done()) {
        return false;
    }

    FieldReader rpc_reader(rpc_response, rpc_response_length);
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (rpc_reader.next(field, wire_type)) {
        if (field != 2 || wire_type != 2) {
            if (!rpc_reader.skip(wire_type)) {
                return false;
            }
            continue;
        }

        const std::uint8_t* procedure_result = nullptr;
        std::size_t procedure_result_length = 0;
        if (!rpc_reader.read_bytes(procedure_result,
                                   procedure_result_length)) {
            return false;
        }
        ProcedureResult parsed;
        if (!parse_procedure_result(procedure_result, procedure_result_length,
                                    parsed) || parsed.has_error) {
            return false;
        }
        result = std::move(parsed.result);
        return true;
    }
    return false;
}

bool parse_rpc_batch_result(const std::vector<std::uint8_t>& response,
                            std::size_t expected_result_count) {
    const std::uint8_t* rpc_response = nullptr;
    std::size_t rpc_response_length = 0;
    bool saw_rpc_response = false;
    bool saw_error = false;
    FieldReader response_reader(response.data(), response.size());
    std::uint32_t outer_field = 0;
    std::uint32_t outer_wire = 0;
    while (response_reader.next(outer_field, outer_wire)) {
        if (outer_field == 1 && outer_wire == 2) {
            saw_error = true;
            if (!response_reader.skip(outer_wire)) {
                return false;
            }
        } else if (outer_field == 2 && outer_wire == 2) {
            if (saw_rpc_response ||
                !response_reader.read_bytes(rpc_response,
                                            rpc_response_length)) {
                return false;
            }
            saw_rpc_response = true;
        } else if (!response_reader.skip(outer_wire)) {
            return false;
        }
    }
    if (!saw_rpc_response || saw_error || !response_reader.done()) {
        return false;
    }

    std::size_t result_count = 0;
    FieldReader rpc_reader(rpc_response, rpc_response_length);
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (rpc_reader.next(field, wire_type)) {
        if (field == 2 && wire_type == 2) {
            const std::uint8_t* procedure_result = nullptr;
            std::size_t procedure_result_length = 0;
            if (!rpc_reader.read_bytes(procedure_result,
                                       procedure_result_length)) {
                return false;
            }
            FieldReader result_reader(procedure_result,
                                      procedure_result_length);
            while (result_reader.next(field, wire_type)) {
                if (field == 1 && wire_type == 2) {
                    return false;
                }
                if (!result_reader.skip(wire_type)) {
                    return false;
                }
            }
            if (!result_reader.done()) {
                return false;
            }
            ++result_count;
        } else if (!rpc_reader.skip(wire_type)) {
            return false;
        }
    }
    return rpc_reader.done() && result_count == expected_result_count;
}

bool decode_u64(const std::vector<std::uint8_t>& value,
                std::uint64_t& decoded) {
    std::size_t position = 0;
    return read_varint(value.data(), value.size(), position, decoded) &&
           position == value.size();
}

bool decode_stream_id(const std::vector<std::uint8_t>& value,
                      std::uint64_t& stream_id) {
    stream_id = 0;
    FieldReader reader(value.data(), value.size());
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    bool found_stream_id = false;
    while (reader.next(field, wire_type)) {
        if (field == 1 && wire_type == 0) {
            if (!reader.read_varint(stream_id)) {
                return false;
            }
            found_stream_id = true;
            continue;
        }
        if (!reader.skip(wire_type)) {
            break;
        }
    }
    if (reader.done() && (found_stream_id || value.empty())) {
        return true;
    }

    // Older servers return the stream identifier directly as a varint.
    std::size_t position = 0;
    return read_varint(value.data(), value.size(), position, stream_id) &&
           position == value.size();
}

bool decode_float(const std::vector<std::uint8_t>& value,
                  float& decoded) {
    if (value.size() != sizeof(float)) {
        return false;
    }
    std::uint32_t bits =
        static_cast<std::uint32_t>(value[0]) |
        (static_cast<std::uint32_t>(value[1]) << 8) |
        (static_cast<std::uint32_t>(value[2]) << 16) |
        (static_cast<std::uint32_t>(value[3]) << 24);
    std::memcpy(&decoded, &bits, sizeof(decoded));
    return std::isfinite(static_cast<double>(decoded));
}

bool decode_double(const std::vector<std::uint8_t>& value,
                   double& decoded) {
    if (value.size() != sizeof(double)) {
        decoded = 0.0;
        return false;
    }
    std::uint64_t raw = 0;
    for (std::size_t i = 0; i < value.size(); ++i) {
        raw |= static_cast<std::uint64_t>(value[i]) << (i * 8);
    }
    std::memcpy(&decoded, &raw, sizeof(decoded));
    return std::isfinite(decoded);
}

bool decode_vector3(const std::vector<std::uint8_t>& value,
                    double& x, double& y, double& z) {
    double components[3] = {};
    std::size_t count = 0;
    FieldReader reader(value.data(), value.size());
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if ((field == 1 || (field >= 2 && field <= 3)) &&
            wire_type == 2) {
            const std::uint8_t* bytes = nullptr;
            std::size_t length = 0;
            if (count == 3 ||
                (field >= 2 && field != count + 1) ||
                !reader.read_bytes(bytes, length) ||
                length != sizeof(double)) {
                return false;
            }
            std::uint64_t raw = 0;
            for (std::size_t i = 0; i < sizeof(raw); ++i) {
                raw |= static_cast<std::uint64_t>(bytes[i]) << (i * 8);
            }
            std::memcpy(&components[count++], &raw, sizeof(raw));
        } else if (!reader.skip(wire_type)) {
            return false;
        }
    }
    if (!reader.done() || count != 3 ||
        !std::isfinite(components[0]) ||
        !std::isfinite(components[1]) ||
        !std::isfinite(components[2])) {
        return false;
    }
    x = components[0];
    y = components[1];
    z = components[2];
    return true;
}

bool decode_quaternion(const std::vector<std::uint8_t>& value,
                       double& w, double& x, double& y, double& z) {
    double components[4] = {};
    std::size_t count = 0;
    FieldReader reader(value.data(), value.size());
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field >= 1 && field <= 4 && wire_type == 2) {
            const std::uint8_t* bytes = nullptr;
            std::size_t length = 0;
            if (count == 4 || !reader.read_bytes(bytes, length) ||
                length != sizeof(double)) {
                return false;
            }
            if (field >= 2 && field != count + 1) {
                return false;
            }
            std::uint64_t raw = 0;
            for (std::size_t i = 0; i < sizeof(raw); ++i) {
                raw |= static_cast<std::uint64_t>(bytes[i]) << (i * 8);
            }
            std::memcpy(&components[count++], &raw, sizeof(raw));
        } else if (!reader.skip(wire_type)) {
            return false;
        }
    }
    if (!reader.done() || count != 4) {
        return false;
    }
    for (double component : components) {
        if (!std::isfinite(component)) {
            return false;
        }
    }
    x = components[0];
    y = components[1];
    z = components[2];
    w = components[3];
    const double length = std::sqrt(w * w + x * x + y * y + z * z);
    if (!std::isfinite(length) || length <= 0.0) {
        return false;
    }
    w /= length;
    x /= length;
    y /= length;
    z /= length;
    return true;
}

bool decode_vector_magnitude(const std::vector<std::uint8_t>& value,
                             double& magnitude) {
    double x = 0.0, y = 0.0, z = 0.0;
    if (!decode_vector3(value, x, y, z)) return false;
    magnitude = std::hypot(x, y, z);
    return std::isfinite(magnitude);
}

bool decode_first_object_id(const std::vector<std::uint8_t>& value,
                            std::uint64_t& object_id) {
    FieldReader reader(value.data(), value.size());
    std::uint32_t field = 0;
    std::uint32_t wire = 0;
    bool found = false;
    while (reader.next(field, wire)) {
        if (field == 1 && wire == 2) {
            const std::uint8_t* item = nullptr;
            std::size_t item_length = 0;
            std::size_t position = 0;
            std::uint64_t decoded = 0;
            if (!reader.read_bytes(item, item_length) ||
                !read_varint(item, item_length, position, decoded) ||
                position != item_length || decoded == 0) {
                return false;
            }
            if (!found) object_id = decoded;
            found = true;
        } else if (!reader.skip(wire)) {
            return false;
        }
    }
    return reader.done() && found;
}

bool parse_resource_names(const std::vector<std::uint8_t>& value,
                          std::vector<std::string>& names) {
    names.clear();
    FieldReader reader(value.data(), value.size());
    std::uint32_t field = 0;
    std::uint32_t wire_type = 0;
    while (reader.next(field, wire_type)) {
        if (field == 1 && wire_type == 2) {
            const std::uint8_t* item = nullptr;
            std::size_t item_length = 0;
            if (!reader.read_bytes(item, item_length)) {
                return false;
            }
            FieldReader item_reader(item, item_length);
            std::uint64_t string_length = 0;
            if (!item_reader.read_varint(string_length) ||
                string_length != item_length - item_reader.position()) {
                return false;
            }
            names.emplace_back(
                reinterpret_cast<const char*>(item +
                    item_reader.position()),
                static_cast<std::size_t>(string_length));
        } else if (!reader.skip(wire_type)) {
            return false;
        }
    }
    return reader.done();
}

}  // namespace krpc
