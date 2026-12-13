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

/// Sends a connection request and waits for the first received message.
/// Accepts status zero with the requested protocol version; a missing status
/// defaults to zero. Returns a failure status on send, closure, timeout,
/// rejection, disconnect, or invalid response. Sleeps in intervals up to 10 ms.
ConnectionHandshakeResult perform_connection_handshake(
    ByteStream& stream, Clock& clock, const char* client_name,
    unsigned int protocol_version, std::uint32_t timeout_ms = 5000);
/// Prints a diagnostic to stdout for a failed handshake; accepted results are silent.
void log_connection_handshake_failure(
    const ConnectionHandshakeResult& result);

}  // namespace krpc
