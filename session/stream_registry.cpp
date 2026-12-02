/*
 * KCAN Controller kRPC stream lifecycle registry implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/stream_registry.h"

#include "session/stream_router.h"

namespace kcan {

void StreamRegistry::reset() {
    bindings_.clear();
}

bool StreamRegistry::add(
    const StreamSpec& spec,
    const std::vector<std::vector<std::uint8_t>>& arguments,
    StreamOperations& operations,
    std::uint64_t* stream_id_out,
    bool* rollback_succeeded) {
    std::uint64_t stream_id = kInvalidStreamId;
    if (!operations.add_stream(
            spec.service, spec.procedure, arguments, stream_id)) {
        return false;
    }
    if (spec.rate > 0.0f &&
        !operations.set_stream_rate(stream_id, spec.rate)) {
        const bool removed = operations.remove_stream(stream_id);
        if (rollback_succeeded != nullptr && !removed) {
            *rollback_succeeded = false;
        }
        return false;
    }
    bindings_.push_back({spec, stream_id});
    if (stream_id_out != nullptr) {
        *stream_id_out = stream_id;
    }
    return true;
}

bool StreamRegistry::remove(
    std::uint64_t& stream_id,
    StreamOperations& operations) {
    if (stream_id == kInvalidStreamId) {
        return true;
    }
    const std::uint64_t removed_id = stream_id;
    const bool removed = operations.remove_stream(removed_id);
    stream_id = kInvalidStreamId;
    for (std::size_t index = 0; index < bindings_.size();) {
        if (bindings_[index].stream_id == removed_id) {
            bindings_.erase(bindings_.begin() + index);
        } else {
            ++index;
        }
    }
    return removed;
}

bool StreamRegistry::remove_all(StreamOperations& operations) {
    bool success = true;
    for (const StreamBinding& binding : bindings_) {
        if (!operations.remove_stream(binding.stream_id)) {
            success = false;
        }
    }
    reset();
    return success;
}

bool StreamRegistry::rollback(
    std::size_t checkpoint,
    StreamOperations& operations) {
    bool success = true;
    if (checkpoint > bindings_.size()) {
        checkpoint = bindings_.size();
    }
    while (bindings_.size() > checkpoint) {
        const StreamBinding binding = bindings_.back();
        if (!operations.remove_stream(binding.stream_id)) {
            success = false;
        }
        bindings_.pop_back();
    }
    return success;
}

FeatureKind StreamRegistry::route(std::uint64_t stream_id) const {
    for (const StreamBinding& binding : bindings_) {
        if (binding.stream_id == stream_id) {
            return binding.spec.feature;
        }
    }
    return FeatureKind::Unknown;
}

std::uint64_t StreamRegistry::find(FeatureKind feature) const {
    for (const StreamBinding& binding : bindings_) {
        if (binding.spec.feature == feature) {
            return binding.stream_id;
        }
    }
    return kInvalidStreamId;
}

bool StreamRegistry::remove_feature(
    FeatureKind feature,
    StreamOperations& operations) {
    for (std::size_t index = 0; index < bindings_.size();) {
        if (bindings_[index].spec.feature == feature) {
            const std::uint64_t stream_id = bindings_[index].stream_id;
            const bool removed = operations.remove_stream(stream_id);
            bindings_.erase(bindings_.begin() + index);
            if (!removed) {
                return false;
            }
        } else {
            ++index;
        }
    }
    return true;
}

}  // namespace kcan
