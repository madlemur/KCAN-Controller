/*
 * KCAN Controller lock contract for transport callback state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

namespace krpc {

class Lock {
public:
    virtual ~Lock() = default;

    virtual void lock() = 0;
    virtual void unlock() = 0;
};

class LockGuard {
public:
    explicit LockGuard(Lock& lock) : lock_(lock) {
        lock_.lock();
    }

    ~LockGuard() {
        lock_.unlock();
    }

    LockGuard(const LockGuard&) = delete;
    LockGuard& operator=(const LockGuard&) = delete;

private:
    Lock& lock_;
};

}  // namespace krpc
