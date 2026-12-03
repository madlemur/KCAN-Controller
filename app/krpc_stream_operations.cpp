/*
 * KCAN Controller kRPC stream operations adapter implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/krpc_stream_operations.h"

#include "krpc/client.h"
#include "krpc/messages.h"
#include "krpc/wire.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace kcan {
namespace app {

namespace {

std::vector<std::uint8_t> encode_u64_argument(std::uint64_t value) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, value);
    return argument;
}

std::vector<std::uint8_t> encode_float_argument(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    std::vector<std::uint8_t> argument;
    krpc::append_u32(argument, bits);
    return argument;
}

}  // namespace

KrpcStreamOperations::KrpcStreamOperations(RpcInvoke invoke_rpc)
    : invoke_rpc_(invoke_rpc) {}

bool KrpcStreamOperations::add_stream(
    const char* service,
    const char* procedure,
    const std::vector<std::vector<std::uint8_t>>& arguments,
    std::uint64_t& stream_id) {
    const std::vector<std::uint8_t> nested_call =
        krpc::RpcClient::encode_procedure_call(
            service, procedure, arguments);

    std::vector<std::uint8_t> result;
    if (invoke_rpc_ == nullptr ||
        !invoke_rpc_("KRPC", "AddStream", {nested_call}, result)) {
        std::printf("Failed to add stream for %s.%s\n",
                    service, procedure);
        return false;
    }
    if (!krpc::decode_stream_id(result, stream_id)) {
        constexpr std::size_t kMaxLoggedResultBytes = 16;
        const std::size_t logged_result_bytes =
            std::min(result.size(), kMaxLoggedResultBytes);
        std::printf(
            "Invalid stream ID payload for %s.%s (%u bytes):",
            service, procedure, static_cast<unsigned>(result.size()));
        for (std::size_t index = 0;
             index < logged_result_bytes; ++index) {
            std::printf(" %02x", static_cast<unsigned>(result[index]));
        }
        if (logged_result_bytes < result.size()) {
            std::printf(" ...");
        }
        std::printf("\n");
        return false;
    }
    return true;
}

bool KrpcStreamOperations::remove_stream(std::uint64_t stream_id) {
    if (invoke_rpc_ == nullptr) return false;
    std::vector<std::uint8_t> result;
    return invoke_rpc_(
        "KRPC", "RemoveStream",
        {encode_u64_argument(stream_id)}, result);
}

bool KrpcStreamOperations::set_stream_rate(
    std::uint64_t stream_id, float rate) {
    if (invoke_rpc_ == nullptr) return false;
    std::vector<std::uint8_t> result;
    return invoke_rpc_(
        "KRPC", "SetStreamRate",
        {encode_u64_argument(stream_id), encode_float_argument(rate)},
        result);
}

}  // namespace app
}  // namespace kcan
