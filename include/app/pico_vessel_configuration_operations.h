/*
 * KCAN Controller Pico vessel configuration adapters.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "app/krpc_stream_operations.h"
#include "app/resource_catalog_publisher.h"
#include "session/vessel_stream_configurator.h"

namespace kcan {
namespace app {

class PicoVesselConfigurationOperations final
    : public VesselConfigurationOperations {
public:
    /// Stores the RPC callback and publisher; the publisher must outlive this adapter.
    PicoVesselConfigurationOperations(
        RpcInvoke invoke_rpc,
        ResourceCatalogPublisher& resource_catalog_publisher);

    /// Delegates to the callback, or returns false if no callback was supplied.
    bool invoke(
        const char* service,
        const char* procedure,
        const std::vector<std::vector<std::uint8_t>>& arguments,
        std::vector<std::uint8_t>& result) override;
    /// Delegates resource catalog publication to the supplied publisher.
    bool publish_resource_catalog(
        const std::vector<std::string>& names,
        std::uint16_t generation) override;

private:
    RpcInvoke invoke_rpc_;
    ResourceCatalogPublisher& resource_catalog_publisher_;
};

}  // namespace app
}  // namespace kcan
