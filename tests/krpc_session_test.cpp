/*
 * Host tests for the kRPC session state machine and handshake.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/connection_handshake.h"
#include "krpc/wire.h"
#include "session/krpc_session.h"

#include <cassert>
#include <deque>
#include <utility>
#include <vector>

namespace {

using kcan::KrpcSessionEvent;
using kcan::KrpcSessionState;
using kcan::KrpcSessionStepResult;

class FakeByteStream final : public krpc::ByteStream {
public:
    bool send(const std::vector<std::uint8_t>& message) override {
        if (closed || fail_send) return false;
        sent_messages.push_back(message);
        return true;
    }

    bool receive(std::vector<std::uint8_t>& message) override {
        if (closed || incoming.empty()) return false;
        message = std::move(incoming.front());
        incoming.pop_front();
        return true;
    }

    bool is_closed() const override {
        return closed;
    }

    std::deque<std::vector<std::uint8_t>> incoming;
    std::vector<std::vector<std::uint8_t>> sent_messages;
    bool closed = false;
    bool fail_send = false;
};

class FakeClock final : public krpc::Clock {
public:
    std::uint32_t now_ms() const override {
        return now;
    }

    void sleep_ms(std::uint32_t duration_ms) override {
        now += duration_ms;
        slept_ms += duration_ms;
    }

    std::uint32_t now = 0;
    std::uint32_t slept_ms = 0;
};

std::vector<std::uint8_t> make_connection_response(
    std::uint32_t protocol_version, std::uint32_t status = 0,
    const char* message = "") {
    std::vector<std::uint8_t> response_info;
    krpc::append_u32_field(response_info, 1, status);
    krpc::append_string(response_info, 2, message);
    krpc::append_u32_field(response_info, 4, protocol_version);

    std::vector<std::uint8_t> response;
    krpc::append_bytes(response, 5, response_info);
    return response;
}

std::vector<std::uint8_t> make_disconnect(
    std::uint32_t reason, const char* message) {
    std::vector<std::uint8_t> disconnect;
    krpc::append_u32_field(disconnect, 1, reason);
    krpc::append_string(disconnect, 2, message);

    std::vector<std::uint8_t> response;
    krpc::append_bytes(response, 6, disconnect);
    return response;
}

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

void test_handshake_subscribe_failure_and_retry() {
    FakeByteStream stream;
    FakeClock clock;
    clock.now = 1000;
    stream.incoming.push_back(make_connection_response(2));
    stream.incoming.push_back(make_connection_response(2));

    kcan::KrpcSession session;
    assert_advanced(session, KrpcSessionEvent::TcpConnected, clock.now);

    krpc::ConnectionHandshakeResult handshake =
        krpc::perform_connection_handshake(
            stream, clock, "KCAN test", 2);
    assert(handshake.status == krpc::ConnectionHandshakeStatus::Accepted);
    assert(stream.sent_messages.size() == 1);
    const std::uint8_t* connection_request = nullptr;
    std::size_t connection_request_length = 0;
    assert(krpc::find_nested_field(
        stream.sent_messages.front(), 4,
        connection_request, connection_request_length));
    assert(connection_request_length != 0);
    assert_advanced(session, KrpcSessionEvent::HandshakeAccepted, clock.now);
    assert(session.state() == KrpcSessionState::Subscribing);

    assert_advanced(session, KrpcSessionEvent::SubscribeFailed, clock.now);
    assert(session.state() == KrpcSessionState::Backoff);
    clock.sleep_ms(session.backoff_remaining_ms(clock.now));
    assert(session.step(KrpcSessionEvent::BackoffElapsed, clock.now) ==
           KrpcSessionStepResult::Advanced);
    assert(session.state() == KrpcSessionState::Connecting);

    assert_advanced(session, KrpcSessionEvent::TcpConnected, clock.now);
    handshake = krpc::perform_connection_handshake(
        stream, clock, "KCAN test", 2);
    assert(handshake.status == krpc::ConnectionHandshakeStatus::Accepted);
    assert_advanced(session, KrpcSessionEvent::HandshakeAccepted, clock.now);
    assert_advanced(session, KrpcSessionEvent::SubscribeComplete, clock.now);
    assert(session.state() == KrpcSessionState::Running);
    assert(stream.sent_messages.size() == 2);
}

void test_handshake_timeout_wraparound() {
    FakeByteStream stream;
    FakeClock clock;
    clock.now = UINT32_MAX - 5;

    const krpc::ConnectionHandshakeResult result =
        krpc::perform_connection_handshake(
            stream, clock, "KCAN test", 2, 25);
    assert(result.status == krpc::ConnectionHandshakeStatus::TimedOut);
    assert(clock.slept_ms == 25);
    assert(clock.now == 19);
}

void test_handshake_failure_results() {
    FakeByteStream stream;
    FakeClock clock;
    stream.incoming.push_back(
        make_connection_response(3, 4, "wrong protocol version"));
    krpc::ConnectionHandshakeResult result =
        krpc::perform_connection_handshake(
            stream, clock, "KCAN test", 2);
    assert(result.status == krpc::ConnectionHandshakeStatus::Rejected);
    assert(result.response.status == 4);
    assert(result.response.protocol_version == 3);
    assert(result.response.message == "wrong protocol version");

    stream.incoming.push_back(make_disconnect(7, "server closing"));
    result = krpc::perform_connection_handshake(
        stream, clock, "KCAN test", 2);
    assert(result.status ==
           krpc::ConnectionHandshakeStatus::ServerDisconnected);
    assert(result.disconnect.reason == 7);
    assert(result.disconnect.message == "server closing");

    stream.fail_send = true;
    result = krpc::perform_connection_handshake(
        stream, clock, "KCAN test", 2);
    assert(result.status == krpc::ConnectionHandshakeStatus::SendFailed);
}

}  // namespace

int main() {
    test_handshake_subscribe_failure_and_retry();
    test_handshake_timeout_wraparound();
    test_handshake_failure_results();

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
