/*
 * KCAN Controller vessel resource kRPC feature.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/resource_catalog.h"
#include "session/stream_operations.h"
#include "session/stream_registry.h"

namespace kcan {
namespace features {

class ResourceStreamFeature {
public:
    bool configure(ResourceCatalog& catalog,
                   StreamRegistry& registry,
                   StreamOperations& operations,
                   bool* rollback_succeeded = nullptr);
};

}  // namespace features
}  // namespace kcan
