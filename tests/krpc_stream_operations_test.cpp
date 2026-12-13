/*
 * Host tests for the kRPC stream operations adapter.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/krpc_stream_operations.h"
#include "session/stream_registry.h"

#include "krpc/client.h"
#include "krpc/messages.h"
#include "krpc/wire.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct RpcCall {
    std::string service;
    std::string procedure;
    std::vector<std::vector<std::uint8_t>> arguments;
};

std::vector<RpcCall> calls;
bool invalid_stream_id = false;

/// Records an RPC call and supplies a valid or intentionally invalid stream ID.
bool fake_invoke(
    const char* service,
    const char* procedure,
    const std::vector<std::vector<std::uint8_t>>& arguments,
    std::vector<std::uint8_t>& result) {
    calls.push_back({service, procedure, arguments});
    if (std::string(procedure) == "AddStream") {
        if (invalid_stream_id) {
            result = {0x08, 0x80};
        } else {
            krpc::append_u64_field(result, 1, 123);
        }
    }
    return true;
}

/// Returns a varint encoding used to check RPC arguments.
std::vector<std::uint8_t> encode_u64(std::uint64_t value) {
    std::vector<std::uint8_t> bytes;
    krpc::append_varint(bytes, value);
    return bytes;
}

/// Checks add, remove, and rate requests and their encoded arguments.
void test_add_remove_and_rate() {
    calls.clear();
    invalid_stream_id = false;
    kcan::app::KrpcStreamOperations operations(fake_invoke);

    std::uint64_t stream_id = kcan::kInvalidStreamId;
    const std::vector<std::vector<std::uint8_t>> arguments{{1, 2}};
    assert(operations.add_stream(
        "SpaceCenter", "Flight_get_MeanAltitude", arguments, stream_id));
    assert(stream_id == 123);
    assert(calls.size() == 1);
    assert(calls[0].service == "KRPC");
    assert(calls[0].procedure == "AddStream");
    assert((calls[0].arguments ==
            std::vector<std::vector<std::uint8_t>>{
                krpc::RpcClient::encode_procedure_call(
                    "SpaceCenter", "Flight_get_MeanAltitude", arguments)}));

    assert(operations.remove_stream(123));
    assert(calls.back().procedure == "RemoveStream");
    assert((calls.back().arguments ==
            std::vector<std::vector<std::uint8_t>>{{encode_u64(123)}}));

    assert(operations.set_stream_rate(123, 1.5f));
    assert(calls.back().procedure == "SetStreamRate");
    std::uint32_t rate_bits = 0;
    const float rate_value = 1.5f;
    std::memcpy(&rate_bits, &rate_value, sizeof(rate_bits));
    std::vector<std::uint8_t> rate;
    krpc::append_u32(rate, rate_bits);
    assert(calls.back().arguments ==
           (std::vector<std::vector<std::uint8_t>>{
               encode_u64(123), rate}));
}

/// Checks that an invalid stream ID response fails stream creation.
void test_invalid_stream_id() {
    calls.clear();
    invalid_stream_id = true;
    kcan::app::KrpcStreamOperations operations(fake_invoke);
    std::uint64_t stream_id = kcan::kInvalidStreamId;
    assert(!operations.add_stream("SpaceCenter", "Flight_get_Speed",
                                  {}, stream_id));
}

}  // namespace

/// Runs the stream operations adapter checks.
int main() {
    test_add_remove_and_rate();
    test_invalid_stream_id();
}
