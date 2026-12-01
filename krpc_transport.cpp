/*
 * KCAN Controller kRPC TCP transport implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/transport.h"

#include "krpc/wire.h"

#include "lwip/inet.h"
#include "lwip/ip_addr.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"

#include <cstdio>
#include <cstring>

namespace krpc {

namespace {
constexpr std::uint32_t kConnectTimeoutMs = 5000;
}

Transport::Transport()
    : pcb_(nullptr), connected_(false), closed_(true) {
    critical_section_init(&receive_lock_);
}

err_t Transport::connected_callback(void* arg, struct tcp_pcb* pcb,
                                    err_t err) {
    (void)pcb;
    Transport* transport = static_cast<Transport*>(arg);
    if (transport != nullptr) {
        transport->connected_.store(err == ERR_OK,
                                   std::memory_order_release);
    }
    return ERR_OK;
}

err_t Transport::receive_callback(void* arg, struct tcp_pcb* pcb,
                                  struct pbuf* packet, err_t err) {
    Transport* transport = static_cast<Transport*>(arg);
    if (transport == nullptr) {
        if (packet != nullptr) {
            pbuf_free(packet);
        }
        return ERR_OK;
    }
    if (err != ERR_OK) {
        transport->closed_.store(true, std::memory_order_release);
        return ERR_OK;
    }
    if (packet == nullptr) {
        transport->closed_.store(true, std::memory_order_release);
        return ERR_OK;
    }

    std::size_t received = 0;
    critical_section_enter_blocking(&transport->receive_lock_);
    for (struct pbuf* part = packet; part != nullptr;
         part = part->next) {
        transport->received_bytes_.insert(
            transport->received_bytes_.end(),
            static_cast<const std::uint8_t*>(part->payload),
            static_cast<const std::uint8_t*>(part->payload) + part->len);
        received += part->len;
    }
    transport->rx_bytes_.fetch_add(
        static_cast<std::uint32_t>(received),
        std::memory_order_relaxed);

    while (!transport->received_bytes_.empty()) {
        std::size_t position = 0;
        std::uint64_t size = 0;
        if (!read_varint(transport->received_bytes_.data(),
                         transport->received_bytes_.size(),
                         position, size) ||
            position + size > transport->received_bytes_.size()) {
            break;
        }

        std::vector<std::uint8_t> message(
            transport->received_bytes_.begin() + position,
            transport->received_bytes_.begin() + position + size);
        transport->framed_messages_.push_back(std::move(message));
        transport->received_bytes_.erase(
            transport->received_bytes_.begin(),
            transport->received_bytes_.begin() + position + size);
    }
    critical_section_exit(&transport->receive_lock_);

    tcp_recved(pcb, received);
    pbuf_free(packet);
    return ERR_OK;
}

void Transport::error_callback(void* arg, err_t err) {
    (void)err;
    Transport* transport = static_cast<Transport*>(arg);
    if (transport != nullptr) {
        transport->closed_.store(true, std::memory_order_release);
        transport->connected_.store(false, std::memory_order_release);
    }
}

struct tcp_pcb* Transport::connect(const char* host,
                                   unsigned short port) {
    ip4_addr_t address_ip = {};
    if (!ip4addr_aton(host, &address_ip)) {
        return nullptr;
    }

    cyw43_arch_lwip_begin();
    struct tcp_pcb* pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (pcb == nullptr) {
        cyw43_arch_lwip_end();
        return nullptr;
    }

    ip_addr_t address = IPADDR4_INIT(address_ip.addr);
    pcb_ = pcb;
    connected_.store(false, std::memory_order_release);
    closed_.store(false, std::memory_order_release);
    critical_section_enter_blocking(&receive_lock_);
    received_bytes_.clear();
    framed_messages_.clear();
    critical_section_exit(&receive_lock_);
    tcp_arg(pcb, this);
    tcp_recv(pcb, receive_callback);
    tcp_err(pcb, error_callback);
    const err_t connect_result =
        tcp_connect(pcb, &address, port, connected_callback);
    cyw43_arch_lwip_end();

    if (connect_result != ERR_OK) {
        close(pcb);
        return nullptr;
    }

    const std::uint32_t deadline =
        to_ms_since_boot(get_absolute_time()) + kConnectTimeoutMs;
    while (!connected_.load(std::memory_order_acquire) &&
           !closed_.load(std::memory_order_acquire) &&
           to_ms_since_boot(get_absolute_time()) < deadline) {
        sleep_ms(10);
    }
    if (!connected_.load(std::memory_order_acquire) ||
        closed_.load(std::memory_order_acquire)) {
        close(pcb);
        return nullptr;
    }
    return pcb;
}

void Transport::close(struct tcp_pcb* pcb) {
    if (pcb == nullptr) {
        pcb = pcb_;
    }
    cyw43_arch_lwip_begin();
    if (pcb != nullptr) {
        tcp_abort(pcb);
    }
    cyw43_arch_lwip_end();
    pcb_ = nullptr;
    connected_.store(false, std::memory_order_release);
    closed_.store(true, std::memory_order_release);
}

bool Transport::send(struct tcp_pcb* pcb,
                     const std::vector<std::uint8_t>& message) {
    std::vector<std::uint8_t> framed;
    append_varint(framed, message.size());
    framed.insert(framed.end(), message.begin(), message.end());

    cyw43_arch_lwip_begin();
    if (tcp_sndbuf(pcb) < framed.size()) {
        cyw43_arch_lwip_end();
        return false;
    }
    if (tcp_write(pcb, framed.data(), framed.size(),
                  TCP_WRITE_FLAG_COPY) != ERR_OK) {
        cyw43_arch_lwip_end();
        return false;
    }
    const bool success = tcp_output(pcb) == ERR_OK;
    tx_bytes_.fetch_add(static_cast<std::uint32_t>(framed.size()),
                        std::memory_order_relaxed);
    cyw43_arch_lwip_end();
    return success;
}

bool Transport::send(const std::vector<std::uint8_t>& message) {
    return send(pcb_, message);
}

bool Transport::receive(std::vector<std::uint8_t>& message) {
    critical_section_enter_blocking(&receive_lock_);
    if (framed_messages_.empty()) {
        critical_section_exit(&receive_lock_);
        return false;
    }
    message = std::move(framed_messages_.front());
    framed_messages_.pop_front();
    critical_section_exit(&receive_lock_);
    return true;
}

bool Transport::is_closed() const {
    return closed_.load(std::memory_order_acquire);
}

std::uint32_t Transport::take_rx_bytes() {
    return rx_bytes_.exchange(0, std::memory_order_acq_rel);
}

std::uint32_t Transport::take_tx_bytes() {
    return tx_bytes_.exchange(0, std::memory_order_acq_rel);
}

}  // namespace krpc
