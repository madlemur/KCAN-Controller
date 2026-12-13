/*
 * KCAN Controller vessel resource catalog state.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kcan {

struct ResourceStream {
    std::uint64_t stream_id;
    std::size_t resource_index;
    bool is_capacity;
};

struct ResourceReading {
    float amount;
    float capacity;
    bool has_amount;
    bool has_capacity;
};

class ResourceCatalog {
public:
    /// Clears the resource ID, generation, names, stream bindings, and readings.
    void reset() {
        resources_id = 0;
        generation = 0;
        streams.clear();
        readings.clear();
        names.clear();
    }

    /// Replaces names and initializes one empty reading per name.
    /// Existing stream bindings, resource ID, and generation are retained.
    void set_names(const std::vector<std::string>& names) {
        this->names = names;
        readings.assign(names.size(), {0.0f, 0.0f, false, false});
    }

    std::uint64_t resources_id = 0;
    std::uint16_t generation = 0;
    std::vector<std::string> names;
    std::vector<ResourceStream> streams;
    std::vector<ResourceReading> readings;
};

}  // namespace kcan
