/*
 * KCAN Controller lwIP TCP backend implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "krpc/lwip_tcp_backend.h"

#include "lwip/inet.h"
#include "lwip/ip_addr.h"
#include "lwip/ip.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"

#include <limits>

namespace krpc {

namespace {
constexpr std::uint32_t kConnectTimeoutMs = 5000;
}

LwipTcpBackend::LwipTcpBackend()
    : pcb_(nullptr),
      on_data_(nullptr),
      callback_context_(nullptr),
      connected_(false),
      closed_(true) {}

bool LwipTcpBackend::connect(const char* host, unsigned short port,
                             DataCallback on_data,
                             void* context) {
    close();

    ip4_addr_t address_ip = {};
    if (!ip4addr_aton(host, &address_ip)) {
        return false;
    }

    on_data_ = on_data;
    callback_context_ = context;
    connected_.store(false, std::memory_order_release);
    closed_.store(false, std::memory_order_release);

    cyw43_arch_lwip_begin();
    struct tcp_pcb* pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (pcb == nullptr) {
        cyw43_arch_lwip_end();
        closed_.store(true, std::memory_order_release);
        return false;
    }

    pcb_ = pcb;
    ip_addr_t address = IPADDR4_INIT(address_ip.addr);
    tcp_arg(pcb, this);
    tcp_recv(pcb, receive_callback);
    tcp_err(pcb, error_callback);
    tcp_poll(pcb, poll_callback, 1);
    ip_set_option(pcb, SOF_KEEPALIVE);
    pcb->keep_idle = 15000;
    pcb->keep_intvl = 5000;
    pcb->keep_cnt = 3;
    const err_t connect_result =
        tcp_connect(pcb, &address, port, connected_callback);
    cyw43_arch_lwip_end();

    if (connect_result != ERR_OK) {
        close();
        return false;
    }

    const std::uint32_t deadline =
        to_ms_since_boot(get_absolute_time()) + kConnectTimeoutMs;
    while (!connected_.load(std::memory_order_acquire) &&
           !closed_.load(std::memory_order_acquire) &&
           to_ms_since_boot(get_absolute_time()) < deadline) {
        cyw43_arch_poll();
        sleep_ms(10);
    }
    if (!connected_.load(std::memory_order_acquire) ||
        closed_.load(std::memory_order_acquire)) {
        close();
        return false;
    }
    return true;
}

void LwipTcpBackend::close() {
    struct tcp_pcb* pcb = pcb_;
    pcb_ = nullptr;
    connected_.store(false, std::memory_order_release);
    closed_.store(true, std::memory_order_release);

    cyw43_arch_lwip_begin();
    if (pcb != nullptr) {
        tcp_arg(pcb, nullptr);
        tcp_recv(pcb, nullptr);
        tcp_err(pcb, nullptr);
        if (tcp_close(pcb) != ERR_OK) {
            tcp_abort(pcb);
        }
    }
    cyw43_arch_lwip_end();
}

bool LwipTcpBackend::send(const std::uint8_t* bytes, std::size_t length) {
    if (!connected_.load(std::memory_order_acquire) ||
        closed_.load(std::memory_order_acquire) || pcb_ == nullptr ||
        length > std::numeric_limits<u16_t>::max()) {
        return false;
    }

    cyw43_arch_lwip_begin();
    if (tcp_sndbuf(pcb_) < length) {
        cyw43_arch_lwip_end();
        return false;
    }
    if (tcp_write(pcb_, bytes, static_cast<u16_t>(length),
                  TCP_WRITE_FLAG_COPY) != ERR_OK) {
        cyw43_arch_lwip_end();
        return false;
    }
    const bool success = tcp_output(pcb_) == ERR_OK;
    cyw43_arch_lwip_end();
    return success;
}

bool LwipTcpBackend::is_closed() const {
    return closed_.load(std::memory_order_acquire);
}

err_t LwipTcpBackend::connected_callback(void* arg, struct tcp_pcb* pcb,
                                         err_t err) {
    (void)pcb;
    LwipTcpBackend* backend = static_cast<LwipTcpBackend*>(arg);
    if (backend != nullptr) {
        backend->connected_.store(err == ERR_OK,
                                  std::memory_order_release);
        if (err != ERR_OK) {
            backend->closed_.store(true, std::memory_order_release);
            backend->pcb_ = nullptr;
        }
    }
    return ERR_OK;
}

err_t LwipTcpBackend::receive_callback(void* arg, struct tcp_pcb* pcb,
                                       struct pbuf* packet, err_t err) {
    LwipTcpBackend* backend = static_cast<LwipTcpBackend*>(arg);
    if (backend == nullptr) {
        if (packet != nullptr) {
            pbuf_free(packet);
        }
        return ERR_OK;
    }
    if (err != ERR_OK || packet == nullptr) {
        if (packet != nullptr) {
            pbuf_free(packet);
        }
        backend->connected_.store(false, std::memory_order_release);
        backend->closed_.store(true, std::memory_order_release);
        return ERR_OK;
    }

    std::size_t received = 0;
    for (struct pbuf* part = packet; part != nullptr; part = part->next) {
        if (backend->on_data_ != nullptr) {
            backend->on_data_(
                backend->callback_context_,
                static_cast<const std::uint8_t*>(part->payload),
                part->len);
        }
        received += part->len;
    }

    tcp_recved(pcb, static_cast<u16_t>(received));
    pbuf_free(packet);
    return ERR_OK;
}

err_t LwipTcpBackend::poll_callback(void* arg, struct tcp_pcb* pcb) {
    (void)pcb;
    LwipTcpBackend* backend = static_cast<LwipTcpBackend*>(arg);
    if (backend == nullptr) {
        return ERR_OK;
    }
    if (pcb->state == CLOSE_WAIT ||
        pcb->state == FIN_WAIT_1 ||
        pcb->state == FIN_WAIT_2 ||
        pcb->state == TIME_WAIT) {
        backend->connected_.store(false, std::memory_order_release);
        backend->closed_.store(true, std::memory_order_release);
    }
    return ERR_OK;
}

void LwipTcpBackend::error_callback(void* arg, err_t err) {
    (void)err;
    LwipTcpBackend* backend = static_cast<LwipTcpBackend*>(arg);
    if (backend != nullptr) {
        backend->pcb_ = nullptr;
        backend->connected_.store(false, std::memory_order_release);
        backend->closed_.store(true, std::memory_order_release);
    }
}

}  // namespace krpc
