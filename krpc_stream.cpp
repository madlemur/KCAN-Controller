/*
 * KCAN Controller kRPC client and vessel stream handling.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc_stream.h"

#include "can_controller.h"
#include "kcan/protocol.h"
#include "status_display.h"

#include "lwip/inet.h"
#include "lwip/ip_addr.h"
#include "lwip/tcp.h"
#include "pico/cyw43_arch.h"
#include "pico/critical_section.h"
#include "pico/stdlib.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr unsigned int kProtocolVersion = 2;
constexpr int kReceiveTimeoutMs = 50;
constexpr std::uint32_t kJoystickTimeoutMs = KCAN_JOYSTICK_TIMEOUT_MS;
constexpr std::uint32_t kTrafficUpdateIntervalMs = 2000;
static_assert(kJoystickTimeoutMs > 0);
std::vector<std::uint8_t> received_bytes;
critical_section_t krpc_receive_lock;
std::atomic<bool> tcp_connected{false};
std::atomic<bool> tcp_closed{false};
std::uint64_t next_request_id = 1;
std::atomic<std::uint32_t> network_rx_bytes{0};
std::atomic<std::uint32_t> network_tx_bytes{0};

struct Buffer {
    std::vector<std::uint8_t> data;
};

std::vector<Buffer> pending_stream_updates;

std::uint32_t rate_per_second(std::uint64_t count,
                              std::uint32_t elapsed_ms) {
    const std::uint64_t rate = count * 1000 / elapsed_ms;
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(rate, UINT32_MAX));
}

void update_traffic_display(std::uint32_t now_ms,
                            std::uint32_t& last_update_ms) {
    const std::uint32_t elapsed_ms = now_ms - last_update_ms;
    if (elapsed_ms < kTrafficUpdateIntervalMs) {
        return;
    }
    last_update_ms = now_ms;

    const std::uint64_t network_bytes =
        static_cast<std::uint64_t>(
            network_rx_bytes.exchange(0, std::memory_order_acq_rel)) +
        network_tx_bytes.exchange(0, std::memory_order_acq_rel);
    std::uint32_t can_rx_frames = 0;
    std::uint32_t can_tx_frames = 0;
    can_take_traffic_counts(can_rx_frames, can_tx_frames);

    const std::uint64_t can_frames =
        static_cast<std::uint64_t>(can_rx_frames) + can_tx_frames;
    status_display_set_traffic(
        rate_per_second(network_bytes, elapsed_ms),
        rate_per_second(can_frames, elapsed_ms));
}

struct ResourceStream {
    std::uint64_t stream_id;
    std::size_t resource_index;
    bool is_capacity;
};

struct ResourceReading {
    float amount;
    float capacity;
    bool has_amount;
    bool has_capacity;
};

struct SequenceTracker {
    std::uint16_t last_sequence;
    bool initialized;
};

bool accept_sequence(SequenceTracker& tracker, std::uint16_t sequence) {
    if (!tracker.initialized) {
        tracker.last_sequence = sequence;
        tracker.initialized = true;
        return true;
    }

    const std::uint16_t distance =
        static_cast<std::uint16_t>(sequence - tracker.last_sequence);
    if (distance == 0 || distance >= 0x8000) {
        return false;
    }
    tracker.last_sequence = sequence;
    return true;
}

void append_u32(Buffer& buffer, std::uint32_t value) {
    for (std::uint8_t i = 0; i < 4; ++i) {
        buffer.data.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
    }
}

void append_varint(Buffer& buffer, std::uint64_t value) {
    do {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        if (value != 0) {
            byte |= 0x80;
        }
        buffer.data.push_back(byte);
    } while (value != 0);
}

void append_key(Buffer& buffer, std::uint32_t field,
                std::uint32_t wire_type) {
    append_varint(buffer, (static_cast<std::uint64_t>(field) << 3) | wire_type);
}

void append_bytes(Buffer& buffer, std::uint32_t field,
                  const std::uint8_t* value, std::size_t length) {
    append_key(buffer, field, 2);
    append_varint(buffer, length);
    buffer.data.insert(buffer.data.end(), value, value + length);
}

void append_bytes(Buffer& buffer, std::uint32_t field,
                  const Buffer& value) {
    append_bytes(buffer, field, value.data.data(), value.data.size());
}

void append_string(Buffer& buffer, std::uint32_t field,
                   const char* value) {
    append_bytes(buffer, field,
                 reinterpret_cast<const std::uint8_t*>(value),
                 std::strlen(value));
}

void append_u32_field(Buffer& buffer, std::uint32_t field,
                      std::uint32_t value) {
    append_key(buffer, field, 0);
    append_varint(buffer, value);
}

void append_u64_field(Buffer& buffer, std::uint32_t field,
                      std::uint64_t value) {
    append_key(buffer, field, 0);
    append_varint(buffer, value);
}

bool read_varint(const std::uint8_t* data, std::size_t length,
                 std::size_t& position, std::uint64_t& value) {
    value = 0;
    unsigned int shift = 0;
    while (position < length && shift < 64) {
        const std::uint8_t byte = data[position++];
        value |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) {
            return true;
        }
        shift += 7;
    }
    return false;
}

bool read_bytes_field(const std::uint8_t* data, std::size_t length,
                      std::size_t& position, const std::uint8_t*& value,
                      std::size_t& value_length) {
    std::uint64_t size = 0;
    if (!read_varint(data, length, position, size) ||
        position + size > length) {
        return false;
    }
    value = data + position;
    value_length = static_cast<std::size_t>(size);
    position += value_length;
    return true;
}

bool skip_field(const std::uint8_t* data, std::size_t length,
                std::size_t& position, std::uint32_t wire_type) {
    std::uint64_t value = 0;
    if (wire_type == 0) {
        return read_varint(data, length, position, value);
    }
    if (wire_type == 1) {
        if (position + 8 > length) return false;
        position += 8;
        return true;
    }
    if (wire_type == 2) {
        const std::uint8_t* bytes = nullptr;
        std::size_t bytes_length = 0;
        return read_bytes_field(data, length, position, bytes, bytes_length);
    }
    if (wire_type == 5) {
        if (position + 4 > length) return false;
        position += 4;
        return true;
    }
    return false;
}

bool encode_procedure_call(const char* service, const char* procedure,
                           const std::vector<Buffer>& arguments,
                           Buffer& call) {
    call.data.clear();
    append_string(call, 1, service);
    append_string(call, 2, procedure);
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        Buffer argument;
        append_u32_field(argument, 1, static_cast<std::uint32_t>(i));
        append_bytes(argument, 2, arguments[i]);

        append_bytes(call, 3, argument);
    }
    return true;
}

Buffer encode_request(const std::vector<Buffer>& calls,
                      std::uint64_t request_id) {
    Buffer request;
    for (const Buffer& call : calls) {
        append_bytes(request, 1, call);
    }
    append_u64_field(request, 2, request_id);

    Buffer message;
    append_bytes(message, 1, request);
    return message;
}

Buffer encode_connection_request(const char* name) {
    Buffer request;
    append_string(request, 2, name);
    append_u32_field(request, 4, kProtocolVersion);

    Buffer message;
    append_bytes(message, 4, request);
    return message;
}

void append_varint_struct(std::vector<std::uint8_t>& data,
                          std::uint64_t value);

bool send_framed(struct tcp_pcb* pcb, const Buffer& message) {
    std::vector<std::uint8_t> framed;
    append_varint_struct(framed, message.data.size());
    framed.insert(framed.end(), message.data.begin(), message.data.end());
    cyw43_arch_lwip_begin();
    if (tcp_sndbuf(pcb) < framed.size()) {
        cyw43_arch_lwip_end();
        return false;
    }
    if (tcp_write(pcb, framed.data(), framed.size(), TCP_WRITE_FLAG_COPY) != ERR_OK) {
        cyw43_arch_lwip_end();
        return false;
    }
    network_tx_bytes.fetch_add(static_cast<std::uint32_t>(framed.size()),
                               std::memory_order_relaxed);
    const bool success = tcp_output(pcb) == ERR_OK;
    cyw43_arch_lwip_end();
    return success;
}

void abort_tcp(struct tcp_pcb* pcb) {
    cyw43_arch_lwip_begin();
    tcp_abort(pcb);
    cyw43_arch_lwip_end();
}

void append_varint_struct(std::vector<std::uint8_t>& data,
                          std::uint64_t value) {
    do {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        if (value != 0) {
            byte |= 0x80;
        }
        data.push_back(byte);
    } while (value != 0);
}

err_t tcp_connected_callback(void* arg, struct tcp_pcb* pcb, err_t err) {
    (void)arg;
    (void)pcb;
    tcp_connected.store(err == ERR_OK, std::memory_order_release);
    return ERR_OK;
}

err_t tcp_receive_callback(void* arg, struct tcp_pcb* pcb,
                           struct pbuf* packet, err_t err) {
    (void)arg;
    if (err != ERR_OK) {
        tcp_closed.store(true, std::memory_order_release);
        return ERR_OK;
    }
    if (packet == nullptr) {
        tcp_closed.store(true, std::memory_order_release);
        return ERR_OK;
    }
    std::size_t received = 0;
    critical_section_enter_blocking(&krpc_receive_lock);
    for (struct pbuf* part = packet; part != nullptr; part = part->next) {
        received_bytes.insert(received_bytes.end(),
                              static_cast<const std::uint8_t*>(part->payload),
                              static_cast<const std::uint8_t*>(part->payload) +
                                  part->len);
        received += part->len;
    }
    critical_section_exit(&krpc_receive_lock);
    network_rx_bytes.fetch_add(static_cast<std::uint32_t>(received),
                               std::memory_order_relaxed);
    tcp_recved(pcb, received);
    pbuf_free(packet);
    return ERR_OK;
}

void tcp_error_callback(void* arg, err_t err) {
    (void)arg;
    (void)err;
    tcp_closed.store(true, std::memory_order_release);
}

bool pop_framed_message(Buffer& message) {
    critical_section_enter_blocking(&krpc_receive_lock);
    if (received_bytes.empty()) {
        critical_section_exit(&krpc_receive_lock);
        return false;
    }
    std::size_t position = 0;
    std::uint64_t size = 0;
    if (!read_varint(received_bytes.data(), received_bytes.size(),
                     position, size) ||
        position + size > received_bytes.size()) {
        critical_section_exit(&krpc_receive_lock);
        return false;
    }
    message.data.assign(received_bytes.begin() + position,
                        received_bytes.begin() + position + size);
    received_bytes.erase(received_bytes.begin(),
                         received_bytes.begin() + position + size);
    critical_section_exit(&krpc_receive_lock);
    return true;
}

bool receive_framed(struct tcp_pcb* pcb, Buffer& message) {
    (void)pcb;
    const std::uint32_t deadline = to_ms_since_boot(get_absolute_time()) + 5000;
    while (!tcp_closed.load(std::memory_order_acquire) &&
           to_ms_since_boot(get_absolute_time()) < deadline) {
        if (pop_framed_message(message)) {
            return true;
        }
        sleep_ms(10);
    }
    return false;
}

bool receive_message_available(struct tcp_pcb* pcb, Buffer& message) {
    (void)pcb;
    if (!pending_stream_updates.empty()) {
        message = std::move(pending_stream_updates.front());
        pending_stream_updates.erase(pending_stream_updates.begin());
        return true;
    }
    if (pop_framed_message(message)) {
        return true;
    }
    sleep_ms(10);
    return false;
}

bool parse_connection_response(const Buffer& message) {
    const std::uint8_t* data = message.data.data();
    const std::size_t length = message.data.size();
    std::size_t position = 0;
    while (position < length) {
        std::uint64_t key = 0;
        if (!read_varint(data, length, position, key)) return false;
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 5 && wire_type == 2) {
            const std::uint8_t* response = nullptr;
            std::size_t response_length = 0;
            if (!read_bytes_field(data, length, position,
                                  response, response_length)) {
                return false;
            }
            std::size_t response_position = 0;
            while (response_position < response_length) {
                std::uint64_t response_key = 0;
                if (!read_varint(response, response_length,
                                 response_position, response_key)) {
                    return false;
                }
                const std::uint32_t response_field =
                    static_cast<std::uint32_t>(response_key >> 3);
                const std::uint32_t response_wire =
                    static_cast<std::uint32_t>(response_key & 7);
                if (response_field == 1 && response_wire == 0) {
                    std::uint64_t status = 0;
                    if (!read_varint(response, response_length,
                                     response_position, status)) {
                        return false;
                    }
                    if (status != 0) return false;
                } else if (response_field == 4 && response_wire == 0) {
                    std::uint64_t protocol = 0;
                    if (!read_varint(response, response_length,
                                     response_position, protocol)) {
                        return false;
                    }
                    if (protocol != kProtocolVersion) return false;
                } else if (!skip_field(response, response_length,
                                       response_position, response_wire)) {
                    return false;
                }
            }
            return true;
        }
        if (!skip_field(data, length, position, wire_type)) return false;
    }
    return false;
}

bool parse_nested_field(const std::uint8_t* data, std::size_t length,
                        std::uint32_t field_number,
                        const std::uint8_t*& nested,
                        std::size_t& nested_length) {
    std::size_t position = 0;
    while (position < length) {
        std::uint64_t key = 0;
        if (!read_varint(data, length, position, key)) return false;
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == field_number && wire_type == 2) {
            return read_bytes_field(data, length, position,
                                    nested, nested_length);
        }
        if (!skip_field(data, length, position, wire_type)) return false;
    }
    return false;
}

bool parse_rpc_result(const Buffer& response, Buffer& value,
                      bool& is_null) {
    const std::uint8_t* data = response.data.data();
    const std::size_t length = response.data.size();
    std::size_t position = 0;
    const std::uint8_t* rpc_response = nullptr;
    std::size_t rpc_response_length = 0;
    bool response_has_error = false;

    while (position < length) {
        std::uint64_t key = 0;
        if (!read_varint(data, length, position, key)) return false;
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 1 && wire_type == 2) {
            if (!skip_field(data, length, position, wire_type)) {
                return false;
            }
            response_has_error = true;
        } else if (field == 2 && wire_type == 2) {
            if (!read_bytes_field(data, length, position,
                                  rpc_response, rpc_response_length)) {
                return false;
            }
        } else if (!skip_field(data, length, position, wire_type)) {
            return false;
        }
    }
    if (rpc_response == nullptr || response_has_error) return false;

    position = 0;
    while (position < rpc_response_length) {
        std::uint64_t key = 0;
        if (!read_varint(rpc_response, rpc_response_length,
                         position, key)) return false;
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 2 && wire_type == 2) {
            const std::uint8_t* procedure_result = nullptr;
            std::size_t procedure_result_length = 0;
            if (!read_bytes_field(rpc_response, rpc_response_length,
                                  position, procedure_result,
                                  procedure_result_length)) {
                return false;
            }
            std::size_t result_position = 0;
            bool procedure_has_error = false;
            while (result_position < procedure_result_length) {
                std::uint64_t result_key = 0;
                if (!read_varint(procedure_result, procedure_result_length,
                                 result_position, result_key)) return false;
                const std::uint32_t result_field =
                    static_cast<std::uint32_t>(result_key >> 3);
                const std::uint32_t result_wire =
                    static_cast<std::uint32_t>(result_key & 7);
                if (result_field == 1 && result_wire == 2) {
                    if (!skip_field(procedure_result,
                                    procedure_result_length,
                                    result_position, result_wire)) {
                        return false;
                    }
                    procedure_has_error = true;
                } else if (result_field == 2 && result_wire == 2) {
                    const std::uint8_t* result_value = nullptr;
                    std::size_t result_value_length = 0;
                    if (!read_bytes_field(procedure_result,
                                          procedure_result_length,
                                          result_position, result_value,
                                          result_value_length)) return false;
                    value.data.assign(result_value,
                                      result_value + result_value_length);
                } else if (result_field == 3 && result_wire == 0) {
                    std::uint64_t null_value = 0;
                    if (!read_varint(procedure_result,
                                     procedure_result_length,
                                     result_position, null_value)) return false;
                    is_null = null_value != 0;
                } else if (!skip_field(procedure_result,
                                       procedure_result_length,
                                       result_position, result_wire)) {
                    return false;
                }
            }
            return !procedure_has_error;
        }
        if (!skip_field(rpc_response, rpc_response_length,
                        position, wire_type)) return false;
    }
    return false;
}

bool parse_response_id(const std::uint8_t* data, std::size_t length,
                       std::uint64_t& response_id) {
    std::size_t position = 0;
    while (position < length) {
        std::uint64_t key = 0;
        if (!read_varint(data, length, position, key)) return false;
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 3 && wire_type == 0) {
            return read_varint(data, length, position, response_id);
        }
        if (!skip_field(data, length, position, wire_type)) return false;
    }
    return false;
}

bool invoke_rpc_calls(struct tcp_pcb* pcb, const std::vector<Buffer>& calls,
                      Buffer& response) {
    if (calls.empty()) {
        return false;
    }
    if (next_request_id == std::numeric_limits<std::uint64_t>::max()) {
        next_request_id = 1;
    }
    const std::uint64_t request_id = next_request_id++;
    const Buffer request = encode_request(calls, request_id);
    if (!send_framed(pcb, request)) {
        return false;
    }

    const std::uint32_t deadline =
        to_ms_since_boot(get_absolute_time()) + 5000;
    while (to_ms_since_boot(get_absolute_time()) < deadline) {
        Buffer received_response;
        if (!receive_framed(pcb, received_response)) {
            return false;
        }

        const std::uint8_t* nested = nullptr;
        std::size_t nested_length = 0;
        if (parse_nested_field(received_response.data.data(),
                               received_response.data.size(),
                               2, nested, nested_length)) {
            std::uint64_t response_id = 0;
            if (!parse_response_id(nested, nested_length, response_id) ||
                response_id != request_id) {
                return false;
            }
            response = std::move(received_response);
            return true;
        }

        if (parse_nested_field(received_response.data.data(),
                               received_response.data.size(),
                               3, nested, nested_length)) {
            pending_stream_updates.push_back(std::move(received_response));
        }
    }
    return false;
}

bool invoke_rpc(struct tcp_pcb* pcb, const char* service,
                const char* procedure,
                const std::vector<Buffer>& arguments,
                Buffer& result) {
    Buffer call;
    if (!encode_procedure_call(service, procedure, arguments, call)) {
        return false;
    }
    Buffer response;
    if (!invoke_rpc_calls(pcb, {call}, response)) {
        return false;
    }
    bool is_null = false;
    return parse_rpc_result(response, result, is_null) && !is_null;
}

bool parse_rpc_batch_result(const Buffer& response,
                            std::size_t expected_result_count) {
    const std::uint8_t* data = response.data.data();
    const std::size_t length = response.data.size();
    std::size_t position = 0;
    const std::uint8_t* rpc_response = nullptr;
    std::size_t rpc_response_length = 0;
    bool response_has_error = false;

    while (position < length) {
        std::uint64_t key = 0;
        if (!read_varint(data, length, position, key)) {
            return false;
        }
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 1 && wire_type == 2) {
            if (!skip_field(data, length, position, wire_type)) {
                return false;
            }
            response_has_error = true;
        } else if (field == 2 && wire_type == 2) {
            if (!read_bytes_field(data, length, position, rpc_response,
                                  rpc_response_length)) {
                return false;
            }
        } else if (!skip_field(data, length, position, wire_type)) {
            return false;
        }
    }
    if (response_has_error || rpc_response == nullptr) {
        return false;
    }

    std::size_t result_count = 0;
    position = 0;
    while (position < rpc_response_length) {
        std::uint64_t key = 0;
        if (!read_varint(rpc_response, rpc_response_length, position, key)) {
            return false;
        }
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 2 && wire_type == 2) {
            const std::uint8_t* procedure_result = nullptr;
            std::size_t procedure_result_length = 0;
            if (!read_bytes_field(rpc_response, rpc_response_length, position,
                                  procedure_result,
                                  procedure_result_length)) {
                return false;
            }

            bool procedure_has_error = false;
            std::size_t result_position = 0;
            while (result_position < procedure_result_length) {
                std::uint64_t result_key = 0;
                if (!read_varint(procedure_result,
                                 procedure_result_length,
                                 result_position, result_key)) {
                    return false;
                }
                const std::uint32_t result_field =
                    static_cast<std::uint32_t>(result_key >> 3);
                const std::uint32_t result_wire =
                    static_cast<std::uint32_t>(result_key & 7);
                if (result_field == 1 && result_wire == 2) {
                    if (!skip_field(procedure_result,
                                    procedure_result_length,
                                    result_position, result_wire)) {
                        return false;
                    }
                    procedure_has_error = true;
                } else if (!skip_field(procedure_result,
                                       procedure_result_length,
                                       result_position, result_wire)) {
                    return false;
                }
            }
            if (procedure_has_error) {
                return false;
            }
            ++result_count;
        } else if (!skip_field(rpc_response, rpc_response_length,
                               position, wire_type)) {
            return false;
        }
    }
    return result_count == expected_result_count;
}

bool invoke_rpc_batch(struct tcp_pcb* pcb,
                      const std::vector<Buffer>& calls) {
    Buffer response;
    return invoke_rpc_calls(pcb, calls, response) &&
           parse_rpc_batch_result(response, calls.size());
}

std::uint64_t decode_u64(const Buffer& value) {
    std::uint64_t decoded = 0;
    std::size_t position = 0;
    read_varint(value.data.data(), value.data.size(), position, decoded);
    return decoded;
}

bool decode_stream_id(const Buffer& value, std::uint64_t& stream_id) {
    std::size_t position = 0;
    while (position < value.data.size()) {
        std::uint64_t key = 0;
        if (!read_varint(value.data.data(), value.data.size(),
                         position, key)) {
            return false;
        }
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 1 && wire_type == 0) {
            return read_varint(value.data.data(), value.data.size(),
                               position, stream_id) &&
                   stream_id != 0;
        }
        if (!skip_field(value.data.data(), value.data.size(),
                        position, wire_type)) {
            return false;
        }
    }
    return false;
}

std::uint32_t decode_enum(const Buffer& value) {
    return static_cast<std::uint32_t>(decode_u64(value));
}

double decode_double(const Buffer& value) {
    if (value.data.size() != 8) {
        return 0.0;
    }
    std::uint64_t raw = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        raw |= static_cast<std::uint64_t>(value.data[i]) << (i * 8);
    }
    double decoded = 0.0;
    std::memcpy(&decoded, &raw, sizeof(decoded));
    return decoded;
}

Buffer encode_object_argument(std::uint64_t object_id) {
    Buffer argument;
    append_varint(argument, object_id);
    return argument;
}

Buffer encode_u64_argument(std::uint64_t value) {
    Buffer argument;
    append_varint(argument, value);
    return argument;
}

Buffer encode_bool_argument(bool value) {
    Buffer argument;
    append_varint(argument, value ? 1 : 0);
    return argument;
}

Buffer encode_string_argument(const std::string& value) {
    Buffer argument;
    append_varint(argument, value.size());
    argument.data.insert(argument.data.end(), value.begin(), value.end());
    return argument;
}

Buffer encode_float_argument(float value) {
    Buffer argument;
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    append_u32(argument, bits);
    return argument;
}

bool decode_float(const Buffer& value, float& decoded) {
    if (value.data.size() != sizeof(float)) {
        return false;
    }

    const std::uint32_t bits =
        static_cast<std::uint32_t>(value.data[0]) |
        (static_cast<std::uint32_t>(value.data[1]) << 8) |
        (static_cast<std::uint32_t>(value.data[2]) << 16) |
        (static_cast<std::uint32_t>(value.data[3]) << 24);
    std::memcpy(&decoded, &bits, sizeof(decoded));
    return std::isfinite(static_cast<double>(decoded));
}

bool decode_first_object_id(const Buffer& encoded, std::uint64_t& object_id) {
    std::size_t position = 0;
    object_id = 0;
    while (position < encoded.data.size()) {
        std::uint64_t key = 0;
        if (!read_varint(encoded.data.data(), encoded.data.size(), position,
                         key)) {
            return false;
        }
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 1 && wire_type == 2) {
            const std::uint8_t* item = nullptr;
            std::size_t item_length = 0;
            if (!read_bytes_field(encoded.data.data(), encoded.data.size(),
                                  position, item, item_length)) {
                return false;
            }

            std::size_t item_position = 0;
            while (item_position < item_length) {
                std::uint64_t item_key = 0;
                if (!read_varint(item, item_length, item_position, item_key)) {
                    return false;
                }
                const std::uint32_t item_field =
                    static_cast<std::uint32_t>(item_key >> 3);
                const std::uint32_t item_wire =
                    static_cast<std::uint32_t>(item_key & 7);
                if (item_field == 1 && item_wire == 0) {
                    return read_varint(item, item_length, item_position,
                                       object_id);
                }
                if (!skip_field(item, item_length, item_position, item_wire)) {
                    return false;
                }
            }

            item_position = 0;
            return read_varint(item, item_length, item_position, object_id);
        }
        if (!skip_field(encoded.data.data(), encoded.data.size(), position,
                        wire_type)) {
            return false;
        }
    }
    return true;
}

bool decode_vector_magnitude(const Buffer& encoded, double& magnitude) {
    double components[3] = {};
    bool found[3] = {};
    std::size_t position = 0;
    while (position < encoded.data.size()) {
        std::uint64_t key = 0;
        if (!read_varint(encoded.data.data(), encoded.data.size(), position,
                         key)) {
            return false;
        }
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field >= 1 && field <= 3 && wire_type == 1) {
            if (position + sizeof(std::uint64_t) > encoded.data.size()) {
                return false;
            }
            std::uint64_t bits = 0;
            for (std::size_t i = 0; i < sizeof(bits); ++i) {
                bits |= static_cast<std::uint64_t>(encoded.data[position + i])
                        << (i * 8);
            }
            position += sizeof(bits);
            const std::size_t component = field - 1;
            std::memcpy(&components[component], &bits, sizeof(bits));
            found[component] = true;
        } else if (!skip_field(encoded.data.data(), encoded.data.size(),
                               position, wire_type)) {
            return false;
        }
    }
    if (!found[0] || !found[1] || !found[2] ||
        !std::isfinite(components[0]) || !std::isfinite(components[1]) ||
        !std::isfinite(components[2])) {
        return false;
    }

    magnitude = std::sqrt(components[0] * components[0] +
                          components[1] * components[1] +
                          components[2] * components[2]);
    return std::isfinite(magnitude);
}

bool parse_resource_names(const Buffer& encoded,
                          std::vector<std::string>& names) {
    std::vector<std::string> decoded_names;
    std::size_t position = 0;
    while (position < encoded.data.size()) {
        std::uint64_t key = 0;
        if (!read_varint(encoded.data.data(), encoded.data.size(),
                         position, key)) {
            return false;
        }
        const std::uint32_t field = static_cast<std::uint32_t>(key >> 3);
        const std::uint32_t wire_type = static_cast<std::uint32_t>(key & 7);
        if (field == 1 && wire_type == 2) {
            const std::uint8_t* item = nullptr;
            std::size_t item_length = 0;
            if (!read_bytes_field(encoded.data.data(), encoded.data.size(),
                                  position, item, item_length)) {
                return false;
            }
            std::size_t string_position = 0;
            std::uint64_t string_length = 0;
            if (!read_varint(item, item_length, string_position,
                             string_length) ||
                string_length != item_length - string_position) {
                return false;
            }
            decoded_names.emplace_back(
                reinterpret_cast<const char*>(item + string_position),
                static_cast<std::size_t>(string_length));
        } else if (!skip_field(encoded.data.data(), encoded.data.size(),
                               position, wire_type)) {
            return false;
        }
    }

    names = std::move(decoded_names);
    return true;
}

bool load_resource_names(struct tcp_pcb* pcb, std::uint64_t vessel_id,
                         std::uint64_t& resources_id,
                         std::vector<std::string>& names) {
    Buffer resources_result;
    if (!invoke_rpc(pcb, "SpaceCenter", "Vessel_Resources",
                    {encode_object_argument(vessel_id)}, resources_result)) {
        return false;
    }
    resources_id = decode_u64(resources_result);
    if (resources_id == 0) {
        return false;
    }

    Buffer names_result;
    if (!invoke_rpc(pcb, "SpaceCenter", "Resources_get_Names",
                    {encode_object_argument(resources_id)}, names_result)) {
        return false;
    }
    return parse_resource_names(names_result, names);
}

template <typename Publisher, typename Message>
void enqueue_can_message(Publisher publisher, const Message& message) {
    const std::uint32_t deadline =
        to_ms_since_boot(get_absolute_time()) + 100;
    while (!publisher(message)) {
        if (to_ms_since_boot(get_absolute_time()) >= deadline) {
            std::printf("Dropped CAN publish message: queue timeout\n");
            return;
        }
        sleep_ms(1);
    }
}

bool send_resource_catalog(const std::vector<std::string>& names,
                           std::uint16_t generation) {
    if (names.size() > std::numeric_limits<std::uint16_t>::max()) {
        return false;
    }
    for (const std::string& name : names) {
        if (name.empty() ||
            name.size() > std::numeric_limits<std::uint8_t>::max()) {
            return false;
        }
    }

    const kcan::ResourceCatalogBegin begin = {
        generation,
        static_cast<std::uint16_t>(names.size()),
    };
    enqueue_can_message(can_publish_resource_catalog, begin);

    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::uint16_t resource_id =
            static_cast<std::uint16_t>(i + 1);
        const std::string& name = names[i];
        for (std::size_t offset = 0; offset < name.size();) {
            kcan::ResourceNameFragment fragment = {};
            fragment.generation = generation;
            fragment.resource_id = resource_id;
            fragment.total_length = static_cast<std::uint8_t>(name.size());
            fragment.offset = static_cast<std::uint8_t>(offset);
            fragment.length = static_cast<std::uint8_t>(
                std::min<std::size_t>(
                    kcan::kResourceNameFragmentBytes,
                    name.size() - offset));
            for (std::uint8_t j = 0; j < fragment.length; ++j) {
                fragment.bytes[j] =
                    static_cast<std::uint8_t>(name[offset + j]);
            }
            enqueue_can_message(can_publish_resource_name, fragment);
            offset += fragment.length;
        }
    }
    return true;
}

struct tcp_pcb* connect_tcp(const char* host, unsigned short port) {
    ip4_addr_t address_ip = {};
    if (!ip4addr_aton(host, &address_ip)) {
        return nullptr;
    }
    cyw43_arch_lwip_begin();
    struct tcp_pcb* pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (pcb == nullptr) {
        cyw43_arch_lwip_end();
        return nullptr;
    }
    ip_addr_t address = IPADDR4_INIT(address_ip.addr);
    tcp_connected.store(false, std::memory_order_release);
    tcp_closed.store(false, std::memory_order_release);
    tcp_arg(pcb, nullptr);
    tcp_recv(pcb, tcp_receive_callback);
    tcp_err(pcb, tcp_error_callback);
    if (tcp_connect(pcb, &address, port, tcp_connected_callback) != ERR_OK) {
        tcp_abort(pcb);
        cyw43_arch_lwip_end();
        return nullptr;
    }
    cyw43_arch_lwip_end();
    const std::uint32_t deadline =
        to_ms_since_boot(get_absolute_time()) + 5000;
    while (!tcp_connected.load(std::memory_order_acquire) &&
           !tcp_closed.load(std::memory_order_acquire) &&
           to_ms_since_boot(get_absolute_time()) < deadline) {
        sleep_ms(10);
    }
    return tcp_connected.load(std::memory_order_acquire) &&
                   !tcp_closed.load(std::memory_order_acquire)
               ? pcb
               : nullptr;
}

bool send_scene_change(std::uint32_t scene) {
    if (scene > static_cast<std::uint32_t>(kcan::Scene::Administration)) {
        std::printf("Received invalid kRPC scene value %lu\n",
                    static_cast<unsigned long>(scene));
        return false;
    }
    enqueue_can_message(can_publish_scene_change,
                        static_cast<kcan::Scene>(scene));
    return true;
}

bool add_stream(struct tcp_pcb* pcb, const char* service,
                const char* procedure,
                const std::vector<Buffer>& arguments,
                std::uint64_t& stream_id) {
    Buffer nested_call;
    if (!encode_procedure_call(service, procedure, arguments, nested_call)) {
        return false;
    }

    Buffer result;
    if (!invoke_rpc(pcb, "KRPC", "AddStream",
                    {nested_call}, result)) {
        return false;
    }
    return decode_stream_id(result, stream_id);
}

bool remove_stream(struct tcp_pcb* pcb, std::uint64_t stream_id) {
    Buffer result;
    return invoke_rpc(pcb, "KRPC", "RemoveStream",
                      {encode_u64_argument(stream_id)}, result);
}

bool set_stream_rate(struct tcp_pcb* pcb, std::uint64_t stream_id,
                     float rate) {
    Buffer result;
    return invoke_rpc(pcb, "KRPC", "SetStreamRate",
                      {encode_u64_argument(stream_id),
                       encode_float_argument(rate)},
                      result);
}

bool add_resource_stream(struct tcp_pcb* pcb, const char* procedure,
                         const std::string& name, std::uint64_t resources_id,
                         std::size_t resource_index, bool is_capacity,
                         std::vector<ResourceStream>& streams) {
    std::uint64_t stream_id = 0;
    if (!add_stream(pcb, "SpaceCenter", procedure,
                    {encode_object_argument(resources_id),
                     encode_string_argument(name)},
                    stream_id)) {
        return false;
    }
    if (!set_stream_rate(pcb, stream_id, 1.0f)) {
        if (!remove_stream(pcb, stream_id)) {
            std::printf("Failed to remove an unconfigured resource stream\n");
        }
        return false;
    }

    streams.push_back({stream_id, resource_index, is_capacity});
    return true;
}

const char* control_property_setter(std::uint8_t control_id) {
    switch (static_cast<kcan::VesselControl>(control_id)) {
        case kcan::VesselControl::SAS:
            return "Control_set_SAS";
        case kcan::VesselControl::RCS:
            return "Control_set_RCS";
        case kcan::VesselControl::Gear:
            return "Control_set_Gear";
        case kcan::VesselControl::Brakes:
            return "Control_set_Brakes";
        case kcan::VesselControl::Lights:
            return "Control_set_Lights";
        case kcan::VesselControl::Abort:
            return "Control_set_Abort";
        case kcan::VesselControl::ReactionWheels:
            return "Control_set_ReactionWheels";
        case kcan::VesselControl::EngineGimbals:
            return "Control_set_EngineGimbals";
        case kcan::VesselControl::Legs:
            return "Control_set_Legs";
        case kcan::VesselControl::Antennas:
            return "Control_set_Antennas";
        case kcan::VesselControl::CargoBays:
            return "Control_set_CargoBays";
        case kcan::VesselControl::Intakes:
            return "Control_set_Intakes";
        case kcan::VesselControl::Parachutes:
            return "Control_set_Parachutes";
        case kcan::VesselControl::Radiators:
            return "Control_set_Radiators";
        case kcan::VesselControl::ResourceHarvestersActive:
            return "Control_set_ResourceHarvestersActive";
        case kcan::VesselControl::SolarPanels:
            return "Control_set_SolarPanels";
    }
    return nullptr;
}

bool send_joystick_axes(struct tcp_pcb* pcb, std::uint64_t control_object_id,
                        kcan::Joystick joystick, float x, float y, float z) {
    const char* setters[3] = {};
    if (joystick == kcan::Joystick::Rotation) {
        setters[0] = "Control_set_Pitch";
        setters[1] = "Control_set_Yaw";
        setters[2] = "Control_set_Roll";
    } else if (joystick == kcan::Joystick::Translation) {
        setters[0] = "Control_set_Right";
        setters[1] = "Control_set_Up";
        setters[2] = "Control_set_Forward";
    } else {
        return false;
    }

    const float axes[3] = {x, y, z};
    std::vector<Buffer> calls;
    calls.reserve(3);
    for (std::size_t i = 0; i < 3; ++i) {
        Buffer call;
        if (!encode_procedure_call(
                "SpaceCenter", setters[i],
                {encode_object_argument(control_object_id),
                 encode_float_argument(axes[i])},
                call)) {
            return false;
        }
        calls.push_back(std::move(call));
    }
    return invoke_rpc_batch(pcb, calls);
}

void remove_streams(struct tcp_pcb* pcb,
                    const std::vector<std::uint64_t>& stream_ids) {
    for (const std::uint64_t stream_id : stream_ids) {
        if (stream_id != 0 && !remove_stream(pcb, stream_id)) {
            std::printf("Failed to remove kRPC stream %llu\n",
                        static_cast<unsigned long long>(stream_id));
        }
    }
}

void remove_resource_streams(
    struct tcp_pcb* pcb, const std::vector<ResourceStream>& streams) {
    for (const ResourceStream& stream : streams) {
        if (!remove_stream(pcb, stream.stream_id)) {
            std::printf("Failed to remove resource stream %llu\n",
                        static_cast<unsigned long long>(stream.stream_id));
        }
    }
}

}  // namespace

void krpc_stream_task(const char* host, unsigned short port) {
    critical_section_init(&krpc_receive_lock);
    std::uint32_t last_traffic_update_ms =
        to_ms_since_boot(get_absolute_time());
    while (true) {
        update_traffic_display(to_ms_since_boot(get_absolute_time()),
                               last_traffic_update_ms);
        received_bytes.clear();
        pending_stream_updates.clear();
        next_request_id = 1;
        status_display_set_krpc_status("CONNECTING");
        std::printf("Connecting to kRPC at %s:%u...\n", host, port);
        struct tcp_pcb* pcb = connect_tcp(host, port);
        if (pcb == nullptr) {
            std::printf("kRPC connection failed\n");
            status_display_set_krpc_status("OFFLINE");
            sleep_ms(5000);
            continue;
        }

        if (!send_framed(pcb,
                         encode_connection_request("KCAN Controller"))) {
            std::printf("kRPC handshake send failed\n");
            status_display_set_krpc_status("OFFLINE");
            abort_tcp(pcb);
            sleep_ms(5000);
            continue;
        }

        Buffer handshake;
        if (!receive_framed(pcb, handshake) ||
            !parse_connection_response(handshake)) {
            std::printf("kRPC handshake failed\n");
            status_display_set_krpc_status("OFFLINE");
            abort_tcp(pcb);
            sleep_ms(5000);
            continue;
        }
        std::printf("kRPC connected\n");
        status_display_set_krpc_status("CONNECTED");

        std::uint64_t scene_stream = 0;
        std::uint64_t active_vessel_stream = 0;
        if (!add_stream(pcb, "KRPC", "get_GameScene", {},
                        scene_stream) ||
            !add_stream(pcb, "SpaceCenter", "get_ActiveVessel", {},
                        active_vessel_stream)) {
            std::printf("Failed to add kRPC streams\n");
            status_display_set_krpc_status("ERROR");
            abort_tcp(pcb);
            sleep_ms(5000);
            continue;
        }

        std::uint64_t altitude_stream = 0;
        std::uint64_t speed_stream = 0;
        std::uint64_t vertical_speed_stream = 0;
        std::uint64_t sas_stream = 0;
        std::uint64_t rcs_stream = 0;
        std::uint64_t target_stream = 0;
        std::uint64_t stage_stream = 0;
        std::uint64_t nodes_stream = 0;
        std::uint64_t maneuver_delta_v_stream = 0;
        std::uint64_t maneuver_node_id = 0;
        std::uint64_t active_vessel_id = 0;
        std::uint64_t resources_id = 0;
        std::uint64_t control_object_id = 0;
        std::uint32_t last_scene =
            std::numeric_limits<std::uint32_t>::max();
        bool flight_streams_added = false;
        bool extended_action_groups_available = false;
        bool sas_active = false;
        bool rcs_active = false;
        bool has_target = false;
        std::uint16_t catalog_generation = 0;
        std::vector<std::uint64_t> flight_stream_ids;
        std::vector<ResourceStream> resource_streams;
        std::vector<ResourceReading> resource_readings;
        std::array<SequenceTracker, 16> button_sequences{};
        std::array<SequenceTracker, 251> action_group_sequences{};
        std::array<SequenceTracker, 2> joystick_sequences{};
        std::array<std::uint32_t, 2> joystick_last_update_ms{};
        std::array<bool, 2> joystick_input_active{};

        auto publish_empty_catalog = [&]() {
            ++catalog_generation;
            if (!send_resource_catalog({}, catalog_generation)) {
                std::printf("Failed to publish empty resource catalog\n");
            }
        };

        auto clear_vessel_streams = [&]() {
            remove_resource_streams(pcb, resource_streams);
            resource_streams.clear();
            resource_readings.clear();
            if (maneuver_delta_v_stream != 0 &&
                !remove_stream(pcb, maneuver_delta_v_stream)) {
                std::printf("Failed to remove maneuver delta-v stream\n");
            }
            maneuver_delta_v_stream = 0;
            maneuver_node_id = 0;
            remove_streams(pcb, flight_stream_ids);
            flight_stream_ids.clear();
            altitude_stream = 0;
            speed_stream = 0;
            vertical_speed_stream = 0;
            sas_stream = 0;
            rcs_stream = 0;
            target_stream = 0;
            stage_stream = 0;
            nodes_stream = 0;
            resources_id = 0;
            control_object_id = 0;
            active_vessel_id = 0;
            sas_active = false;
            rcs_active = false;
            has_target = false;
            can_set_navball_status({false, false, false});
            can_set_flight_vertical_speed(0);
            can_set_maneuver_delta_v_cm_per_s(0);
            can_set_current_stage(0);
            joystick_input_active.fill(false);
            flight_streams_added = false;
            extended_action_groups_available = false;
        };

        auto configure_vessel = [&](std::uint64_t vessel_id) {
            Buffer flight_result;
            if (!invoke_rpc(pcb, "SpaceCenter", "Vessel_Flight",
                            {encode_object_argument(vessel_id)},
                            flight_result)) {
                return false;
            }
            const std::uint64_t flight_object_id = decode_u64(flight_result);
            if (flight_object_id == 0) {
                return false;
            }
            if (!add_stream(pcb, "SpaceCenter", "Flight_get_Altitude",
                            {encode_object_argument(flight_object_id)},
                            altitude_stream)) {
                return false;
            }
            flight_stream_ids.push_back(altitude_stream);
            if (!add_stream(pcb, "SpaceCenter", "Flight_get_Speed",
                            {encode_object_argument(flight_object_id)},
                            speed_stream)) {
                remove_streams(pcb, flight_stream_ids);
                flight_stream_ids.clear();
                altitude_stream = 0;
                speed_stream = 0;
                return false;
            }
            flight_stream_ids.push_back(speed_stream);
            if (add_stream(pcb, "SpaceCenter",
                           "Flight_get_VerticalSpeed",
                           {encode_object_argument(flight_object_id)},
                           vertical_speed_stream)) {
                flight_stream_ids.push_back(vertical_speed_stream);
            } else {
                std::printf("Vertical speed stream unavailable\n");
            }
            active_vessel_id = vessel_id;
            flight_streams_added = true;

            auto add_optional_stream = [&](const char* procedure,
                                           std::uint64_t object_id,
                                           std::uint64_t& stream_id) {
                if (!add_stream(pcb, "SpaceCenter", procedure,
                                {encode_object_argument(object_id)},
                                stream_id)) {
                    std::printf("%s stream unavailable\n", procedure);
                    return false;
                }
                flight_stream_ids.push_back(stream_id);
                return true;
            };

            Buffer control_result;
            if (invoke_rpc(pcb, "SpaceCenter", "Vessel_Control",
                           {encode_object_argument(vessel_id)},
                           control_result)) {
                control_object_id = decode_u64(control_result);
            }
            if (control_object_id != 0) {
                Buffer action_group_probe;
                extended_action_groups_available = invoke_rpc(
                    pcb, "SpaceCenter", "Control_GetActionGroup",
                    {encode_object_argument(control_object_id),
                     encode_u64_argument(10)},
                    action_group_probe);
                if (!extended_action_groups_available) {
                    std::printf(
                        "Extended Action Groups unavailable; using groups 0-9\n");
                }
            } else {
                std::printf("Failed to obtain vessel control interface\n");
            }
            if (control_object_id != 0) {
                add_optional_stream("Control_get_SAS", control_object_id,
                                    sas_stream);
                add_optional_stream("Control_get_RCS", control_object_id,
                                    rcs_stream);
                add_optional_stream("Control_get_CurrentStage",
                                    control_object_id, stage_stream);
                add_optional_stream("Control_get_Nodes", control_object_id,
                                    nodes_stream);
            }
            add_optional_stream("Vessel_get_Target", vessel_id, target_stream);

            std::vector<std::string> names;
            if (!load_resource_names(pcb, vessel_id, resources_id, names)) {
                std::printf("Failed to retrieve vessel resource names\n");
                publish_empty_catalog();
                return true;
            }

            ++catalog_generation;
            if (!send_resource_catalog(names, catalog_generation)) {
                std::printf("Invalid or unpublishable vessel resource catalog\n");
                publish_empty_catalog();
                return true;
            }

            resource_readings.assign(names.size(), {0.0f, 0.0f, false, false});
            for (std::size_t i = 0; i < names.size(); ++i) {
                if (!add_resource_stream(
                        pcb, "Resources_Amount", names[i], resources_id, i,
                        false, resource_streams) ||
                    !add_resource_stream(
                        pcb, "Resources_Max", names[i], resources_id, i,
                        true, resource_streams)) {
                    std::printf("Failed to add vessel resource stream\n");
                    remove_resource_streams(pcb, resource_streams);
                    resource_streams.clear();
                    resource_readings.clear();
                    publish_empty_catalog();
                    break;
                }
            }
            return true;
        };

        auto apply_control_event = [&](const CanControlEvent& event) {
            if (last_scene !=
                    static_cast<std::uint32_t>(kcan::Scene::Flight) ||
                control_object_id == 0) {
                std::printf("Ignoring CAN control without an active Flight control\n");
                return;
            }

            if (event.type == CanControlEventType::Button) {
                const kcan::ButtonEvent& button = event.payload.button;
                if (button.button_id >= button_sequences.size()) {
                    std::printf("Unsupported vessel control ID %u\n",
                                static_cast<unsigned>(button.button_id));
                    return;
                }
                if (!accept_sequence(button_sequences[button.button_id],
                                     button.sequence)) {
                    return;
                }
                if (button.button_id ==
                        static_cast<std::uint8_t>(
                            kcan::VesselControl::Parachutes) &&
                    button.state == kcan::ButtonState::Released) {
                    return;
                }

                const char* procedure =
                    control_property_setter(button.button_id);
                Buffer result;
                if (procedure == nullptr ||
                    !invoke_rpc(
                        pcb, "SpaceCenter", procedure,
                        {encode_object_argument(control_object_id),
                         encode_bool_argument(
                             button.state == kcan::ButtonState::Pressed)},
                        result)) {
                    std::printf("Failed to apply vessel control ID %u\n",
                                static_cast<unsigned>(button.button_id));
                }
                return;
            }

            if (event.type == CanControlEventType::ActionGroup) {
                const kcan::ActionGroupEvent& action_group =
                    event.payload.action_group;
                if (action_group.group_id >= action_group_sequences.size()) {
                    std::printf("Invalid action group ID %u\n",
                                static_cast<unsigned>(action_group.group_id));
                    return;
                }
                if (!accept_sequence(
                        action_group_sequences[action_group.group_id],
                        action_group.sequence)) {
                    return;
                }
                if (action_group.state != kcan::ButtonState::Pressed) {
                    return;
                }
                if (action_group.group_id > 9 &&
                    !extended_action_groups_available) {
                    std::printf(
                        "Action group %u requires Extended Action Groups\n",
                        static_cast<unsigned>(action_group.group_id));
                    return;
                }

                Buffer result;
                if (!invoke_rpc(
                        pcb, "SpaceCenter", "Control_ToggleActionGroup",
                        {encode_object_argument(control_object_id),
                         encode_u64_argument(action_group.group_id)},
                        result)) {
                    std::printf("Failed to toggle action group %u\n",
                                static_cast<unsigned>(action_group.group_id));
                }
            }
        };

        auto apply_joystick_event = [&](const kcan::JoystickEvent& event) {
            if (last_scene !=
                    static_cast<std::uint32_t>(kcan::Scene::Flight) ||
                control_object_id == 0) {
                return;
            }

            const std::size_t index =
                static_cast<std::size_t>(event.joystick);
            if (index >= joystick_sequences.size() ||
                !accept_sequence(joystick_sequences[index],
                                event.sequence)) {
                return;
            }

            if (!send_joystick_axes(pcb, control_object_id, event.joystick,
                                    event.x, event.y, event.z)) {
                std::printf("Failed to apply %s joystick axes\n",
                            event.joystick == kcan::Joystick::Rotation
                                ? "rotation"
                                : "translation");
                return;
            }

            joystick_last_update_ms[index] =
                to_ms_since_boot(get_absolute_time());
            joystick_input_active[index] =
                event.x != 0.0f || event.y != 0.0f || event.z != 0.0f;
        };

        auto clear_stale_joystick_axes = [&]() {
            if (last_scene !=
                    static_cast<std::uint32_t>(kcan::Scene::Flight) ||
                control_object_id == 0) {
                return;
            }

            const std::uint32_t now_ms =
                to_ms_since_boot(get_absolute_time());
            for (std::size_t index = 0;
                 index < joystick_input_active.size(); ++index) {
                if (!joystick_input_active[index] ||
                    now_ms - joystick_last_update_ms[index] <
                        kJoystickTimeoutMs) {
                    continue;
                }
                const kcan::Joystick joystick =
                    static_cast<kcan::Joystick>(index);
                if (send_joystick_axes(pcb, control_object_id, joystick,
                                       0.0f, 0.0f, 0.0f)) {
                    joystick_input_active[index] = false;
                } else {
                    joystick_last_update_ms[index] = now_ms;
                    std::printf("Failed to clear stale joystick axes\n");
                }
            }
        };

        while (true) {
            update_traffic_display(to_ms_since_boot(get_absolute_time()),
                                   last_traffic_update_ms);
            if (tcp_closed.load(std::memory_order_acquire)) {
                std::printf("kRPC link closed; reconnecting\n");
                status_display_set_krpc_status("OFFLINE");
                break;
            }
            kcan::JoystickEvent joystick_event{};
            while (can_receive_joystick_event(joystick_event)) {
                apply_joystick_event(joystick_event);
            }

            CanControlEvent control_event{};
            while (can_receive_control_event(control_event)) {
                apply_control_event(control_event);
            }
            clear_stale_joystick_axes();

            Buffer update;
            if (!receive_message_available(pcb, update)) {
                continue;
            }

            const std::uint8_t* stream_update = nullptr;
            std::size_t stream_update_length = 0;
            if (!parse_nested_field(update.data.data(), update.data.size(),
                                    3, stream_update,
                                    stream_update_length)) {
                continue;
            }

            std::size_t position = 0;
            while (position < stream_update_length) {
                std::uint64_t key = 0;
                if (!read_varint(stream_update, stream_update_length,
                                 position, key)) {
                    break;
                }
                const std::uint32_t field =
                    static_cast<std::uint32_t>(key >> 3);
                const std::uint32_t wire_type =
                    static_cast<std::uint32_t>(key & 7);
                if (field == 1 && wire_type == 2) {
                    const std::uint8_t* result = nullptr;
                    std::size_t result_length = 0;
                    if (!read_bytes_field(stream_update,
                                          stream_update_length,
                                          position, result,
                                          result_length)) {
                        break;
                    }

                    std::size_t result_position = 0;
                    std::uint64_t stream_id = 0;
                    Buffer stream_value;
                    bool stream_is_null = false;
                    while (result_position < result_length) {
                        std::uint64_t result_key = 0;
                        if (!read_varint(result, result_length,
                                         result_position, result_key)) {
                            break;
                        }
                        const std::uint32_t result_field =
                            static_cast<std::uint32_t>(result_key >> 3);
                        const std::uint32_t result_wire =
                            static_cast<std::uint32_t>(result_key & 7);
                        if (result_field == 1 && result_wire == 0) {
                            read_varint(result, result_length,
                                        result_position, stream_id);
                        } else if (result_field == 2 && result_wire == 2) {
                            const std::uint8_t* procedure_result = nullptr;
                            std::size_t procedure_result_length = 0;
                            if (!read_bytes_field(
                                    result, result_length, result_position,
                                    procedure_result,
                                    procedure_result_length)) {
                                break;
                            }
                            std::size_t procedure_position = 0;
                            while (procedure_position <
                                   procedure_result_length) {
                                std::uint64_t procedure_key = 0;
                                if (!read_varint(
                                        procedure_result,
                                        procedure_result_length,
                                        procedure_position,
                                        procedure_key)) {
                                    break;
                                }
                                const std::uint32_t procedure_field =
                                    static_cast<std::uint32_t>(
                                        procedure_key >> 3);
                                const std::uint32_t procedure_wire =
                                    static_cast<std::uint32_t>(
                                        procedure_key & 7);
                                if (procedure_field == 2 &&
                                    procedure_wire == 2) {
                                    const std::uint8_t* bytes = nullptr;
                                    std::size_t bytes_length = 0;
                                    if (!read_bytes_field(
                                            procedure_result,
                                            procedure_result_length,
                                            procedure_position,
                                            bytes, bytes_length)) {
                                        break;
                                    }
                                    stream_value.data.assign(
                                        bytes, bytes + bytes_length);
                                } else if (procedure_field == 3 &&
                                           procedure_wire == 0) {
                                    std::uint64_t null_value = 0;
                                    read_varint(
                                        procedure_result,
                                        procedure_result_length,
                                        procedure_position, null_value);
                                    stream_is_null = null_value != 0;
                                } else if (!skip_field(
                                               procedure_result,
                                               procedure_result_length,
                                               procedure_position,
                                               procedure_wire)) {
                                    break;
                                }
                            }
                        } else if (!skip_field(
                                       result, result_length, result_position,
                                       result_wire)) {
                            break;
                        }
                    }

                    if (stream_id == scene_stream &&
                        !stream_is_null && !stream_value.data.empty()) {
                        const std::uint32_t scene =
                            decode_enum(stream_value);
                        if (scene != last_scene) {
                            last_scene = scene;
                            send_scene_change(last_scene);
                        }
                        if (last_scene !=
                            static_cast<std::uint32_t>(kcan::Scene::Flight)) {
                            if (flight_streams_added ||
                                !resource_streams.empty()) {
                                clear_vessel_streams();
                                publish_empty_catalog();
                            }
                        }
                    } else if (stream_id == active_vessel_stream &&
                               !stream_is_null &&
                               !stream_value.data.empty() &&
                               last_scene ==
                                   static_cast<std::uint32_t>(
                                       kcan::Scene::Flight)) {
                        const std::uint64_t new_vessel_id =
                            decode_u64(stream_value);
                        if (new_vessel_id != 0 &&
                            new_vessel_id != active_vessel_id) {
                            clear_vessel_streams();
                            publish_empty_catalog();
                            if (!configure_vessel(new_vessel_id)) {
                                std::printf(
                                   "Failed to add streams for active vessel\n");
                            }
                        }
                    } else if (stream_id == sas_stream &&
                               !stream_is_null &&
                               !stream_value.data.empty()) {
                        sas_active = decode_u64(stream_value) != 0;
                        can_set_navball_status(
                            {sas_active, rcs_active, has_target});
                    } else if (stream_id == rcs_stream &&
                               !stream_is_null &&
                               !stream_value.data.empty()) {
                        rcs_active = decode_u64(stream_value) != 0;
                        can_set_navball_status(
                            {sas_active, rcs_active, has_target});
                    } else if (stream_id == target_stream) {
                        has_target = !stream_is_null &&
                                     !stream_value.data.empty() &&
                                     decode_u64(stream_value) != 0;
                        can_set_navball_status(
                            {sas_active, rcs_active, has_target});
                    } else if (stream_id == vertical_speed_stream &&
                               !stream_is_null &&
                               !stream_value.data.empty()) {
                        const double speed =
                            decode_double(stream_value) * 100.0;
                        if (std::isfinite(speed) &&
                            speed >= std::numeric_limits<std::int32_t>::min() &&
                            speed <= std::numeric_limits<std::int32_t>::max()) {
                            can_set_flight_vertical_speed(
                                static_cast<std::int32_t>(std::round(speed)));
                        }
                    } else if (stream_id == stage_stream &&
                               !stream_is_null &&
                               !stream_value.data.empty()) {
                        const std::uint64_t stage = decode_u64(stream_value);
                        if (stage <= UINT8_MAX) {
                            can_set_current_stage(
                                static_cast<std::uint8_t>(stage));
                        }
                    } else if (stream_id == nodes_stream) {
                        std::uint64_t new_node_id = 0;
                        if (!stream_is_null && !stream_value.data.empty() &&
                            !decode_first_object_id(stream_value,
                                                    new_node_id)) {
                            std::printf("Received invalid maneuver node list\n");
                            continue;
                        }
                        if (new_node_id != maneuver_node_id) {
                            if (maneuver_delta_v_stream != 0 &&
                                !remove_stream(pcb,
                                               maneuver_delta_v_stream)) {
                                std::printf(
                                    "Failed to replace maneuver delta-v stream\n");
                            }
                            maneuver_delta_v_stream = 0;
                            maneuver_node_id = new_node_id;
                            can_set_maneuver_delta_v_cm_per_s(0);
                            if (maneuver_node_id != 0 &&
                                !add_stream(
                                    pcb, "SpaceCenter",
                                    "ManeuverNode_get_DeltaV",
                                    {encode_object_argument(maneuver_node_id)},
                                    maneuver_delta_v_stream)) {
                                std::printf(
                                    "Maneuver delta-v stream unavailable\n");
                                maneuver_delta_v_stream = 0;
                            }
                        }
                    } else if (stream_id == maneuver_delta_v_stream &&
                               !stream_is_null &&
                               !stream_value.data.empty()) {
                        double delta_v = 0.0;
                        if (decode_vector_magnitude(stream_value, delta_v) &&
                            delta_v >= 0.0 &&
                            delta_v * 100.0 <= UINT32_MAX) {
                            can_set_maneuver_delta_v_cm_per_s(
                                static_cast<std::uint32_t>(
                                    std::round(delta_v * 100.0)));
                        } else {
                            std::printf("Received invalid maneuver delta-v\n");
                        }
                    } else if (stream_id == altitude_stream &&
                               flight_streams_added &&
                               last_scene ==
                                   static_cast<std::uint32_t>(
                                       kcan::Scene::Flight)) {
                        const double altitude = decode_double(stream_value);
                        const double altitude_cm = altitude * 100.0;
                        if (altitude_cm >= 0.0 &&
                            altitude_cm <= 4294967295.0) {
                            can_set_flight_altitude(
                                static_cast<std::uint32_t>(altitude_cm));
                        }
                    } else if (stream_id == speed_stream &&
                               flight_streams_added &&
                               last_scene ==
                                   static_cast<std::uint32_t>(
                                       kcan::Scene::Flight)) {
                        const double speed = decode_double(stream_value);
                        const double speed_cm =
                            speed * 100.0;
                        if (speed_cm >= 0.0 &&
                            speed_cm <= 4294967295.0) {
                            can_set_flight_speed(
                                static_cast<std::uint32_t>(speed_cm));
                        }
                    } else if (flight_streams_added &&
                               last_scene ==
                                   static_cast<std::uint32_t>(
                                       kcan::Scene::Flight)) {
                        for (const ResourceStream& resource_stream :
                             resource_streams) {
                            if (stream_id != resource_stream.stream_id ||
                                resource_stream.resource_index >=
                                    resource_readings.size()) {
                                continue;
                            }
                            float resource_value = 0.0f;
                            if (!decode_float(stream_value,
                                              resource_value)) {
                                std::printf(
                                    "Received invalid vessel resource value\n");
                                break;
                            }

                            ResourceReading& reading =
                                resource_readings[
                                    resource_stream.resource_index];
                            if (resource_stream.is_capacity) {
                                reading.capacity = resource_value;
                                reading.has_capacity = true;
                            } else {
                                reading.amount = resource_value;
                                reading.has_amount = true;
                            }
                            if (reading.has_amount && reading.has_capacity) {
                                const kcan::ResourceValue value = {
                                    static_cast<std::uint16_t>(
                                        resource_stream.resource_index + 1),
                                    reading.amount,
                                    reading.capacity,
                                };
                                enqueue_can_message(
                                    can_publish_resource_value, value);
                            }
                            break;
                        }
                    }
                } else if (!skip_field(stream_update,
                                       stream_update_length,
                                       position, wire_type)) {
                    break;
                }
            }
        }
    }
}
