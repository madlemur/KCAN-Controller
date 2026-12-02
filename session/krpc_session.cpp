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
    state_ = KrpcSessionState::Backoff;
}

void KrpcSession::on_handshake_accepted() {
    state_ = KrpcSessionState::Subscribing;
}

void KrpcSession::on_handshake_failed(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    state_ = KrpcSessionState::Backoff;
}

void KrpcSession::on_subscribe_failed(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    state_ = KrpcSessionState::Backoff;
}

void KrpcSession::on_subscribe_complete() {
    state_ = KrpcSessionState::Running;
}

void KrpcSession::on_running_link_lost(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    state_ = KrpcSessionState::Backoff;
}

std::uint32_t KrpcSession::backoff_remaining_ms(
    std::uint32_t now_ms) const {
    if (state_ != KrpcSessionState::Backoff) {
        return 0;
    }
    const std::uint32_t elapsed_ms =
        now_ms - backoff_started_ms_;
    if (elapsed_ms >= kBackoffMs) {
        return 0;
    }
    return kBackoffMs - elapsed_ms;
}

bool KrpcSession::backoff_elapsed(std::uint32_t now_ms) const {
    return backoff_remaining_ms(now_ms) == 0 &&
           state_ == KrpcSessionState::Backoff;
}

void KrpcSession::begin_connecting() {
    backoff_started_ms_ = 0;
    state_ = KrpcSessionState::Connecting;
}

}  // namespace kcan
