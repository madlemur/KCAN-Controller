/*
 * KCAN Controller kRPC stream operations adapter.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"

namespace kcan {
namespace app {

using RpcInvoke = bool (*)(
    const char* service,
    const char* procedure,
    const std::vector<std::vector<std::uint8_t>>& arguments,
    std::vector<std::uint8_t>& result);

class KrpcStreamOperations final : public StreamOperations {
public:
    /// Stores the RPC callback; a null callback causes operations to fail.
    explicit KrpcStreamOperations(RpcInvoke invoke_rpc);

    /// Calls KRPC.AddStream and decodes the returned stream ID.
    /// Logs failures to stdout; a malformed ID does not remove the remote stream.
    bool add_stream(
        const char* service, const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::uint64_t& stream_id) override;
    /// Calls KRPC.RemoveStream with the encoded ID.
    bool remove_stream(std::uint64_t stream_id) override;
    /// Calls KRPC.SetStreamRate with the encoded ID and float rate.
    bool set_stream_rate(
        std::uint64_t stream_id, float rate) override;

private:
    RpcInvoke invoke_rpc_;
};

}  // namespace app
}  // namespace kcan
