/*
 * KCAN Controller four-row readout telemetry implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "features/readout_telemetry.h"

#include "can_controller.h"
#include "krpc/messages.h"
#include "krpc/wire.h"

#include <cstdio>

namespace kcan::features {
namespace {

std::vector<std::uint8_t> object_argument(std::uint64_t id) {
    std::vector<std::uint8_t> result;
    krpc::append_varint(result, id);
    return result;
}

bool add(StreamRegistry& registry, FeatureKind feature, const char* procedure,
         const std::vector<std::vector<std::uint8_t>>& arguments,
         StreamOperations& operations) {
    if (registry.add({feature, StreamScope::Vessel, "SpaceCenter", procedure,
                      0.0f, false}, arguments, operations)) {
        return true;
    }
    std::printf("Failed to add readout stream %s\n", procedure);
    return false;
}

bool is_target_source(FeatureKind feature) {
    return feature == FeatureKind::ReadoutTargetVessel ||
           feature == FeatureKind::ReadoutTargetBody ||
           feature == FeatureKind::ReadoutTargetDockingPort;
}

ReadoutValue readout_value(FeatureKind feature) {
    switch (feature) {
    case FeatureKind::ReadoutGroundAltitude: return ReadoutValue::GroundAltitude;
    case FeatureKind::ReadoutOrbitalSpeed: return ReadoutValue::OrbitalSpeed;
    case FeatureKind::ReadoutSurfaceSpeed: return ReadoutValue::SurfaceSpeed;
    case FeatureKind::ReadoutMissionTime: return ReadoutValue::MissionTime;
    case FeatureKind::ReadoutApoapsis: return ReadoutValue::Apoapsis;
    case FeatureKind::ReadoutPeriapsis: return ReadoutValue::Periapsis;
    case FeatureKind::ReadoutTargetSpeed: return ReadoutValue::TargetSpeed;
    case FeatureKind::ReadoutManeuverTime: return ReadoutValue::ManeuverTime;
    case FeatureKind::ReadoutSeaLevelAltitude: return ReadoutValue::SeaLevelAltitude;
    case FeatureKind::ReadoutTargetDistance: return ReadoutValue::TargetDistance;
    default: return ReadoutValue::Count;
    }
}

}  // namespace

bool ReadoutTelemetryFeature::owns(FeatureKind feature) {
    return readout_value(feature) != ReadoutValue::Count ||
           is_target_source(feature);
}

bool ReadoutTelemetryFeature::dispatch(
    FeatureKind feature, std::uint64_t, const std::vector<std::uint8_t>& value,
    bool is_null, VesselSession& session, StreamOperations& operations) {
    return ReadoutTelemetryFeature{}.handle(
        feature, value, is_null, session, operations);
}

bool ReadoutTelemetryFeature::configure(
    std::uint64_t orbit_id, VesselSession& session,
    StreamOperations& operations) const {
    bool ok = true;
    auto& registry = session.readout_streams;
    const auto flight = object_argument(session.flight_object_id);
    const auto surface = object_argument(session.surface_flight_object_id);
    const auto vessel = object_argument(session.active_vessel_id);
    ok = add(registry, FeatureKind::ReadoutGroundAltitude,
             "Flight_get_SurfaceAltitude", {flight}, operations) && ok;
    ok = add(registry, FeatureKind::ReadoutSeaLevelAltitude,
             "Flight_get_MeanAltitude", {flight}, operations) && ok;
    ok = add(registry, FeatureKind::ReadoutSurfaceSpeed,
             "Flight_get_Speed", {surface}, operations) && ok;
    ok = add(registry, FeatureKind::ReadoutMissionTime,
             "Vessel_get_MET", {vessel}, operations) && ok;
    if (orbit_id != 0) {
        const auto orbit = object_argument(orbit_id);
        ok = add(registry, FeatureKind::ReadoutOrbitalSpeed,
                 "Orbit_get_Speed", {orbit}, operations) && ok;
        ok = add(registry, FeatureKind::ReadoutApoapsis,
                 "Orbit_get_ApoapsisAltitude", {orbit}, operations) && ok;
        ok = add(registry, FeatureKind::ReadoutPeriapsis,
                 "Orbit_get_PeriapsisAltitude", {orbit}, operations) && ok;
    } else {
        ok = false;
    }
    ok = add(registry, FeatureKind::ReadoutTargetVessel,
             "get_TargetVessel", {}, operations) && ok;
    ok = add(registry, FeatureKind::ReadoutTargetBody,
             "get_TargetBody", {}, operations) && ok;
    ok = add(registry, FeatureKind::ReadoutTargetDockingPort,
             "get_TargetDockingPort", {}, operations) && ok;
    return ok;
}

bool ReadoutTelemetryFeature::clear_target(
    VesselSession& session, StreamOperations& operations) {
    can_clear_readout_value(ReadoutValue::TargetSpeed);
    can_clear_readout_value(ReadoutValue::TargetDistance);
    session.readout_target_id = 0;
    session.readout_target_source = FeatureKind::Unknown;
    bool ok = session.readout_streams.remove_feature(
        FeatureKind::ReadoutTargetSpeed, operations);
    ok = session.readout_streams.remove_feature(
        FeatureKind::ReadoutTargetDistance, operations) && ok;
    if (!ok) std::printf("Failed to remove target readout streams\n");
    return ok;
}

bool ReadoutTelemetryFeature::handle(
    FeatureKind feature, const std::vector<std::uint8_t>& value,
    bool is_null, VesselSession& session, StreamOperations& operations) const {
    if (!session.should_process_flight_streams()) return true;
    if (is_target_source(feature)) {
        std::uint64_t id = 0;
        if (!is_null && (!krpc::decode_u64(value, id) || id == 0)) return false;
        if (id == 0) {
            return session.readout_target_source != feature ||
                   clear_target(session, operations);
        }
        if (session.readout_target_source == feature &&
            session.readout_target_id == id) return true;
        if (!clear_target(session, operations)) return false;
        session.readout_target_source = feature;
        session.readout_target_id = id;
        const char* position = feature == FeatureKind::ReadoutTargetVessel
            ? "Vessel_Position"
            : feature == FeatureKind::ReadoutTargetBody
                ? "CelestialBody_Position" : "DockingPort_Position";
        bool ok = add(session.readout_streams, FeatureKind::ReadoutTargetDistance,
                      position, {object_argument(id),
                                 object_argument(session.vessel_reference_frame_id)},
                      operations);
        if (session.readout_target_flight_id != 0) {
            ok = add(session.readout_streams, FeatureKind::ReadoutTargetSpeed,
                     "Flight_get_Speed",
                     {object_argument(session.readout_target_flight_id)},
                     operations) && ok;
        }
        if (!ok) clear_target(session, operations);
        return ok;
    }
    const ReadoutValue kind = readout_value(feature);
    double measurement = 0.0;
    if (kind == ReadoutValue::Count || is_null ||
        !(feature == FeatureKind::ReadoutTargetDistance
              ? krpc::decode_vector_magnitude(value, measurement)
              : krpc::decode_double(value, measurement))) {
        return false;
    }
    if ((kind == ReadoutValue::OrbitalSpeed || kind == ReadoutValue::SurfaceSpeed ||
         kind == ReadoutValue::TargetSpeed || kind == ReadoutValue::MissionTime ||
         kind == ReadoutValue::TargetDistance) && measurement < 0.0) {
        return false;
    }
    return can_set_readout_value(kind, measurement);
}

}  // namespace kcan::features
