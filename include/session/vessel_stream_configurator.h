/*
 * KCAN Controller vessel stream configuration.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/vessel_session.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kcan {

class VesselConfigurationOperations {
public:
    /// Destroys the vessel configuration operations interface.
    virtual ~VesselConfigurationOperations() = default;

    /// Invokes a procedure and writes its encoded result on success.
    virtual bool invoke(const char* service,
                        const char* procedure,
                        const std::vector<std::vector<std::uint8_t>>& arguments,
                        std::vector<std::uint8_t>& result) = 0;
    /// Publishes resource names for a catalog generation.
    virtual bool publish_resource_catalog(
        const std::vector<std::string>& names,
        std::uint16_t generation) = 0;
};

/// Configures vessel features in order, updating session and creating streams.
/// Flight setup is required; failures in later optional features do not fail
/// the overall configuration. Setup may leave partial state on failure.
bool configure_vessel(VesselSession& session,
                      std::uint64_t vessel_id,
                      StreamOperations& stream_operations,
                      VesselConfigurationOperations& configuration_operations);

/// Increments the catalog generation and attempts to publish an empty catalog.
/// Logs publication failure; does not clear local names, readings, or streams.
void publish_empty_resource_catalog(
    ResourceCatalog& catalog,
    VesselConfigurationOperations& configuration_operations);

}  // namespace kcan
