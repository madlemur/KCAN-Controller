#include "kcan/freshness.h"

#include <cassert>
#include <cstdint>

/// Checks signal age boundaries, clock wraparound, and request backoff.
int main() {
    using kcan::Freshness;
    kcan::SignalFreshness signal(1000, 3000);
    assert(signal.state(0) == Freshness::Alarm);  // never received
    signal.mark(100);
    assert(signal.state(100) == Freshness::Fresh);
    assert(signal.state(1099) == Freshness::Fresh);
    assert(signal.state(1100) == Freshness::Stale);
    assert(signal.state(3099) == Freshness::Stale);
    assert(signal.state(3100) == Freshness::Alarm);
    signal.reset();
    assert(!signal.seen());
    assert(signal.state(100) == Freshness::Alarm);

    // Correct across a wrap of the 32-bit clock.
    signal.mark(0xFFFFFF00U);
    assert(signal.state(0x00000100U) == Freshness::Fresh);
    assert(signal.state(0x00000500U) == Freshness::Stale);

    kcan::RequestBackoff backoff(2000, 10000);
    assert(backoff.due(5));
    backoff.on_request(0);
    assert(!backoff.due(1999));
    assert(backoff.due(2000));
    backoff.on_request(2000);  // interval now 4000
    assert(!backoff.due(5999));
    assert(backoff.due(6000));
    backoff.on_request(6000);  // 8000
    backoff.on_request(14000);  // capped at 10000
    backoff.on_request(24000);
    assert(!backoff.due(33999));
    assert(backoff.due(34000));
    backoff.reset();
    assert(backoff.due(34001));
    backoff.on_request(34001);
    assert(!backoff.due(36000));
    assert(backoff.due(36001));
    return 0;
}
