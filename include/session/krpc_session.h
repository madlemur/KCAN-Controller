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
    /// Returns the current connection lifecycle state.
    KrpcSessionState state() const { return state_; }

    /// Applies an event and returns its transition result.
    /// Invalid events enter a fresh five-second backoff instead of retrying.
    KrpcSessionStepResult step(KrpcSessionEvent event,
                               std::uint32_t now_ms);
    /// Reports whether the five-second backoff has elapsed while in Backoff.
    bool backoff_elapsed(std::uint32_t now_ms) const;
    /// Returns the remaining backoff in milliseconds, or zero outside Backoff.
    /// Uses unsigned elapsed-time arithmetic to tolerate counter wraparound.
    std::uint32_t backoff_remaining_ms(std::uint32_t now_ms) const;

private:
    /// Enters Backoff and records its start time.
    void begin_backoff(std::uint32_t now_ms);

    KrpcSessionState state_ = KrpcSessionState::Connecting;
    std::uint32_t backoff_started_ms_ = 0;
};

}  // namespace kcan
