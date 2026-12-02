/*
 * Host tests for the kRPC connection state machine.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/krpc_session.h"

#include <cassert>

namespace {

using kcan::KrpcSessionEvent;
using kcan::KrpcSessionState;
using kcan::KrpcSessionStepResult;

void assert_advanced(kcan::KrpcSession& session, KrpcSessionEvent event,
                     std::uint32_t now_ms) {
    assert(session.step(event, now_ms) == KrpcSessionStepResult::Advanced);
}

void assert_backoff(kcan::KrpcSession& session, KrpcSessionEvent failure,
                    KrpcSessionState expected_state, std::uint32_t now_ms) {
    assert_advanced(session, failure, now_ms);
    assert(session.state() == KrpcSessionState::Backoff);
    assert(session.backoff_remaining_ms(now_ms) == 5000);
    assert(session.step(KrpcSessionEvent::BackoffElapsed, now_ms + 4999) ==
           KrpcSessionStepResult::Waiting);
    assert(session.step(KrpcSessionEvent::BackoffElapsed, now_ms + 5000) ==
           KrpcSessionStepResult::Advanced);
    assert(session.state() == expected_state);
}

}  // namespace

int main() {
    kcan::KrpcSession session;
    assert(session.state() == KrpcSessionState::Connecting);

    assert_advanced(session, KrpcSessionEvent::TcpConnected, 0);
    assert(session.state() == KrpcSessionState::Handshake);

    assert_advanced(session, KrpcSessionEvent::HandshakeAccepted, 0);
    assert(session.state() == KrpcSessionState::Subscribing);

    assert_advanced(session, KrpcSessionEvent::SubscribeComplete, 0);
    assert(session.state() == KrpcSessionState::Running);

    assert_backoff(session, KrpcSessionEvent::LinkLost,
                   KrpcSessionState::Connecting, 100);

    assert_backoff(session, KrpcSessionEvent::TcpConnectFailed,
                   KrpcSessionState::Connecting, 5200);

    assert_advanced(session, KrpcSessionEvent::TcpConnected, 10200);
    assert_backoff(session, KrpcSessionEvent::HandshakeFailed,
                   KrpcSessionState::Connecting, 10300);

    assert_advanced(session, KrpcSessionEvent::TcpConnected, 15300);
    assert_advanced(session, KrpcSessionEvent::HandshakeAccepted, 15300);
    assert_backoff(session, KrpcSessionEvent::SubscribeFailed,
                   KrpcSessionState::Connecting, 15400);

    kcan::KrpcSession invalid_transition;
    assert(invalid_transition.step(KrpcSessionEvent::HandshakeAccepted, 50) ==
           KrpcSessionStepResult::InvalidTransition);
    assert(invalid_transition.state() == KrpcSessionState::Backoff);
    assert(invalid_transition.backoff_remaining_ms(50) == 5000);

    kcan::KrpcSession wraparound;
    assert_advanced(wraparound, KrpcSessionEvent::TcpConnected, 0);
    assert_advanced(wraparound, KrpcSessionEvent::HandshakeAccepted, 0);
    assert_advanced(wraparound, KrpcSessionEvent::SubscribeComplete, 0);
    assert_advanced(wraparound, KrpcSessionEvent::LinkLost,
                    4294967295U - 100U);
    assert(wraparound.backoff_remaining_ms(4799) == 100);
    assert(wraparound.step(KrpcSessionEvent::BackoffElapsed, 4799) ==
           KrpcSessionStepResult::Waiting);
    assert(wraparound.step(KrpcSessionEvent::BackoffElapsed, 4899) ==
           KrpcSessionStepResult::Advanced);
}
