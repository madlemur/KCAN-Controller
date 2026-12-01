/*
 * Host tests for the kRPC byte-stream contract.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/byte_stream.h"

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
        if (incoming.empty()) {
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

}  // namespace

int main() {
    FakeByteStream stream;
    const std::vector<std::uint8_t> request = {1, 2, 3};
    stream.incoming.push_back({4, 5});

    assert(stream.send(request));
    assert(stream.sent_messages.size() == 1);
    assert(stream.sent_messages.front() == request);

    std::vector<std::uint8_t> response;
    assert(stream.receive(response));
    assert(response == std::vector<std::uint8_t>({4, 5}));
    assert(!stream.receive(response));

    stream.close();
    assert(stream.is_closed());
    assert(!stream.send(request));
    stream.reconnect();
    assert(!stream.is_closed());
    assert(stream.send(request));
}
