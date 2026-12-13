/*
 * Receiver-side helpers shared by KCAN modules: signal age tracking and
 * snapshot-request back-off. Some signals stop without an "expired" frame, so
 * each module must decide for itself when a signal has gone quiet.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>

namespace kcan {

enum class Freshness : std::uint8_t {
    Fresh,  // Updated within the fresh limit.
    Stale,  // Older than the fresh limit; show with caution.
    Alarm,  // Older than the alarm limit, or never received; do not show.
};

// Tracks the age of one signal. Ages use unsigned subtraction, so they stay
// correct across a wrap of the 32-bit millisecond clock.
class SignalFreshness {
public:
    /// Sets exclusive fresh and alarm age limits in milliseconds.
    /// The limits are not validated or reordered.
    constexpr SignalFreshness(std::uint32_t fresh_ms, std::uint32_t alarm_ms)
        : fresh_ms_(fresh_ms), alarm_ms_(alarm_ms) {}

    /// Records a signal update at now_ms.
    void mark(std::uint32_t now_ms) {
        updated_ms_ = now_ms;
        seen_ = true;
    }

    /// Marks the signal unseen without changing the saved timestamp.
    void reset() { seen_ = false; }

    /// Reports whether an update has been recorded since reset.
    bool seen() const { return seen_; }

    /// Returns elapsed milliseconds using unsigned subtraction, or zero if unseen.
    std::uint32_t age(std::uint32_t now_ms) const {
        return seen_ ? now_ms - updated_ms_ : 0;
    }

    /// Classifies signal age; unseen signals are Alarm and limits are exclusive.
    Freshness state(std::uint32_t now_ms) const {
        if (!seen_) {
            return Freshness::Alarm;
        }
        const std::uint32_t elapsed = age(now_ms);
        if (elapsed < fresh_ms_) {
            return Freshness::Fresh;
        }
        return elapsed < alarm_ms_ ? Freshness::Stale : Freshness::Alarm;
    }

private:
    std::uint32_t fresh_ms_;
    std::uint32_t alarm_ms_;
    std::uint32_t updated_ms_ = 0;
    bool seen_ = false;
};

// Spaces repeated snapshot requests: the first is due immediately, then the
// interval doubles after each request up to a maximum. Reset once the
// requested data arrives.
class RequestBackoff {
public:
    /// Sets the initial and maximum request intervals without validating them.
    constexpr RequestBackoff(std::uint32_t initial_ms, std::uint32_t max_ms)
        : initial_ms_(initial_ms), max_ms_(max_ms), interval_ms_(initial_ms) {}

    /// Reports whether the first request or the next interval is due.
    bool due(std::uint32_t now_ms) const {
        return !requested_ || now_ms - last_request_ms_ >= interval_ms_;
    }

    /// Records a request and increases the interval after the first request.
    /// Caps at max_ms using integer max_ms/2; does not check whether due.
    void on_request(std::uint32_t now_ms) {
        if (requested_) {
            interval_ms_ = interval_ms_ >= max_ms_ / 2 ? max_ms_
                                                        : interval_ms_ * 2;
        }
        requested_ = true;
        last_request_ms_ = now_ms;
    }

    /// Makes the next request immediately due and restores the initial interval.
    void reset() {
        requested_ = false;
        interval_ms_ = initial_ms_;
    }

private:
    std::uint32_t initial_ms_;
    std::uint32_t max_ms_;
    std::uint32_t interval_ms_;
    std::uint32_t last_request_ms_ = 0;
    bool requested_ = false;
};

}  // namespace kcan
