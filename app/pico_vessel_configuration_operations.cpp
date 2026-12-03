/*
 * KCAN Controller Pico vessel configuration adapter implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/pico_vessel_configuration_operations.h"

namespace kcan {
namespace app {

PicoVesselConfigurationOperations::PicoVesselConfigurationOperations(
    RpcInvoke invoke_rpc,
    ResourceCatalogPublisher& resource_catalog_publisher)
    : invoke_rpc_(invoke_rpc),
      resource_catalog_publisher_(resource_catalog_publisher) {}

bool PicoVesselConfigurationOperations::invoke(
    const char* service,
    const char* procedure,
    const std::vector<std::vector<std::uint8_t>>& arguments,
    std::vector<std::uint8_t>& result) {
    return invoke_rpc_ != nullptr &&
           invoke_rpc_(service, procedure, arguments, result);
}

bool PicoVesselConfigurationOperations::publish_resource_catalog(
    const std::vector<std::string>& names,
    std::uint16_t generation) {
    return resource_catalog_publisher_.publish(names, generation);
}

}  // namespace app
}  // namespace kcan
