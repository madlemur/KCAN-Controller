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
    RpcClient(ByteStream& stream, Clock& clock);

    void reset();
    bool invoke_calls(const std::vector<std::vector<std::uint8_t>>& calls,
                      std::vector<std::uint8_t>& response,
                      std::uint32_t timeout_ms = 5000);
    bool send_calls(
        const std::vector<std::vector<std::uint8_t>>& calls);
    bool invoke(const char* service,
                const char* procedure,
                const std::vector<std::vector<std::uint8_t>>& arguments,
                std::vector<std::uint8_t>& result,
                std::uint32_t timeout_ms = 5000);
    bool invoke_batch(const std::vector<std::vector<std::uint8_t>>& calls,
                      std::uint32_t timeout_ms = 5000);
    bool receive_update(std::vector<std::uint8_t>& update);
    bool take_disconnect(DisconnectInfo& disconnect);

    static std::vector<std::uint8_t> encode_request(
        const std::vector<std::vector<std::uint8_t>>& calls,
        std::uint64_t request_id);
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
};

}  // namespace krpc
