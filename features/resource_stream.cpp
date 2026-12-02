/*
 * KCAN Controller vessel resource kRPC feature implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/resource_stream.h"

#include "krpc/wire.h"
#include "can_controller.h"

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

bool ResourceStreamFeature::handle(
    FeatureKind feature,
    std::uint64_t stream_id,
    const std::vector<std::uint8_t>& value,
    VesselSession& session) const {
    if (feature != FeatureKind::ResourceAmount &&
        feature != FeatureKind::ResourceCapacity) {
        return false;
    }
    if (!session.should_process_flight_streams()) return true;
    float resource_value = 0.0f;
    if (!krpc::decode_float(value, resource_value)) {
        std::printf("Received invalid vessel resource value\n");
        return false;
    }
    for (const ResourceStream& resource_stream :
         session.resource_catalog.streams) {
        if (stream_id != resource_stream.stream_id ||
            resource_stream.resource_index >=
                session.resource_catalog.readings.size()) {
            continue;
        }
        if (session.set_resource_value(
                resource_stream.resource_index,
                resource_stream.is_capacity, resource_value)) {
            ResourceReading& reading =
                session.resource_catalog.readings[
                    resource_stream.resource_index];
            const kcan::ResourceValue published = {
                static_cast<std::uint16_t>(
                    resource_stream.resource_index + 1),
                reading.amount,
                reading.capacity,
            };
            can_publish_resource_value(published);
        }
        return true;
    }
    return false;
}

}  // namespace features
}  // namespace kcan
