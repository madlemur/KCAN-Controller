/*
 * Host tests for the kRPC client with a fake byte stream and clock.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/client.h"
#include "krpc/wire.h"

#include <cassert>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace {

class FakeByteStream final : public krpc::ByteStream {
public:
    bool send(const std::vector<std::uint8_t>& message) override {
        if (closed_) {
            return false;
        }
        sent_messages.push_back(message);
        return true;
    }

    bool receive(std::vector<std::uint8_t>& message) override {
        if (closed_ || incoming.empty()) {
            return false;
        }
        message = std::move(incoming.front());
        incoming.pop_front();
        return true;
    }

    bool is_closed() const override {
        return closed_;
    }

    void reconnect() {
        closed_ = false;
    }

    void close() {
        closed_ = true;
    }

    std::deque<std::vector<std::uint8_t>> incoming;
    std::vector<std::vector<std::uint8_t>> sent_messages;

private:
    bool closed_ = false;
};

class FakeClock final : public krpc::Clock {
public:
    std::uint32_t now_ms() const override {
        return now;
    }

    void sleep_ms(std::uint32_t duration_ms) override {
        now += duration_ms;
        slept_ms += duration_ms;
        if (duration_ms > longest_sleep_ms) {
            longest_sleep_ms = duration_ms;
        }
    }

    std::uint32_t now = 0;
    std::uint32_t slept_ms = 0;
    std::uint32_t longest_sleep_ms = 0;
};

void count_poll(void* context) {
    ++*static_cast<std::uint32_t*>(context);
}

std::vector<std::uint8_t> make_response(std::uint64_t request_id) {
    std::vector<std::uint8_t> response_envelope;
    krpc::append_u64_field(response_envelope, 3, request_id);

    std::vector<std::uint8_t> response;
    krpc::append_bytes(response, 2, response_envelope);
    return response;
}

std::vector<std::uint8_t> make_disconnect(
    std::uint32_t reason, const char* message) {
    std::vector<std::uint8_t> disconnect;
    krpc::append_u32_field(disconnect, 1, reason);
    krpc::append_string(disconnect, 2, message);
    std::vector<std::uint8_t> envelope;
    krpc::append_bytes(envelope, 6, disconnect);
    return envelope;
}

void test_timeout(FakeByteStream& stream, FakeClock& clock,
                  krpc::RpcClient& client) {
    std::vector<std::uint8_t> response;
    std::uint32_t poll_count = 0;
    client.set_invoke_poll_callback(count_poll, &poll_count);
    assert(!client.invoke_calls({{0x01}}, response, 25));
    client.set_invoke_poll_callback(nullptr);
    assert(clock.now == 25);
    assert(clock.slept_ms == 25);
    assert(clock.longest_sleep_ms == 1);
    assert(poll_count == 25);
    assert(stream.sent_messages.size() == 1);
}

void test_closed_link(FakeByteStream& stream, FakeClock& clock,
                      krpc::RpcClient& client) {
    stream.close();
    const std::uint32_t start_ms = clock.now;
    const std::size_t send_count = stream.sent_messages.size();

    std::vector<std::uint8_t> response;
    assert(!client.invoke_calls({{0x02}}, response, 100));
    assert(stream.sent_messages.size() == send_count);
    assert(clock.now == start_ms);
}

void test_reconnect(FakeByteStream& stream, krpc::RpcClient& client) {
    stream.reconnect();
    stream.incoming.push_back(make_response(99));
    stream.incoming.push_back(make_response(3));

    std::vector<std::uint8_t> response;
    assert(client.invoke_calls({{0x03}}, response, 100));
    assert(response == make_response(3));
    assert(stream.sent_messages.size() == 2);
}

void test_server_disconnect(FakeByteStream& stream,
                            FakeClock& clock,
                            krpc::RpcClient& client) {
    stream.incoming.push_back(make_disconnect(4, "protocol rejected"));
    std::vector<std::uint8_t> response;
    const std::uint32_t start_ms = clock.now;
    assert(!client.invoke_calls({{0x04}}, response, 5000));
    assert(clock.now == start_ms);

    krpc::DisconnectInfo disconnect;
    assert(client.take_disconnect(disconnect));
    assert(disconnect.reason == 4);
    assert(disconnect.message == "protocol rejected");
    assert(!client.take_disconnect(disconnect));
}

void test_pending_invoke(FakeByteStream& stream, FakeClock& clock,
                         krpc::RpcClient& client) {
    stream.reconnect();
    const std::uint32_t start_ms = clock.now;
    assert(client.begin_invoke_calls({{0x05}}, 100));

    std::vector<std::uint8_t> response;
    assert(client.poll_invoke_calls(response) ==
           krpc::RpcClient::InvokeStatus::Pending);
    assert(client.poll_invoke_calls(response) ==
           krpc::RpcClient::InvokeStatus::Pending);

    stream.incoming.push_back(make_response(4));
    assert(client.poll_invoke_calls(response) ==
           krpc::RpcClient::InvokeStatus::Pending);

    stream.incoming.push_back(make_response(5));
    assert(client.poll_invoke_calls(response) ==
           krpc::RpcClient::InvokeStatus::Complete);
    assert(response == make_response(5));
    assert(stream.sent_messages.size() == 4);
    assert(clock.now == start_ms);
}

void test_unsolicited_response_and_timeout() {
    FakeByteStream stream;
    FakeClock clock;
    krpc::RpcClient client(stream, clock);
    std::vector<std::uint8_t> error;
    krpc::append_string(error, 1, "SpaceCenter");
    krpc::append_string(error, 2, "InvalidOperationException");
    krpc::append_string(error, 3, "control failed");
    std::vector<std::uint8_t> result;
    krpc::append_bytes(result, 1, error);
    std::vector<std::uint8_t> envelope;
    krpc::append_bytes(envelope, 2, result);
    krpc::append_u64_field(envelope, 3, 99);
    std::vector<std::uint8_t> response;
    krpc::append_bytes(response, 2, envelope);
    assert(client.report_unsolicited_response(response));
    assert(!client.report_unsolicited_response({}));
    assert(client.begin_invoke_calls({{1}}, 5));
    stream.incoming.push_back(response);
    clock.now = 5;
    std::vector<std::uint8_t> ignored;
    assert(client.poll_invoke_calls(ignored) ==
           krpc::RpcClient::InvokeStatus::Failed);
}

}  // namespace

int main() {
    FakeByteStream stream;
    FakeClock clock;
    krpc::RpcClient client(stream, clock);

    test_timeout(stream, clock, client);
    test_closed_link(stream, clock, client);
    test_reconnect(stream, client);
    test_server_disconnect(stream, clock, client);
    test_pending_invoke(stream, clock, client);
    test_unsolicited_response_and_timeout();
}
