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
