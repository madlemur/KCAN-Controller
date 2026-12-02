/*
 * Host tests for the kRPC connection state machine.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/krpc_session.h"

#include <cassert>

int main() {
    kcan::KrpcSession session;
    assert(session.state() == kcan::KrpcSessionState::Connecting);

    session.on_tcp_connected();
    assert(session.state() == kcan::KrpcSessionState::Handshake);

    session.on_handshake_accepted();
    assert(session.state() == kcan::KrpcSessionState::Subscribing);

    session.on_subscribe_complete();
    assert(session.state() == kcan::KrpcSessionState::Running);

    session.on_running_link_lost(100);
    assert(session.state() == kcan::KrpcSessionState::Backoff);
    assert(!session.backoff_elapsed(5099));
    assert(session.backoff_elapsed(5100));

    session.begin_connecting();
    assert(session.state() == kcan::KrpcSessionState::Connecting);

    session.on_tcp_connect_failed(200);
    assert(session.state() == kcan::KrpcSessionState::Backoff);
    assert(session.backoff_elapsed(5200));

    session.on_tcp_connect_attempt();
    assert(session.state() == kcan::KrpcSessionState::Connecting);

    session.on_tcp_connected();
    session.on_handshake_failed(100);
    assert(session.state() == kcan::KrpcSessionState::Backoff);
    assert(session.backoff_remaining_ms(5100) == 0);

    session.on_running_link_lost(4294967295U - 100U);
    assert(session.backoff_remaining_ms(4799) == 100);
}
