/*
 * KCAN Controller cross-core state lock.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <atomic>
#include <cstdint>

namespace kcan {

// For short task-context operations only; do not acquire from an interrupt.
class SharedLock {
public:
    class Guard {
    public:
        /// Spins until lock is acquired; use only for short task-context operations.
        explicit Guard(SharedLock& lock) : lock_(lock) {
            std::uint32_t expected = 0;
            while (!lock_.flag_.compare_exchange_weak(
                expected, 1, std::memory_order_acquire,
                std::memory_order_relaxed)) {
                expected = 0;
            }
        }
        /// Releases the lock acquired by this guard.
        ~Guard() { lock_.flag_.store(0, std::memory_order_release); }
        /// Copy construction is disabled; each guard owns one acquisition.
        Guard(const Guard&) = delete;
        /// Copy assignment is disabled to prevent duplicate lock ownership.
        Guard& operator=(const Guard&) = delete;

    private:
        SharedLock& lock_;
    };

private:
    std::atomic<std::uint32_t> flag_{0};
};

}  // namespace kcan
