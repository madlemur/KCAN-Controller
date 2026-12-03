/*
 * KCAN Controller CAN resource catalog publisher implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/resource_catalog_publisher.h"

#include "can_controller.h"

#include <algorithm>
#include <cstdio>
#include <limits>

namespace kcan {
namespace app {

namespace {
constexpr std::uint32_t kPublishTimeoutMs = 100;

template <typename Message, typename Publisher>
bool enqueue(krpc::Clock& clock,
             Publisher publisher,
             const Message& message) {
    const std::uint32_t started_ms = clock.now_ms();
    while (!publisher(message)) {
        if (clock.now_ms() - started_ms >= kPublishTimeoutMs) {
            std::printf("Dropped CAN publish message: queue timeout\n");
            return false;
        }
        clock.sleep_ms(1);
    }
    return true;
}
}  // namespace

ResourceCatalogPublisher::ResourceCatalogPublisher(krpc::Clock& clock)
    : clock_(clock) {}

bool ResourceCatalogPublisher::publish(
    const std::vector<std::string>& names,
    std::uint16_t generation) {
    if (names.size() > std::numeric_limits<std::uint16_t>::max()) {
        return false;
    }
    for (const std::string& name : names) {
        if (name.empty() ||
            name.size() > std::numeric_limits<std::uint8_t>::max()) {
            return false;
        }
    }

    const ResourceCatalogBegin begin = {
        generation,
        static_cast<std::uint16_t>(names.size()),
    };
    if (!enqueue(clock_, can_publish_resource_catalog, begin)) {
        return false;
    }

    for (std::size_t index = 0; index < names.size(); ++index) {
        const std::uint16_t resource_id =
            static_cast<std::uint16_t>(index + 1);
        const std::string& name = names[index];
        for (std::size_t offset = 0; offset < name.size();) {
            ResourceNameFragment fragment = {};
            fragment.generation = generation;
            fragment.resource_id = resource_id;
            fragment.total_length = static_cast<std::uint8_t>(name.size());
            fragment.offset = static_cast<std::uint8_t>(offset);
            fragment.length = static_cast<std::uint8_t>(
                std::min<std::size_t>(
                    kResourceNameFragmentBytes, name.size() - offset));
            for (std::uint8_t byte = 0; byte < fragment.length; ++byte) {
                fragment.bytes[byte] =
                    static_cast<std::uint8_t>(name[offset + byte]);
            }
            if (!enqueue(clock_, can_publish_resource_name, fragment)) {
                return false;
            }
            offset += fragment.length;
        }
    }
    return true;
}

bool ResourceCatalogPublisher::publish_snapshot(
    const ResourceCatalog& catalog) {
    if (!publish(catalog.names, catalog.generation)) {
        return false;
    }
    for (std::size_t index = 0;
         index < catalog.names.size() && index < catalog.readings.size();
         ++index) {
        const ResourceReading& reading = catalog.readings[index];
        if (!reading.has_amount || !reading.has_capacity) {
            continue;
        }
        const ResourceValue value = {
            static_cast<std::uint16_t>(index + 1),
            reading.amount,
            reading.capacity,
        };
        if (!enqueue(clock_, can_publish_resource_value, value)) {
            return false;
        }
    }
    return true;
}

}  // namespace app
}  // namespace kcan
