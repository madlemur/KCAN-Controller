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
    /// Drops local bindings without removing the corresponding server streams.
    void reset();
    /// Returns a position suitable for rolling back subsequent additions.
    std::size_t checkpoint() const { return bindings_.size(); }
    /// Removes bindings after checkpoint in reverse order, requesting server removal.
    /// Drops local bindings even when removal fails; oversized checkpoints are clamped.
    bool rollback(std::size_t checkpoint,
                  StreamOperations& operations);
    /// Creates a stream, optionally sets its positive rate, and stores its binding.
    /// On rate failure, attempts removal; sets rollback_succeeded to false only
    /// when that removal fails. The optional outputs are otherwise not initialized.
    bool add(const StreamSpec& spec,
             const std::vector<std::vector<std::uint8_t>>& arguments,
             StreamOperations& operations,
             std::uint64_t* stream_id = nullptr,
             bool* rollback_succeeded = nullptr);
    /// Requests removal of every bound stream and clears all local bindings.
    /// Returns false if any removal fails, but still attempts the rest.
    bool remove_all(StreamOperations& operations);
    /// Returns the first feature bound to an ID, or Unknown if none matches.
    FeatureKind route(std::uint64_t stream_id) const;
    /// Returns the first stream ID bound to a feature, or kInvalidStreamId.
    std::uint64_t find(FeatureKind feature) const;
    /// Removes matching streams in order, erasing each local binding.
    /// Stops at the first failed server removal after erasing that binding.
    bool remove_feature(FeatureKind feature,
                        StreamOperations& operations);
    /// Returns the number of locally recorded bindings.
    std::size_t size() const { return bindings_.size(); }
    /// Returns a view of the local bindings, invalidated by registry mutation.
    const std::vector<StreamBinding>& bindings() const { return bindings_; }

private:
    std::vector<StreamBinding> bindings_;
};

}  // namespace kcan
