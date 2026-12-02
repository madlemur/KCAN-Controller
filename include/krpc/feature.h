/*
 * KCAN Controller kRPC feature stream contracts.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstdint>
#include <vector>

namespace kcan {

enum class StreamScope : std::uint8_t {
    Scene,
    Vessel,
};

enum class FeatureKind : std::uint8_t {
    Unknown,
    NavballSAS,
    NavballRCS,
    NavballTarget,
    ResourceAmount,
    ResourceCapacity,
};

struct StreamSpec {
    FeatureKind feature;
    StreamScope scope;
    const char* service;
    const char* procedure;
    float rate;
    bool required;
};

inline bool decode_bool_stream(
    const std::vector<std::uint8_t>& value) {
    if (value.size() != 8 && value.size() != 1) {
        return false;
    }
    return value.back() != 0;
}

}  // namespace kcan
