/*
 * KCAN Controller CAN resource catalog publisher.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/clock.h"
#include "kcan/protocol.h"
#include "session/resource_catalog.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kcan {
namespace app {

class ResourceCatalogPublisher {
public:
    /// Uses clock for queue retry delays; clock must outlive this publisher.
    explicit ResourceCatalogPublisher(krpc::Clock& clock);

    /// Validates and enqueues the catalog header and fragmented names.
    /// Returns false on invalid lengths or queue timeout; earlier frames may
    /// already have been enqueued and are not rolled back.
    bool publish(const std::vector<std::string>& names,
                 std::uint16_t generation);
    /// Publishes names, then readings with both amount and capacity present.
    /// Stops at the first enqueue failure; previously enqueued frames remain.
    bool publish_snapshot(const ResourceCatalog& catalog);

private:
    /// Declared but not implemented or used by the current publisher.
    void enqueue_begin(const ResourceCatalogBegin& begin);
    /// Declared but not implemented or used by the current publisher.
    void enqueue_name(const ResourceNameFragment& fragment);

    krpc::Clock& clock_;
};

}  // namespace app
}  // namespace kcan
