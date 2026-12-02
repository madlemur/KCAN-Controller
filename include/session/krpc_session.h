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

class KrpcSession {
public:
    KrpcSessionState state() const { return state_; }

    void on_tcp_connect_attempt();
    void on_tcp_connected();
    void on_tcp_connect_failed(std::uint32_t now_ms);
    void on_handshake_accepted();
    void on_handshake_failed(std::uint32_t now_ms);
    void on_subscribe_failed(std::uint32_t now_ms);
    void on_subscribe_complete();
    void on_running_link_lost(std::uint32_t now_ms);
    bool backoff_elapsed(std::uint32_t now_ms) const;
    void begin_connecting();

    std::uint32_t backoff_until_ms() const { return backoff_until_ms_; }

private:
    KrpcSessionState state_ = KrpcSessionState::Connecting;
    std::uint32_t backoff_until_ms_ = 0;
    std::uint32_t backoff_started_ms_ = 0;
};

}  // namespace kcan
