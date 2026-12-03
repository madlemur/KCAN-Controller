/*
 * KCAN Controller CAN resource catalog publisher.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/clock.h"
#include "kcan/protocol.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kcan {
namespace app {

class ResourceCatalogPublisher {
public:
    explicit ResourceCatalogPublisher(krpc::Clock& clock);

    bool publish(const std::vector<std::string>& names,
                 std::uint16_t generation);

private:
    void enqueue_begin(const ResourceCatalogBegin& begin);
    void enqueue_name(const ResourceNameFragment& fragment);

    krpc::Clock& clock_;
};

}  // namespace app
}  // namespace kcan
