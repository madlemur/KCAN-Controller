/*
 * KCAN Controller vessel resource kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/resource_stream.h"

#include "krpc/wire.h"
#include "session/stream_router.h"

#include <string>
#include <vector>

namespace kcan {
namespace features {

namespace {

std::vector<std::uint8_t> encode_object_argument(
    std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
}

std::vector<std::uint8_t> encode_resource_name(
    const std::string& name) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, name.size());
    argument.insert(argument.end(), name.begin(), name.end());
    return argument;
}

}  // namespace

bool ResourceStreamFeature::configure(
    ResourceCatalog& catalog,
    StreamRegistry& registry,
    StreamOperations& operations,
    bool* rollback_succeeded) {
    const std::size_t checkpoint = registry.checkpoint();
    catalog.streams.clear();
    for (std::size_t index = 0;
         index < catalog.names.size(); ++index) {
        for (bool is_capacity : {false, true}) {
            const char* procedure =
                is_capacity ? "Resources_Max" : "Resources_Amount";
            const FeatureKind kind = is_capacity
                ? FeatureKind::ResourceCapacity
                : FeatureKind::ResourceAmount;
            std::uint64_t stream_id = kInvalidStreamId;
            if (!registry.add(
                    {kind, StreamScope::Vessel,
                     "SpaceCenter", procedure, 1.0f, false},
                    {encode_object_argument(catalog.resources_id),
                     encode_resource_name(catalog.names[index])},
                    operations, &stream_id, rollback_succeeded)) {
                catalog.streams.clear();
                catalog.readings.clear();
                if (rollback_succeeded != nullptr) {
                    const bool previous_succeeded = *rollback_succeeded;
                    const bool registry_succeeded =
                        registry.rollback(checkpoint, operations);
                    *rollback_succeeded =
                        previous_succeeded && registry_succeeded;
                } else {
                    registry.rollback(checkpoint, operations);
                }
                return false;
            }
            catalog.streams.push_back(
                {stream_id, index, is_capacity});
        }
    }
    return true;
}

}  // namespace features
}  // namespace kcan
