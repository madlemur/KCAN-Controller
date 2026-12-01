/*
 * Host integration tests for framed transport over a fake TCP backend.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/transport.h"
#include "krpc/wire.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

class FakeLock final : public krpc::Lock {
public:
    void lock() override {
        locked = true;
    }

    void unlock() override {
        locked = false;
    }

    bool locked = false;
};

class FakeTcpBackend final : public krpc::TcpBackend {
public:
    bool connect(const char* host, unsigned short port,
                 DataCallback on_data,
                 void* context) override {
        last_host = host;
        last_port = port;
        on_data_ = on_data;
        context_ = context;
        closed_ = false;
        ++connect_count;
        return true;
    }

    void close() override {
        close_peer();
    }

    bool send(const std::uint8_t* bytes, std::size_t length) override {
        if (closed_) {
            return false;
        }
        sent_bytes.insert(sent_bytes.end(), bytes, bytes + length);
        return true;
    }

    bool is_closed() const override {
        return closed_;
    }

    void deliver(const std::vector<std::uint8_t>& bytes,
                 std::size_t begin, std::size_t end) {
        assert(!closed_);
        on_data_(context_, bytes.data() + begin, end - begin);
    }

    void close_peer() {
        if (closed_) {
            return;
        }
        closed_ = true;
    }

    const char* last_host = nullptr;
    unsigned short last_port = 0;
    std::size_t connect_count = 0;
    std::vector<std::uint8_t> sent_bytes;

private:
    DataCallback on_data_ = nullptr;
    void* context_ = nullptr;
    bool closed_ = true;
};

std::vector<std::uint8_t> frame(
    const std::vector<std::uint8_t>& message) {
    std::vector<std::uint8_t> framed;
    krpc::append_varint(framed, message.size());
    framed.insert(framed.end(), message.begin(), message.end());
    return framed;
}

void test_send_and_receive(krpc::Transport& transport,
                           FakeTcpBackend& backend) {
    const std::vector<std::uint8_t> outgoing = {0x10, 0x20, 0x30};
    assert(transport.send(outgoing));
    assert(backend.sent_bytes == frame(outgoing));

    const std::vector<std::uint8_t> incoming = {0xA1, 0xB2, 0xC3};
    const std::vector<std::uint8_t> framed = frame(incoming);
    backend.deliver(framed, 0, 1);
    std::vector<std::uint8_t> decoded;
    assert(!transport.receive(decoded));

    backend.deliver(framed, 1, framed.size());
    assert(transport.receive(decoded));
    assert(decoded == incoming);
    assert(!transport.receive(decoded));
    assert(transport.take_rx_bytes() == framed.size());
    assert(transport.take_tx_bytes() == frame(outgoing).size());
}

void test_reconnect_resets_partial_frame(krpc::Transport& transport,
                                         FakeTcpBackend& backend) {
    const std::vector<std::uint8_t> stale_message = {1, 2, 3};
    const std::vector<std::uint8_t> stale_frame = frame(stale_message);
    backend.deliver(stale_frame, 0, stale_frame.size() - 1);
    backend.close_peer();
    assert(transport.is_closed());

    assert(transport.connect("127.0.0.1", 50000));
    assert(backend.connect_count == 2);
    assert(backend.last_port == 50000);

    const std::vector<std::uint8_t> fresh_message = {4, 5};
    const std::vector<std::uint8_t> fresh_frame = frame(fresh_message);
    backend.deliver(fresh_frame, 0, fresh_frame.size());
    std::vector<std::uint8_t> decoded;
    assert(transport.receive(decoded));
    assert(decoded == fresh_message);
    assert(!transport.receive(decoded));

    transport.close();
    assert(transport.is_closed());
    assert(!transport.send(fresh_message));
}

}  // namespace

int main() {
    FakeTcpBackend backend;
    FakeLock lock;
    krpc::Transport transport(backend, lock);

    assert(transport.connect("127.0.0.1", 50000));
    assert(backend.connect_count == 1);
    assert(backend.last_host != nullptr);
    test_send_and_receive(transport, backend);
    test_reconnect_resets_partial_frame(transport, backend);
}
