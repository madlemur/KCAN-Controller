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
    const std::size_t checkpoint = session.flight_streams.checkpoint();
    const std::size_t initial_stream_count =
        session.flight_stream_ids.size();
    std::uint64_t altitude_stream = kInvalidStreamId;
    std::uint64_t speed_stream = kInvalidStreamId;

    if (!session.flight_streams.add(
            {kcan::FeatureKind::FlightAltitude, kcan::StreamScope::Vessel,
             "SpaceCenter", "Flight_get_Altitude", 0.0f, true},
            {encode_object_argument(flight_object_id)},
            operations, &altitude_stream)) {
        return {false, true};
    }
    session.flight_stream_ids.push_back(altitude_stream);

    if (!session.flight_streams.add(
            {kcan::FeatureKind::FlightSpeed, kcan::StreamScope::Vessel,
             "SpaceCenter", "Flight_get_Speed", 0.0f, true},
            {encode_object_argument(flight_object_id)},
            operations, &speed_stream)) {
        const bool rollback_succeeded =
            session.flight_streams.rollback(checkpoint, operations);
        session.flight_stream_ids.resize(initial_stream_count);
        return {false, rollback_succeeded};
    }
    session.flight_stream_ids.push_back(speed_stream);

    session.active_vessel_id = vessel_id;
    session.flight_streams_added = true;
    return {true, true};
}

bool VesselStreamManager::add_optional_stream(
    VesselSession& session, const char* procedure,
    std::uint64_t object_id, std::uint64_t& stream_id,
    StreamOperations& operations,
    FeatureKind feature) const {
    if (!session.flight_streams.add(
            {feature, kcan::StreamScope::Vessel,
             "SpaceCenter", procedure, 0.0f, false},
            {encode_object_argument(object_id)},
            operations, &stream_id)) {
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
