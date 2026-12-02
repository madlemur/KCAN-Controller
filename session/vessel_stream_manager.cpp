/*
 * KCAN Controller vessel stream setup and rollback.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "session/vessel_stream_manager.h"

#include "krpc/wire.h"
#include "session/resource_catalog.h"
#include "features/resource_stream.h"

#include <string>
#include <vector>

namespace kcan {

namespace {

std::vector<std::uint8_t> encode_object_argument(std::uint64_t object_id) {
    std::vector<std::uint8_t> argument;
    krpc::append_varint(argument, object_id);
    return argument;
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
    kcan::features::ResourceStreamFeature feature;
    const bool ready =
        feature.configure(session.resource_catalog,
                          session.resource_streams,
                          operations);
    return {ready, ready};
}

}  // namespace kcan
