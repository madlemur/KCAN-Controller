/*
 * KCAN Controller kRPC connection handshake implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/connection_handshake.h"

#include "krpc/wire.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace krpc {

ConnectionHandshakeResult perform_connection_handshake(
    ByteStream& stream, Clock& clock, const char* client_name,
    unsigned int protocol_version, std::uint32_t timeout_ms) {
    ConnectionHandshakeResult result;

    std::vector<std::uint8_t> request;
    append_string(request, 2, client_name);
    append_u32_field(request, 4, protocol_version);
    std::vector<std::uint8_t> message;
    append_bytes(message, 4, request);
    if (!stream.send(message)) {
        result.status = ConnectionHandshakeStatus::SendFailed;
        return result;
    }

    const std::uint32_t started_ms = clock.now_ms();
    std::vector<std::uint8_t> response;
    while (clock.now_ms() - started_ms < timeout_ms) {
        if (stream.is_closed()) {
            result.status = ConnectionHandshakeStatus::LinkClosed;
            return result;
        }
        if (stream.receive(response)) {
            if (parse_connection_response_info(response, result.response)) {
                if (result.response.status == 0 &&
                    result.response.has_protocol_version &&
                    result.response.protocol_version == protocol_version) {
                    result.status = ConnectionHandshakeStatus::Accepted;
                } else {
                    result.status = ConnectionHandshakeStatus::Rejected;
                }
            } else if (parse_disconnect(response, result.disconnect)) {
                result.status = ConnectionHandshakeStatus::ServerDisconnected;
            } else {
                result.status = ConnectionHandshakeStatus::InvalidResponse;
            }
            return result;
        }

        const std::uint32_t elapsed_ms = clock.now_ms() - started_ms;
        if (elapsed_ms >= timeout_ms) {
            break;
        }
        clock.sleep_ms(std::min<std::uint32_t>(
            timeout_ms - elapsed_ms, 10));
    }

    result.status = stream.is_closed()
        ? ConnectionHandshakeStatus::LinkClosed
        : ConnectionHandshakeStatus::TimedOut;
    return result;
}

void log_connection_handshake_failure(
    const ConnectionHandshakeResult& result) {
    switch (result.status) {
    case ConnectionHandshakeStatus::Accepted:
        return;
    case ConnectionHandshakeStatus::SendFailed:
        std::printf("kRPC handshake send failed\n");
        return;
    case ConnectionHandshakeStatus::TimedOut:
        std::printf("kRPC handshake response timed out\n");
        return;
    case ConnectionHandshakeStatus::LinkClosed:
        std::printf("kRPC handshake link closed before response\n");
        return;
    case ConnectionHandshakeStatus::Rejected:
        std::printf(
            "kRPC handshake rejected (status %u, protocol %u): %s\n",
            static_cast<unsigned>(result.response.status),
            static_cast<unsigned>(result.response.protocol_version),
            result.response.message.c_str());
        return;
    case ConnectionHandshakeStatus::ServerDisconnected:
        std::printf("kRPC server disconnect (reason %u): %s\n",
                    static_cast<unsigned>(result.disconnect.reason),
                    result.disconnect.message.c_str());
        return;
    case ConnectionHandshakeStatus::InvalidResponse:
        std::printf("kRPC handshake failed: invalid response\n");
        return;
    }
}

}  // namespace krpc
