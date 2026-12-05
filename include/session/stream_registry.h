/*
 * KCAN Controller kRPC stream lifecycle registry.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "krpc/feature.h"
#include "session/stream_operations.h"

#include <cstdint>
#include <vector>

namespace kcan {

struct StreamBinding {
    StreamSpec spec;
    std::uint64_t stream_id;
    std::vector<std::vector<std::uint8_t>> arguments;
};

class StreamRegistry {
public:
    void reset();
    std::size_t checkpoint() const { return bindings_.size(); }
    bool rollback(std::size_t checkpoint,
                  StreamOperations& operations);
    bool add(const StreamSpec& spec,
             const std::vector<std::vector<std::uint8_t>>& arguments,
             StreamOperations& operations,
             std::uint64_t* stream_id = nullptr,
             bool* rollback_succeeded = nullptr);
    bool remove(std::uint64_t& stream_id,
                StreamOperations& operations);
    bool remove_all(StreamOperations& operations);
    FeatureKind route(std::uint64_t stream_id) const;
    std::uint64_t find(FeatureKind feature) const;
    bool remove_feature(FeatureKind feature,
                        StreamOperations& operations);
    std::size_t size() const { return bindings_.size(); }
    const std::vector<StreamBinding>& bindings() const { return bindings_; }

private:
    std::vector<StreamBinding> bindings_;
};

}  // namespace kcan
