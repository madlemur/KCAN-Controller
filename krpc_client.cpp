/*
 * KCAN Controller kRPC RPC client implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/client.h"

#include "krpc/messages.h"
#include "krpc/transport.h"
#include "krpc/wire.h"

#include "pico/stdlib.h"

#include <cstring>
#include <limits>
#include <utility>

namespace krpc {

RpcClient::RpcClient(Transport& transport)
    : transport_(transport), next_request_id_(1) {}

void RpcClient::reset() {
    next_request_id_ = 1;
    stream_updates_.clear();
}

std::vector<std::uint8_t> RpcClient::encode_request(
    const std::vector<std::vector<std::uint8_t>>& calls,
    std::uint64_t request_id) {
    std::vector<std::uint8_t> request;
    for (const std::vector<std::uint8_t>& call : calls) {
        append_bytes(request, 1, call);
    }
    append_u64_field(request, 2, request_id);

    std::vector<std::uint8_t> message;
    append_bytes(message, 1, request);
    return message;
}

std::vector<std::uint8_t> RpcClient::encode_procedure_call(
    const char* service,
    const char* procedure,
    const std::vector<std::vector<std::uint8_t>>& arguments) {
    std::vector<std::uint8_t> call;
    append_string(call, 1, service);
    append_string(call, 2, procedure);
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        std::vector<std::uint8_t> argument;
        append_u32_field(argument, 1,
                         static_cast<std::uint32_t>(i));
        append_bytes(argument, 2, arguments[i]);
        append_bytes(call, 3, argument);
    }
    return call;
}

bool RpcClient::invoke_calls(
    struct tcp_pcb* pcb,
    const std::vector<std::vector<std::uint8_t>>& calls,
    std::vector<std::uint8_t>& response,
    std::uint32_t timeout_ms) {
    if (calls.empty()) {
        return false;
    }
    if (!send_calls(pcb, calls)) {
        return false;
    }
    const std::uint64_t request_id = next_request_id_ - 1;

    const std::uint32_t deadline =
        to_ms_since_boot(get_absolute_time()) + timeout_ms;
    while (!transport_.is_closed() &&
           to_ms_since_boot(get_absolute_time()) < deadline) {
        std::vector<std::uint8_t> received;
        if (!transport_.receive(received)) {
            sleep_ms(10);
            continue;
        }

        const std::uint8_t* nested = nullptr;
        std::size_t nested_length = 0;
        if (find_nested_field(received, 2, nested, nested_length)) {
            std::uint64_t response_id = 0;
            if (!parse_response_id(
                    std::vector<std::uint8_t>(nested,
                                               nested + nested_length),
                    response_id) ||
                response_id != request_id) {
                continue;
            }
            response = std::move(received);
            return true;
        }

        if (find_nested_field(received, 3, nested, nested_length)) {
            stream_updates_.push_back(std::move(received));
        }
    }
    return false;
}

bool RpcClient::send_calls(
    struct tcp_pcb* pcb,
    const std::vector<std::vector<std::uint8_t>>& calls) {
    if (calls.empty()) {
        return false;
    }
    if (next_request_id_ ==
        std::numeric_limits<std::uint64_t>::max()) {
        next_request_id_ = 1;
    }
    const std::uint64_t request_id = next_request_id_++;
    return transport_.send(pcb, encode_request(calls, request_id));
}

bool RpcClient::invoke(
    struct tcp_pcb* pcb,
    const char* service,
    const char* procedure,
    const std::vector<std::vector<std::uint8_t>>& arguments,
    std::vector<std::uint8_t>& result,
    std::uint32_t timeout_ms) {
    const std::vector<std::uint8_t> call =
        encode_procedure_call(service, procedure, arguments);
    std::vector<std::uint8_t> response;
    if (!invoke_calls(pcb, {call}, response, timeout_ms)) {
        return false;
    }
    RpcResult parsed;
    if (!parse_rpc_result(response, parsed) ||
        parsed.is_null) {
        return false;
    }
    result = std::move(parsed.value);
    return true;
}

bool RpcClient::invoke_batch(
    struct tcp_pcb* pcb,
    const std::vector<std::vector<std::uint8_t>>& calls,
    std::uint32_t timeout_ms) {
    std::vector<std::uint8_t> response;
    return invoke_calls(pcb, calls, response, timeout_ms) &&
           parse_rpc_batch_result(response, calls.size());
}

bool RpcClient::receive_update(std::vector<std::uint8_t>& update) {
    if (stream_updates_.empty()) {
        return false;
    }
    update = std::move(stream_updates_.front());
    stream_updates_.pop_front();
    return true;
}

}  // namespace krpc
