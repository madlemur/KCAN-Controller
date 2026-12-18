/*
 * KCAN Controller kRPC RPC client implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/client.h"

#include "krpc/messages.h"
#include "krpc/wire.h"

#include <cstring>
#include <cstdio>
#include <limits>
#include <utility>

namespace krpc {

namespace {
constexpr std::uint32_t kInvokePollIntervalMs = 1;
constexpr std::size_t kMaxQueuedStreamUpdates = 64;
}

RpcClient::RpcClient(ByteStream& stream, Clock& clock)
    : stream_(stream), clock_(clock), next_request_id_(1) {}

void RpcClient::reset() {
    next_request_id_ = 1;
    stream_updates_.clear();
    stream_updates_overflowed_ = false;
    disconnect_info_ = {};
    has_disconnect_ = false;
    invoke_pending_ = false;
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

bool RpcClient::begin_invoke_calls(
    const std::vector<std::vector<std::uint8_t>>& calls,
    std::uint32_t timeout_ms) {
    if (calls.empty() || invoke_pending_) {
        return false;
    }
    if (!send_calls(calls)) {
        return false;
    }
    invoke_pending_ = true;
    pending_request_id_ = next_request_id_ - 1;
    pending_started_ms_ = clock_.now_ms();
    pending_timeout_ms_ = timeout_ms;
    return true;
}

RpcClient::InvokeStatus RpcClient::poll_invoke_calls(
    std::vector<std::uint8_t>& response) {
    if (!invoke_pending_) {
        return InvokeStatus::Failed;
    }
    if (stream_.is_closed()) {
        invoke_pending_ = false;
        return InvokeStatus::Failed;
    }

    std::vector<std::uint8_t> received;
    if (stream_.receive(received)) {
        DisconnectInfo disconnect;
        if (parse_disconnect(received, disconnect)) {
            disconnect_info_ = std::move(disconnect);
            has_disconnect_ = true;
            invoke_pending_ = false;
            return InvokeStatus::Failed;
        }

        const std::uint8_t* nested = nullptr;
        std::size_t nested_length = 0;
        if (find_nested_field(received, 2, nested, nested_length)) {
            std::uint64_t response_id = 0;
            if (!parse_response_id(
                    std::vector<std::uint8_t>(nested,
                                               nested + nested_length),
                    response_id) ||
                response_id != pending_request_id_) {
                report_unsolicited_response(received);
            } else {
                response = std::move(received);
                invoke_pending_ = false;
                return InvokeStatus::Complete;
            }
        }

        if (find_nested_field(received, 3, nested, nested_length)) {
            if (stream_updates_.size() >= kMaxQueuedStreamUpdates) {
                stream_updates_.pop_front();
                if (!stream_updates_overflowed_) {
                    std::printf("kRPC stream update queue full; dropping oldest update\n");
                    stream_updates_overflowed_ = true;
                }
            }
            stream_updates_.push_back(std::move(received));
        }
    }

    if (clock_.now_ms() - pending_started_ms_ >= pending_timeout_ms_) {
        invoke_pending_ = false;
        return InvokeStatus::Failed;
    }
    return InvokeStatus::Pending;
}

void RpcClient::set_invoke_poll_callback(
    InvokePollCallback callback, void* context) {
    invoke_poll_callback_ = callback;
    invoke_poll_context_ = context;
}

bool RpcClient::invoke_calls(
    const std::vector<std::vector<std::uint8_t>>& calls,
    std::vector<std::uint8_t>& response,
    std::uint32_t timeout_ms) {
    if (!begin_invoke_calls(calls, timeout_ms)) {
        return false;
    }
    while (true) {
        const InvokeStatus status = poll_invoke_calls(response);
        if (status == InvokeStatus::Complete) {
            return true;
        }
        if (status == InvokeStatus::Failed) {
            return false;
        }
        if (invoke_poll_callback_ != nullptr) {
            invoke_poll_callback_(invoke_poll_context_);
        }
        const std::uint32_t elapsed_ms =
            clock_.now_ms() - pending_started_ms_;
        const std::uint32_t remaining_ms =
            elapsed_ms < pending_timeout_ms_
                ? pending_timeout_ms_ - elapsed_ms
                : 0;
        clock_.sleep_ms(
            remaining_ms < kInvokePollIntervalMs
                ? remaining_ms
                : kInvokePollIntervalMs);
    }
}

bool RpcClient::send_calls(
    const std::vector<std::vector<std::uint8_t>>& calls) {
    if (calls.empty()) {
        return false;
    }
    if (next_request_id_ ==
        std::numeric_limits<std::uint64_t>::max()) {
        next_request_id_ = 1;
    }
    const std::uint64_t request_id = next_request_id_++;
    return stream_.send(encode_request(calls, request_id));
}

bool RpcClient::invoke(
    const char* service,
    const char* procedure,
    const std::vector<std::vector<std::uint8_t>>& arguments,
    std::vector<std::uint8_t>& result,
    std::uint32_t timeout_ms) {
    const std::vector<std::uint8_t> call =
        encode_procedure_call(service, procedure, arguments);
    std::vector<std::uint8_t> response;
    if (!invoke_calls({call}, response, timeout_ms)) {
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
    const std::vector<std::vector<std::uint8_t>>& calls,
    std::uint32_t timeout_ms) {
    std::vector<std::uint8_t> response;
    return invoke_calls(calls, response, timeout_ms) &&
           parse_rpc_batch_result(response, calls.size());
}

bool RpcClient::receive_update(std::vector<std::uint8_t>& update) {
    if (stream_updates_.empty()) {
        return false;
    }
    update = std::move(stream_updates_.front());
    stream_updates_.pop_front();
    if (stream_updates_.empty()) stream_updates_overflowed_ = false;
    return true;
}

bool RpcClient::report_unsolicited_response(
    const std::vector<std::uint8_t>& message) {
    const std::uint8_t* response = nullptr;
    std::size_t response_length = 0;
    if (!find_nested_field(message, 2, response, response_length)) {
        return false;
    }
    FieldReader reader(response, response_length);
    std::uint32_t field = 0;
    std::uint32_t wire = 0;
    while (reader.next(field, wire)) {
        if (field == 1 && wire == 2) {
            RpcErrorInfo error;
            if (parse_rpc_error(message, error)) {
                std::printf("Asynchronous kRPC error in %s.%s: %s\n",
                            error.service.c_str(), error.exception.c_str(),
                            error.description.c_str());
            }
            if (!reader.skip(wire)) break;
        } else if (field == 2 && wire == 2) {
            const std::uint8_t* result = nullptr;
            std::size_t result_length = 0;
            if (!reader.read_bytes(result, result_length)) break;
            RpcErrorInfo error;
            if (parse_procedure_error(result, result_length, error)) {
                std::printf("Asynchronous kRPC error in %s.%s: %s\n",
                            error.service.c_str(), error.exception.c_str(),
                            error.description.c_str());
            } else {
                const std::uint8_t* encoded_error = nullptr;
                std::size_t encoded_error_length = 0;
                if (find_nested_field(result, result_length, 1,
                                      encoded_error, encoded_error_length)) {
                    std::printf("Malformed asynchronous kRPC error\n");
                }
            }
        } else if (!reader.skip(wire)) {
            break;
        }
    }
    if (!reader.done()) {
        std::printf("Malformed asynchronous kRPC response\n");
    }
    return true;
}

bool RpcClient::take_disconnect(DisconnectInfo& disconnect) {
    if (!has_disconnect_) {
        return false;
    }
    disconnect = std::move(disconnect_info_);
    disconnect_info_ = {};
    has_disconnect_ = false;
    return true;
}

}  // namespace krpc
