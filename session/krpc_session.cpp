/*
 * KCAN Controller kRPC connection state machine implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/krpc_session.h"

namespace kcan {

namespace {
constexpr std::uint32_t kBackoffMs = 5000;
}

void KrpcSession::on_tcp_connect_attempt() {
    state_ = KrpcSessionState::Connecting;
}

void KrpcSession::on_tcp_connected() {
    state_ = KrpcSessionState::Handshake;
}

void KrpcSession::on_tcp_connect_failed(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    backoff_until_ms_ = now_ms + kBackoffMs;
    state_ = KrpcSessionState::Backoff;
}

void KrpcSession::on_handshake_accepted() {
    state_ = KrpcSessionState::Subscribing;
}

void KrpcSession::on_handshake_failed(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    backoff_until_ms_ = now_ms + kBackoffMs;
    state_ = KrpcSessionState::Backoff;
}

void KrpcSession::on_subscribe_failed(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    backoff_until_ms_ = now_ms + kBackoffMs;
    state_ = KrpcSessionState::Backoff;
}

void KrpcSession::on_subscribe_complete() {
    state_ = KrpcSessionState::Running;
}

void KrpcSession::on_running_link_lost(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    backoff_until_ms_ = now_ms + kBackoffMs;
    state_ = KrpcSessionState::Backoff;
}

bool KrpcSession::backoff_elapsed(std::uint32_t now_ms) const {
    if (state_ != KrpcSessionState::Backoff) {
        return false;
    }
    return now_ms - backoff_started_ms_ >= kBackoffMs;
}

void KrpcSession::begin_connecting() {
    backoff_until_ms_ = 0;
    backoff_started_ms_ = 0;
    state_ = KrpcSessionState::Connecting;
}

}  // namespace kcan
