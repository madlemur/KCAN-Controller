/*
 * KCAN Controller vessel stream configuration.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "session/stream_operations.h"
#include "session/vessel_session.h"
#include "session/vessel_stream_manager.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kcan {

class VesselConfigurationOperations {
public:
    virtual ~VesselConfigurationOperations() = default;

    virtual bool invoke(const char* service,
                        const char* procedure,
                        const std::vector<std::vector<std::uint8_t>>& arguments,
                        std::vector<std::uint8_t>& result) = 0;
    virtual bool publish_resource_catalog(
        const std::vector<std::string>& names,
        std::uint16_t generation) = 0;
};

bool configure_vessel(VesselSession& session,
                      std::uint64_t vessel_id,
                      StreamOperations& stream_operations,
                      VesselStreamManager& stream_manager,
                      VesselConfigurationOperations& configuration_operations);

void publish_empty_resource_catalog(
    ResourceCatalog& catalog,
    VesselConfigurationOperations& configuration_operations);

}  // namespace kcan
