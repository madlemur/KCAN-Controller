/*
 * KCAN Controller vessel resource kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/resource_catalog.h"
#include "session/stream_operations.h"
#include "session/stream_registry.h"
#include "session/vessel_session.h"

#include <cstdint>
#include <vector>

namespace kcan {
namespace features {

class ResourceStreamFeature {
public:
    static bool owns(FeatureKind feature) {
        return feature == FeatureKind::ResourceAmount ||
               feature == FeatureKind::ResourceCapacity;
    }
    static bool dispatch(FeatureKind feature,
                         std::uint64_t stream_id,
                         const std::vector<std::uint8_t>& value,
                         bool stream_is_null,
                         VesselSession& session,
                         StreamOperations& operations) {
        (void)stream_is_null;
        (void)operations;
        return ResourceStreamFeature{}.handle(feature, stream_id, value, session);
    }

    bool configure(ResourceCatalog& catalog,
                   StreamRegistry& registry,
                   StreamOperations& operations,
                   bool* rollback_succeeded = nullptr);
    bool handle(FeatureKind feature,
                std::uint64_t stream_id,
                const std::vector<std::uint8_t>& value,
                VesselSession& session) const;
};

}  // namespace features
}  // namespace kcan
