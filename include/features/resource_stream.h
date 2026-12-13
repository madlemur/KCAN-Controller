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
    /// Clears catalog stream records and creates amount and capacity streams for
    /// every catalog name; existing registry bindings are not removed first.
    /// On failure clears catalog streams/readings and rolls back new bindings.
    /// rollback_succeeded, when supplied, must initially hold the caller's
    /// current rollback status; it is set false if any rollback fails.
    bool configure(ResourceCatalog& catalog,
                   StreamRegistry& registry,
                   StreamOperations& operations,
                   bool* rollback_succeeded = nullptr);
    /// Decodes and stores a resource value, publishing when both readings exist.
    /// Ignores values outside active flight; publication failure is not propagated.
    bool handle(FeatureKind feature,
                std::uint64_t stream_id,
                const std::vector<std::uint8_t>& value,
                VesselSession& session) const;
};

}  // namespace features
}  // namespace kcan
