/*
 * KCAN Controller kRPC RPC client.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/byte_stream.h"
#include "krpc/clock.h"
#include "krpc/messages.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace krpc {

class RpcClient {
public:
    using InvokePollCallback = void (*)(void*);

    enum class InvokeStatus {
        Pending,
        Complete,
        Failed,
    };

    /// Uses stream and clock without owning them; both must outlive the client.
    RpcClient(ByteStream& stream, Clock& clock);

    /// Clears pending invocation, queued updates and disconnect state, and resets
    /// request IDs to one. Does not close the stream or clear the poll callback.
    void reset();
    /// Sends nonempty calls and starts one pending invocation with a timeout.
    /// Fails if another invocation is pending or sending fails.
    bool begin_invoke_calls(
        const std::vector<std::vector<std::uint8_t>>& calls,
        std::uint32_t timeout_ms = 5000);
    /// Processes at most one incoming message for the pending invocation.
    /// Queues up to 64 stream updates, dropping the oldest on overflow, reports errors
    /// in unmatched responses, and records disconnects.
    /// Returns Failed on timeout, closure, disconnect, or no pending invocation;
    /// response is replaced only when the matching response completes.
    InvokeStatus poll_invoke_calls(
        std::vector<std::uint8_t>& response);
    /// Sets the callback invoked between synchronous polls; nullptr disables it.
    /// The caller must keep context valid until the callback is replaced or unused.
    void set_invoke_poll_callback(
        InvokePollCallback callback, void* context = nullptr);
    /// Sends calls and polls until completion or failure, sleeping between polls.
    /// Calls the configured poll callback while waiting and returns the raw response.
    bool invoke_calls(const std::vector<std::vector<std::uint8_t>>& calls,
                      std::vector<std::uint8_t>& response,
                      std::uint32_t timeout_ms = 5000);
    /// Sends nonempty calls without waiting for a response.
    /// Consumes a request ID even if sending fails; IDs wrap back to one.
    bool send_calls(
        const std::vector<std::vector<std::uint8_t>>& calls);
    /// Invokes one procedure and returns its non-null result bytes on success.
    /// Returns false for transport, timeout, parsing, procedure error, or null result.
    bool invoke(const char* service,
                const char* procedure,
                const std::vector<std::vector<std::uint8_t>>& arguments,
                std::vector<std::uint8_t>& result,
                std::uint32_t timeout_ms = 5000);
    /// Invokes a batch and checks that every expected result is error-free.
    bool invoke_batch(const std::vector<std::vector<std::uint8_t>>& calls,
                      std::uint32_t timeout_ms = 5000);
    /// Removes the oldest update queued while polling an invocation, if any.
    bool receive_update(std::vector<std::uint8_t>& update);
    /// Logs errors in an unsolicited response to stdout.
    /// Returns true if a response envelope was found, even if it is malformed.
    bool report_unsolicited_response(
        const std::vector<std::uint8_t>& message);
    /// Removes the last recorded server disconnect, if any.
    bool take_disconnect(DisconnectInfo& disconnect);

    /// Encodes calls and a request ID into a kRPC request envelope.
    static std::vector<std::uint8_t> encode_request(
        const std::vector<std::vector<std::uint8_t>>& calls,
        std::uint64_t request_id);
    /// Encodes a procedure call with arguments numbered in input order.
    /// service and procedure must be null-terminated strings.
    static std::vector<std::uint8_t> encode_procedure_call(
        const char* service,
        const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments);

private:
    ByteStream& stream_;
    Clock& clock_;
    std::uint64_t next_request_id_;
    std::deque<std::vector<std::uint8_t>> stream_updates_;
    DisconnectInfo disconnect_info_;
    bool has_disconnect_ = false;
    bool invoke_pending_ = false;
    std::uint64_t pending_request_id_ = 0;
    std::uint32_t pending_started_ms_ = 0;
    std::uint32_t pending_timeout_ms_ = 0;
    InvokePollCallback invoke_poll_callback_ = nullptr;
    void* invoke_poll_context_ = nullptr;
    bool stream_updates_overflowed_ = false;
};

}  // namespace krpc
