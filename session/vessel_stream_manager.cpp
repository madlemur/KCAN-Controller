/*
 * KCAN Controller vessel stream setup and rollback.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/vessel_stream_manager.h"

#include "krpc/wire.h"
#include "session/resource_catalog.h"

#include <string>
#include <vector>

namespace kcan {

namespace {

std::vector<std::uint8_t> encode_object_argument(std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
}

bool add_resource_amount_or_capacity(
    ResourceCatalog& catalog, std::size_t resource_index,
    bool is_capacity, StreamOperations& operations,
    bool& rollback_succeeded) {
    std::uint64_t stream_id = kInvalidStreamId;
    const std::string& name = catalog.names[resource_index];
    std::vector<std::uint8_t> resource_name(name.begin(), name.end());
    std::vector<std::uint8_t> encoded_name;
    krpc::append_varint(encoded_name, resource_name.size());
    encoded_name.insert(
        encoded_name.end(), resource_name.begin(), resource_name.end());

    const char* procedure =
        is_capacity ? "Resources_Max" : "Resources_Amount";
    if (!operations.add_stream(
            "SpaceCenter", procedure,
            {encode_object_argument(catalog.resources_id),
             encoded_name},
            stream_id)) {
        return false;
    }

    if (!operations.set_stream_rate(stream_id, 1.0f)) {
        if (!operations.remove_stream(stream_id)) {
            rollback_succeeded = false;
        }
        return false;
    }

    catalog.streams.push_back(
        {stream_id, resource_index, is_capacity});
    return true;
}

bool rollback_resource_streams(
    VesselSession& session, StreamOperations& operations) {
    bool succeeded = true;
    for (const ResourceStream& stream :
         session.resource_catalog.streams) {
        if (!operations.remove_stream(stream.stream_id)) {
            succeeded = false;
        }
    }
    session.resource_catalog.streams.clear();
    session.resource_catalog.readings.clear();
    session.streams.resource_streams.clear();
    return succeeded;
}

}  // namespace

StreamSetupResult VesselStreamManager::add_required_flight_streams(
    VesselSession& session, std::uint64_t vessel_id,
    std::uint64_t flight_object_id,
    StreamOperations& operations) const {
    StreamRouter& streams = session.streams;
    const std::size_t initial_stream_count =
        session.flight_stream_ids.size();
    const std::uint64_t previous_altitude_stream =
        streams.altitude_stream;
    const std::uint64_t previous_speed_stream =
        streams.speed_stream;
    const std::uint64_t previous_vertical_speed_stream =
        streams.vertical_speed_stream;

    if (!operations.add_stream(
            "SpaceCenter", "Flight_get_Altitude",
            {encode_object_argument(flight_object_id)},
            streams.altitude_stream)) {
        return {false, true};
    }
    session.flight_stream_ids.push_back(streams.altitude_stream);

    if (!operations.add_stream(
            "SpaceCenter", "Flight_get_Speed",
            {encode_object_argument(flight_object_id)},
            streams.speed_stream)) {
        const bool rollback_succeeded =
            streams.altitude_stream == kInvalidStreamId ||
            operations.remove_stream(streams.altitude_stream);
        session.flight_stream_ids.resize(initial_stream_count);
        streams.altitude_stream = previous_altitude_stream;
        streams.speed_stream = previous_speed_stream;
        streams.vertical_speed_stream = previous_vertical_speed_stream;
        return {false, rollback_succeeded};
    }
    session.flight_stream_ids.push_back(streams.speed_stream);

    session.active_vessel_id = vessel_id;
    session.flight_streams_added = true;
    return {true, true};
}

bool VesselStreamManager::add_optional_stream(
    VesselSession& session, const char* procedure,
    std::uint64_t object_id, std::uint64_t& stream_id,
    StreamOperations& operations) const {
    if (!operations.add_stream(
            "SpaceCenter", procedure,
            {encode_object_argument(object_id)}, stream_id)) {
        return false;
    }
    session.flight_stream_ids.push_back(stream_id);
    return true;
}

StreamSetupResult VesselStreamManager::add_resource_streams(
    VesselSession& session, StreamOperations& operations) const {
    bool rollback_succeeded = true;
    for (std::size_t index = 0;
         index < session.resource_catalog.names.size(); ++index) {
        if (!add_resource_amount_or_capacity(
                session.resource_catalog, index, false,
                operations, rollback_succeeded) ||
            !add_resource_amount_or_capacity(
                session.resource_catalog, index, true,
                operations, rollback_succeeded)) {
            rollback_succeeded =
                rollback_resource_streams(session, operations) &&
                rollback_succeeded;
            return {false, rollback_succeeded};
        }
    }

    session.streams.resource_streams.clear();
    for (const ResourceStream& stream :
         session.resource_catalog.streams) {
        session.streams.resource_streams.push_back(stream.stream_id);
    }
    return {true, true};
}

}  // namespace kcan
