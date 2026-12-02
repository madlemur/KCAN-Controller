/*
 * KCAN Controller kRPC connection state machine implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/krpc_session.h"

namespace kcan {

namespace {
constexpr std::uint32_t kBackoffMs = 5000;
}

void KrpcSession::begin_backoff(std::uint32_t now_ms) {
    backoff_started_ms_ = now_ms;
    state_ = KrpcSessionState::Backoff;
}

KrpcSessionStepResult KrpcSession::step(
    KrpcSessionEvent event, std::uint32_t now_ms) {
    switch (state_) {
    case KrpcSessionState::Connecting:
        if (event == KrpcSessionEvent::TcpConnected) {
            state_ = KrpcSessionState::Handshake;
            return KrpcSessionStepResult::Advanced;
        }
        if (event == KrpcSessionEvent::TcpConnectFailed) {
            begin_backoff(now_ms);
            return KrpcSessionStepResult::Advanced;
        }
        break;
    case KrpcSessionState::Handshake:
        if (event == KrpcSessionEvent::HandshakeAccepted) {
            state_ = KrpcSessionState::Subscribing;
            return KrpcSessionStepResult::Advanced;
        }
        if (event == KrpcSessionEvent::HandshakeFailed) {
            begin_backoff(now_ms);
            return KrpcSessionStepResult::Advanced;
        }
        break;
    case KrpcSessionState::Subscribing:
        if (event == KrpcSessionEvent::SubscribeComplete) {
            state_ = KrpcSessionState::Running;
            return KrpcSessionStepResult::Advanced;
        }
        if (event == KrpcSessionEvent::SubscribeFailed) {
            begin_backoff(now_ms);
            return KrpcSessionStepResult::Advanced;
        }
        break;
    case KrpcSessionState::Running:
        if (event == KrpcSessionEvent::LinkLost) {
            begin_backoff(now_ms);
            return KrpcSessionStepResult::Advanced;
        }
        break;
    case KrpcSessionState::Backoff:
        if (event == KrpcSessionEvent::BackoffElapsed) {
            if (!backoff_elapsed(now_ms)) {
                return KrpcSessionStepResult::Waiting;
            }
            state_ = KrpcSessionState::Connecting;
            backoff_started_ms_ = 0;
            return KrpcSessionStepResult::Advanced;
        }
        break;
    }

    // Fail closed on an invalid event sequence instead of retrying immediately.
    begin_backoff(now_ms);
    return KrpcSessionStepResult::InvalidTransition;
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

}  // namespace kcan
