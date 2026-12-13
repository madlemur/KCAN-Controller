/*
 * KCAN Controller lock contract for transport callback state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

namespace krpc {

class Lock {
public:
    /// Destroys the interface; concrete implementations own their cleanup policy.
    virtual ~Lock() = default;

    /// Acquires the lock, waiting according to the implementation's policy.
    virtual void lock() = 0;
    /// Releases a previously acquired lock.
    virtual void unlock() = 0;
};

class LockGuard {
public:
    /// Acquires lock immediately; lock must outlive the guard.
    explicit LockGuard(Lock& lock) : lock_(lock) {
        lock_.lock();
    }

    /// Releases the lock acquired by the constructor.
    ~LockGuard() {
        lock_.unlock();
    }

    /// Copy construction is disabled; each guard owns one acquisition.
    LockGuard(const LockGuard&) = delete;
    /// Copy assignment is disabled to prevent duplicate lock ownership.
    LockGuard& operator=(const LockGuard&) = delete;

private:
    Lock& lock_;
};

}  // namespace krpc
