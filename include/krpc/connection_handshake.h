/*
 * KCAN Controller kRPC connection handshake.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/byte_stream.h"
#include "krpc/clock.h"
#include "krpc/messages.h"

#include <cstdint>

namespace krpc {

enum class ConnectionHandshakeStatus : std::uint8_t {
    Accepted,
    SendFailed,
    TimedOut,
    LinkClosed,
    Rejected,
    ServerDisconnected,
    InvalidResponse,
};

struct ConnectionHandshakeResult {
    ConnectionHandshakeStatus status =
        ConnectionHandshakeStatus::InvalidResponse;
    ConnectionResponseInfo response;
    DisconnectInfo disconnect;
};

ConnectionHandshakeResult perform_connection_handshake(
    ByteStream& stream, Clock& clock, const char* client_name,
    unsigned int protocol_version, std::uint32_t timeout_ms = 5000);
void log_connection_handshake_failure(
    const ConnectionHandshakeResult& result);

}  // namespace krpc
