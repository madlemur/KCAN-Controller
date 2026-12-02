/*
 * KCAN Controller kRPC connection state machine.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>

namespace kcan {

enum class KrpcSessionState : std::uint8_t {
    Connecting,
    Handshake,
    Subscribing,
    Running,
    Backoff,
};

enum class KrpcSessionEvent : std::uint8_t {
    TcpConnected,
    TcpConnectFailed,
    HandshakeAccepted,
    HandshakeFailed,
    SubscribeComplete,
    SubscribeFailed,
    LinkLost,
    BackoffElapsed,
};

enum class KrpcSessionStepResult : std::uint8_t {
    Advanced,
    Waiting,
    InvalidTransition,
};

class KrpcSession {
public:
    KrpcSessionState state() const { return state_; }

    KrpcSessionStepResult step(KrpcSessionEvent event,
                               std::uint32_t now_ms);
    bool backoff_elapsed(std::uint32_t now_ms) const;
    std::uint32_t backoff_remaining_ms(std::uint32_t now_ms) const;

private:
    void begin_backoff(std::uint32_t now_ms);

    KrpcSessionState state_ = KrpcSessionState::Connecting;
    std::uint32_t backoff_started_ms_ = 0;
};

}  // namespace kcan
