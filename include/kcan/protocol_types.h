/*
 * KCAN wire protocol constants, enums, and payload types.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace kcan {

constexpr std::uint32_t kExtendedIdMask = 0x1FFFFFFFUL;
constexpr std::uint8_t kMaxPayloadBytes = 8;
constexpr std::uint16_t kNavballStatusSignalId = 0x0101;
constexpr std::uint16_t kNavballManeuverDeltaVSignalId = 0x0103;
constexpr std::uint16_t kNavballFlightReadoutSignalId = 0x0110;
constexpr std::uint16_t kNavballStageSignalId = 0x0112;
constexpr std::uint16_t kNavballProgradeSignalId = 1;
constexpr std::uint16_t kNavballRetrogradeSignalId = 2;
constexpr std::uint16_t kNavballTargetSignalId = 3;
constexpr std::uint16_t kNavballAntiTargetSignalId = 4;
constexpr std::uint16_t kNavballManeuverSignalId = 5;
constexpr std::size_t kNavballMarkerCount = 5;
constexpr std::uint16_t kNavballMarkerSignalIds[kNavballMarkerCount] = {
    kNavballProgradeSignalId,
    kNavballRetrogradeSignalId,
    kNavballTargetSignalId,
    kNavballAntiTargetSignalId,
    kNavballManeuverSignalId,
};
constexpr std::uint16_t kNavballVesselAttitudeSignalId = 1;
constexpr std::uint16_t kResourceCatalogSignalId = 0;
constexpr std::uint16_t kSceneStatusSignalId = 0x0200;
constexpr std::uint16_t kReadoutFirstSignalId = 0x0201;
constexpr std::uint8_t kResourceNameFragmentBytes = 3;

enum class Priority : std::uint8_t {
    Emergency = 0,
    Control = 4,
    Telemetry = 8,
    Background = 16,
};

enum class MessageType : std::uint8_t {
    Telemetry = 1,
    ButtonEvent = 2,
    EncoderEvent = 3,
    Vector3 = 4,
    Quaternion = 5,
    ResourceCatalog = 7,
    ResourceValue = 8,
    ActionGroupEvent = 9,
    JoystickEvent = 10,
    SnapshotRequest = 11,
};

enum class ButtonState : std::uint8_t {
    Released = 0,
    Pressed = 1,
};

enum class Joystick : std::uint8_t {
    Rotation = 0,
    Translation = 1,
};

enum class VesselControl : std::uint8_t {
    SAS = 0,
    RCS = 1,
    Gear = 2,
    Brakes = 3,
    Lights = 4,
    Abort = 5,
    ReactionWheels = 6,
    EngineGimbals = 7,
    Legs = 8,
    Antennas = 9,
    CargoBays = 10,
    Intakes = 11,
    Parachutes = 12,
    Radiators = 13,
    ResourceHarvestersActive = 14,
    SolarPanels = 15,
};

enum class Scene : std::uint8_t {
    SpaceCenter = 0,
    Flight = 1,
    TrackingStation = 2,
    EditorVAB = 3,
    EditorSPH = 4,
    MissionBuilder = 5,
    AstronautComplex = 6,
    MissionControl = 7,
    ResearchAndDevelopment = 8,
    Administration = 9,
    Unknown = 0xFF,
};

inline const char* scene_name(Scene scene) {
    switch (scene) {
        case Scene::SpaceCenter: return "SPACE CENTER";
        case Scene::Flight: return "FLIGHT";
        case Scene::TrackingStation: return "TRACKING STATION";
        case Scene::EditorVAB: return "VAB";
        case Scene::EditorSPH: return "SPH";
        case Scene::MissionBuilder: return "MISSION BUILDER";
        case Scene::AstronautComplex: return "ASTRONAUT COMPLEX";
        case Scene::MissionControl: return "MISSION CONTROL";
        case Scene::ResearchAndDevelopment: return "R&D";
        case Scene::Administration: return "ADMINISTRATION";
        case Scene::Unknown: return "Unknown";
    }
    return "Unknown";
}

struct Frame {
    std::uint32_t id;
    std::uint8_t length;
    std::uint8_t data[kMaxPayloadBytes];
};

struct Identifier {
    std::uint8_t priority;
    MessageType type;
    std::uint16_t signal_id;
};

enum class ReadoutValue : std::uint8_t {
    GroundAltitude,
    OrbitalSpeed,
    SurfaceSpeed,
    MissionTime,
    Apoapsis,
    Periapsis,
    TargetSpeed,
    ManeuverTime,
    SeaLevelAltitude,
    TargetDistance,
    Count,
};

constexpr std::size_t kReadoutValueCount =
    static_cast<std::size_t>(ReadoutValue::Count);

struct ReadoutTelemetry {
    ReadoutValue value;
    double measurement;
    bool available;
};

struct NavballStatus {
    bool sas_active;
    bool rcs_active;
    bool has_target;
};

enum class NavballStatusField : std::uint8_t {
    Sas,
    Rcs,
    Target,
};

struct NavballFlightReadout {
    std::uint32_t altitude_cm;
    std::int32_t vertical_speed_cm_per_s;
};

struct NavballManeuverDeltaV {
    float delta_v_m_per_s;
};

struct NavballStage {
    std::uint8_t current_stage;
};

struct ButtonEvent {
    std::uint8_t button_id;
    ButtonState state;
    std::uint16_t sequence;
};

struct ActionGroupEvent {
    std::uint16_t group_id;
    ButtonState state;
    std::uint16_t sequence;
};

struct JoystickEvent {
    Joystick joystick;
    float x;
    float y;
    float z;
    std::uint16_t sequence;
};

struct EncoderEvent {
    std::uint8_t encoder_id;
    std::int16_t delta;
    std::uint16_t sequence;
};

struct SceneStatus {
    Scene scene;
};

struct ResourceCatalogBegin {
    std::uint16_t generation;
    std::uint16_t resource_count;
};

struct ResourceNameFragment {
    std::uint16_t generation;
    std::uint16_t resource_id;
    std::uint8_t total_length;
    std::uint8_t offset;
    std::uint8_t length;
    std::uint8_t bytes[kResourceNameFragmentBytes];
};

struct ResourceValue {
    std::uint16_t resource_id;
    float amount;
    float capacity;
};

struct NormalizedVector3 {
    float x;
    float y;
    float z;
};

struct UnitQuaternion {
    float w;
    float x;
    float y;
    float z;
};

enum class SnapshotGroup : std::uint16_t {
    Navball = 2,
    Flight = 3,
    Maneuver = 4,
    Resources = 5,
};

struct SnapshotRequest {
    SnapshotGroup group;
};

}  // namespace kcan
