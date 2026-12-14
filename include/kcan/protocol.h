/*
 * KCAN Controller CAN protocol definitions and codecs.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol_types.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace kcan {

/// Pack priority, message type, and signal ID into a 29-bit CAN identifier.
/// Accepts numeric type values 1 through 11, including the unnamed value 6.
/// On invalid priority or type, returns false without changing id.
inline bool make_identifier(std::uint8_t priority, MessageType type,
                            std::uint16_t signal_id, std::uint32_t& id) {
    const std::uint8_t type_value = static_cast<std::uint8_t>(type);
    if (priority > 31 ||
        type_value < static_cast<std::uint8_t>(MessageType::Telemetry) ||
        type_value >
            static_cast<std::uint8_t>(MessageType::SnapshotRequest)) {
        return false;
    }

    id = (static_cast<std::uint32_t>(priority) << 24) |
         (static_cast<std::uint32_t>(type_value) << 16) | signal_id;
    return true;
}

/// Unpack a 29-bit identifier, accepting numeric type values 1 through 11
/// including the unnamed value 6. Failure leaves identifier unchanged.
inline bool decode_identifier(std::uint32_t id, Identifier& identifier) {
    if (id > kExtendedIdMask) {
        return false;
    }

    const std::uint8_t type = static_cast<std::uint8_t>((id >> 16) & 0xFF);
    if (type < static_cast<std::uint8_t>(MessageType::Telemetry) ||
        type > static_cast<std::uint8_t>(MessageType::SnapshotRequest)) {
        return false;
    }

    identifier.priority = static_cast<std::uint8_t>((id >> 24) & 0x1F);
    identifier.type = static_cast<MessageType>(type);
    identifier.signal_id = static_cast<std::uint16_t>(id & 0xFFFF);
    return true;
}

/// Write an unsigned 16-bit value to two bytes in little-endian order.
/// data must point to at least two writable bytes.
inline void write_u16_le(std::uint16_t value, std::uint8_t* data) {
    data[0] = static_cast<std::uint8_t>(value & 0xFF);
    data[1] = static_cast<std::uint8_t>(value >> 8);
}

/// Read an unsigned little-endian value from at least two accessible bytes.
inline std::uint16_t read_u16_le(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0]) |
           (static_cast<std::uint16_t>(data[1]) << 8);
}

/// Write a signed 16-bit value as two little-endian two's-complement bytes.
/// data must point to at least two writable bytes.
inline void write_i16_le(std::int16_t value, std::uint8_t* data) {
    write_u16_le(static_cast<std::uint16_t>(value), data);
}

/// Read a signed two's-complement value from two little-endian bytes.
inline std::int16_t read_i16_le(const std::uint8_t* data) {
    const std::uint16_t raw = read_u16_le(data);
    return raw <= 0x7FFF
               ? static_cast<std::int16_t>(raw)
               : static_cast<std::int16_t>(
                     -1 - static_cast<std::int16_t>(0xFFFF - raw));
}

/// Write an unsigned 32-bit value to four little-endian bytes.
/// data must point to at least four writable bytes.
inline void write_u32_le(std::uint32_t value, std::uint8_t* data) {
    data[0] = static_cast<std::uint8_t>(value & 0xFF);
    data[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[3] = static_cast<std::uint8_t>(value >> 24);
}

/// Read an unsigned little-endian value from at least four accessible bytes.
inline std::uint32_t read_u32_le(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

/// Write a signed 32-bit value as four little-endian two's-complement bytes.
/// data must point to at least four writable bytes.
inline void write_i32_le(std::int32_t value, std::uint8_t* data) {
    write_u32_le(static_cast<std::uint32_t>(value), data);
}

/// Read a signed two's-complement value from four little-endian bytes.
inline std::int32_t read_i32_le(const std::uint8_t* data) {
    const std::uint32_t raw = read_u32_le(data);
    return raw <= 0x7FFFFFFFUL
               ? static_cast<std::int32_t>(raw)
               : -1 - static_cast<std::int32_t>(~raw);
}

/// Write a float's bit pattern in little-endian order to four bytes.
/// Assumes a four-byte float; the caller must supply a writable buffer.
inline void write_float32_le(float value, std::uint8_t* data) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    write_u32_le(bits, data);
}

/// Read a float bit pattern from four little-endian bytes.
/// Assumes a four-byte float; the caller must supply an accessible buffer.
inline float read_float32_le(const std::uint8_t* data) {
    const std::uint32_t bits = read_u32_le(data);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

/// Normalize count finite components in place using a double-precision norm.
/// Reject an empty, zero, nonfinite, or nonfinite-norm vector without writes.
/// components must point to count accessible and writable floats.
inline bool normalize_components(float* components, std::size_t count) {
    double magnitude_squared = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(static_cast<double>(components[i]))) {
            return false;
        }
        const double component = components[i];
        magnitude_squared += component * component;
    }

    if (!(magnitude_squared > 0.0) ||
        !std::isfinite(magnitude_squared)) {
        return false;
    }

    const double magnitude = std::sqrt(magnitude_squared);
    for (std::size_t i = 0; i < count; ++i) {
        components[i] =
            static_cast<float>(static_cast<double>(components[i]) / magnitude);
    }
    return true;
}

/// Quantize a finite [-1, 1] value to signed normalized 16-bit, rounding
/// halfway values away from zero. Failure leaves encoded unchanged.
inline bool encode_snorm16(float value, std::int16_t& encoded) {
    if (!std::isfinite(static_cast<double>(value)) || value < -1.0f ||
        value > 1.0f) {
        return false;
    }

    const float scaled = value * 32767.0f;
    const long rounded = scaled >= 0.0f
                             ? static_cast<long>(scaled + 0.5f)
                             : static_cast<long>(scaled - 0.5f);
    encoded = static_cast<std::int16_t>(rounded);
    return true;
}

/// Decode signed normalized 16-bit data, mapping both -32768 and -32767 to -1.
inline float decode_snorm16(std::int16_t value) {
    return value == -32768 ? -1.0f
                           : static_cast<float>(value) / 32767.0f;
}

/// Encode a readout as a telemetry frame: zero bytes means unavailable;
/// otherwise the payload is a finite IEEE-754 binary64 in little-endian order.
/// Invalid value IDs or nonfinite available measurements leave frame unchanged.
inline bool encode_readout_telemetry(const ReadoutTelemetry& value,
                                     Frame& frame) {
    static_assert(sizeof(double) == 8 &&
                  std::numeric_limits<double>::is_iec559,
                  "Readout telemetry requires IEEE-754 binary64");
    const auto index = static_cast<std::uint16_t>(value.value);
    if (index >= kReadoutValueCount ||
        (value.available && !std::isfinite(value.measurement))) {
        return false;
    }
    Frame encoded{};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::Telemetry,
                         kReadoutFirstSignalId + index, encoded.id)) {
        return false;
    }
    if (value.available) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value.measurement, sizeof(bits));
        encoded.length = 8;
        for (std::size_t i = 0; i < 8; ++i) {
            encoded.data[i] = static_cast<std::uint8_t>(bits >> (8 * i));
        }
    }
    frame = encoded;
    return true;
}

/// Decode a readout telemetry signal with a zero- or eight-byte payload.
/// A zero-length reading is unavailable with measurement zero. Reject invalid
/// IDs, lengths, and nonfinite available values without changing value.
/// The identifier's priority is not checked.
inline bool decode_readout_telemetry(const Frame& frame,
                                     ReadoutTelemetry& value) {
    Identifier identifier{};
    if (!decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Telemetry ||
        identifier.signal_id < kReadoutFirstSignalId ||
        identifier.signal_id >= kReadoutFirstSignalId + kReadoutValueCount ||
        (frame.length != 0 && frame.length != 8)) {
        return false;
    }
    ReadoutTelemetry decoded{
        static_cast<ReadoutValue>(identifier.signal_id - kReadoutFirstSignalId),
        0.0, frame.length == 8};
    if (decoded.available) {
        std::uint64_t bits = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            bits |= static_cast<std::uint64_t>(frame.data[i]) << (8 * i);
        }
        std::memcpy(&decoded.measurement, &bits, sizeof(bits));
        if (!std::isfinite(decoded.measurement)) return false;
    }
    value = decoded;
    return true;
}

/// Encode SAS, RCS, and target flags in a one-byte telemetry frame.
/// Failure leaves frame unchanged.
inline bool encode_navball_status(const NavballStatus& status, Frame& frame) {
    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::Telemetry, kNavballStatusSignalId,
                         encoded.id)) {
        return false;
    }

    encoded.length = 1;
    encoded.data[0] = static_cast<std::uint8_t>(
        (status.sas_active ? 1U : 0U) |
        (status.rcs_active ? 2U : 0U) |
        (status.has_target ? 4U : 0U));
    frame = encoded;
    return true;
}

/// Decode navball flags, rejecting reserved bits and mismatched frames.
/// Failure leaves status unchanged; priority is not checked.
inline bool decode_navball_status(const Frame& frame,
                                  NavballStatus& status) {
    Identifier identifier = {};
    if (frame.length != 1 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Telemetry ||
        identifier.signal_id != kNavballStatusSignalId ||
        (frame.data[0] & 0xF8U) != 0) {
        return false;
    }

    const NavballStatus decoded = {
        (frame.data[0] & 1U) != 0,
        (frame.data[0] & 2U) != 0,
        (frame.data[0] & 4U) != 0,
    };
    status = decoded;
    return true;
}

/// Encode altitude and vertical speed as two little-endian 32-bit values.
/// Failure leaves frame unchanged.
inline bool encode_navball_flight_readout(
    const NavballFlightReadout& readout, Frame& frame) {
    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::Telemetry,
                         kNavballFlightReadoutSignalId, encoded.id)) {
        return false;
    }

    encoded.length = 8;
    write_u32_le(readout.altitude_cm, encoded.data);
    write_i32_le(readout.vertical_speed_cm_per_s, &encoded.data[4]);
    frame = encoded;
    return true;
}

/// Decode the eight-byte altitude and vertical-speed telemetry payload.
/// Reject mismatched frames without changing readout; priority is not checked.
inline bool decode_navball_flight_readout(
    const Frame& frame, NavballFlightReadout& readout) {
    Identifier identifier = {};
    if (frame.length != 8 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Telemetry ||
        identifier.signal_id != kNavballFlightReadoutSignalId) {
        return false;
    }

    const NavballFlightReadout decoded = {
        read_u32_le(frame.data),
        read_i32_le(&frame.data[4]),
    };
    readout = decoded;
    return true;
}

/// Encode finite, nonnegative maneuver delta-v as a float32 telemetry payload.
/// Failure leaves frame unchanged.
inline bool encode_navball_maneuver_delta_v(
    const NavballManeuverDeltaV& maneuver, Frame& frame) {
    if (!std::isfinite(static_cast<double>(maneuver.delta_v_m_per_s)) ||
        maneuver.delta_v_m_per_s < 0.0f) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(
            static_cast<std::uint8_t>(Priority::Telemetry),
            MessageType::Telemetry, kNavballManeuverDeltaVSignalId,
            encoded.id)) {
        return false;
    }

    encoded.length = 4;
    write_float32_le(maneuver.delta_v_m_per_s, encoded.data);
    frame = encoded;
    return true;
}

/// Decode finite, nonnegative maneuver delta-v from a matching frame.
/// Failure leaves maneuver unchanged; priority is not checked.
inline bool decode_navball_maneuver_delta_v(
    const Frame& frame, NavballManeuverDeltaV& maneuver) {
    Identifier identifier = {};
    if (frame.length != 4 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Telemetry ||
        identifier.signal_id != kNavballManeuverDeltaVSignalId) {
        return false;
    }

    const float delta_v = read_float32_le(frame.data);
    if (!std::isfinite(static_cast<double>(delta_v)) || delta_v < 0.0f) {
        return false;
    }

    const NavballManeuverDeltaV decoded = {delta_v};
    maneuver = decoded;
    return true;
}

/// Encode the stage byte as telemetry; failure leaves frame unchanged.
inline bool encode_navball_stage(const NavballStage& stage, Frame& frame) {
    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::Telemetry, kNavballStageSignalId,
                         encoded.id)) {
        return false;
    }

    encoded.length = 1;
    encoded.data[0] = stage.current_stage;
    frame = encoded;
    return true;
}

/// Decode the stage byte from a matching frame; failure leaves stage unchanged.
/// Priority is not checked.
inline bool decode_navball_stage(const Frame& frame, NavballStage& stage) {
    Identifier identifier = {};
    if (frame.length != 1 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Telemetry ||
        identifier.signal_id != kNavballStageSignalId) {
        return false;
    }

    const NavballStage decoded = {frame.data[0]};
    stage = decoded;
    return true;
}

/// Normalize a nonzero finite vector and encode three signed-normalized
/// 16-bit components with the supplied signal ID. Failure leaves frame unchanged.
inline bool encode_vector3(std::uint16_t signal_id,
                           const NormalizedVector3& vector, Frame& frame) {
    float components[3] = {vector.x, vector.y, vector.z};
    if (!normalize_components(components, 3)) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::Vector3, signal_id, encoded.id)) {
        return false;
    }

    std::int16_t packed[3] = {};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!encode_snorm16(components[i], packed[i])) {
            return false;
        }
        write_i16_le(packed[i], &encoded.data[i * 2]);
    }
    encoded.length = 6;
    frame = encoded;
    return true;
}

/// Decode and renormalize three signed-normalized vector components.
/// Reject mismatched frames or a zero vector without changing either output.
/// Any signal ID and priority are accepted.
inline bool decode_vector3(const Frame& frame, std::uint16_t& signal_id,
                           NormalizedVector3& vector) {
    Identifier identifier = {};
    if (frame.length != 6 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Vector3) {
        return false;
    }

    float components[3] = {
        decode_snorm16(read_i16_le(&frame.data[0])),
        decode_snorm16(read_i16_le(&frame.data[2])),
        decode_snorm16(read_i16_le(&frame.data[4])),
    };
    if (!normalize_components(components, 3)) {
        return false;
    }

    const NormalizedVector3 decoded = {
        components[0], components[1], components[2],
    };
    signal_id = identifier.signal_id;
    vector = decoded;
    return true;
}

/// Normalize a nonzero finite quaternion and encode w, x, y, z as four
/// signed-normalized 16-bit values. Failure leaves frame unchanged.
inline bool encode_quaternion(std::uint16_t signal_id,
                              const UnitQuaternion& quaternion,
                              Frame& frame) {
    float components[4] = {
        quaternion.w, quaternion.x, quaternion.y, quaternion.z,
    };
    if (!normalize_components(components, 4)) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::Quaternion, signal_id, encoded.id)) {
        return false;
    }

    for (std::size_t i = 0; i < 4; ++i) {
        std::int16_t packed = 0;
        if (!encode_snorm16(components[i], packed)) {
            return false;
        }
        write_i16_le(packed, &encoded.data[i * 2]);
    }
    encoded.length = 8;
    frame = encoded;
    return true;
}

/// Decode and renormalize four signed-normalized quaternion components.
/// Reject mismatched frames or a zero quaternion without changing outputs.
/// Any signal ID and priority are accepted.
inline bool decode_quaternion(const Frame& frame, std::uint16_t& signal_id,
                              UnitQuaternion& quaternion) {
    Identifier identifier = {};
    if (frame.length != 8 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Quaternion) {
        return false;
    }

    float components[4] = {
        decode_snorm16(read_i16_le(&frame.data[0])),
        decode_snorm16(read_i16_le(&frame.data[2])),
        decode_snorm16(read_i16_le(&frame.data[4])),
        decode_snorm16(read_i16_le(&frame.data[6])),
    };
    if (!normalize_components(components, 4)) {
        return false;
    }

    const UnitQuaternion decoded = {
        components[0], components[1], components[2], components[3],
    };
    signal_id = identifier.signal_id;
    quaternion = decoded;
    return true;
}

/// Encode a button ID, pressed/released state, and sequence as a control frame.
/// Reject invalid states without changing frame.
inline bool encode_button_event(const ButtonEvent& event, Frame& frame) {
    if (event.state != ButtonState::Released &&
        event.state != ButtonState::Pressed) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Control),
                         MessageType::ButtonEvent, event.button_id,
                         encoded.id)) {
        return false;
    }

    encoded.length = 3;
    encoded.data[0] = static_cast<std::uint8_t>(event.state);
    write_u16_le(event.sequence, &encoded.data[1]);
    frame = encoded;
    return true;
}

/// Decode a button event, validating type, length, ID width, and state.
/// Failure leaves event unchanged; priority is not checked.
inline bool decode_button_event(const Frame& frame, ButtonEvent& event) {
    Identifier identifier = {};
    if (frame.length != 3 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::ButtonEvent ||
        identifier.signal_id > 0xFF ||
        frame.data[0] > static_cast<std::uint8_t>(ButtonState::Pressed)) {
        return false;
    }

    ButtonEvent decoded = {
        static_cast<std::uint8_t>(identifier.signal_id),
        static_cast<ButtonState>(frame.data[0]),
        read_u16_le(&frame.data[1]),
    };
    event = decoded;
    return true;
}

/// Encode an action group 0..250, button state, and sequence as a control frame.
/// Reject invalid group or state without changing frame.
inline bool encode_action_group_event(const ActionGroupEvent& event,
                                     Frame& frame) {
    if (event.group_id > 250 ||
        (event.state != ButtonState::Released &&
         event.state != ButtonState::Pressed)) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Control),
                         MessageType::ActionGroupEvent, event.group_id,
                         encoded.id)) {
        return false;
    }

    encoded.length = 3;
    encoded.data[0] = static_cast<std::uint8_t>(event.state);
    write_u16_le(event.sequence, &encoded.data[1]);
    frame = encoded;
    return true;
}

/// Decode an action-group event, validating type, length, group, and state.
/// Failure leaves event unchanged; priority is not checked.
inline bool decode_action_group_event(const Frame& frame,
                                      ActionGroupEvent& event) {
    Identifier identifier = {};
    if (frame.length != 3 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::ActionGroupEvent ||
        identifier.signal_id > 250 ||
        frame.data[0] > static_cast<std::uint8_t>(ButtonState::Pressed)) {
        return false;
    }

    const ActionGroupEvent decoded = {
        identifier.signal_id,
        static_cast<ButtonState>(frame.data[0]),
        read_u16_le(&frame.data[1]),
    };
    event = decoded;
    return true;
}

/// Encode a joystick ID, three finite [-1, 1] axes, and a sequence.
/// Axes are quantized as signed-normalized 16-bit values. Failure leaves frame
/// unchanged.
inline bool encode_joystick_event(const JoystickEvent& event, Frame& frame) {
    const std::uint8_t joystick = static_cast<std::uint8_t>(event.joystick);
    if (joystick > static_cast<std::uint8_t>(Joystick::Translation)) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Control),
                         MessageType::JoystickEvent, joystick, encoded.id)) {
        return false;
    }

    std::int16_t packed[3] = {};
    if (!encode_snorm16(event.x, packed[0]) ||
        !encode_snorm16(event.y, packed[1]) ||
        !encode_snorm16(event.z, packed[2])) {
        return false;
    }
    encoded.length = 8;
    for (std::size_t i = 0; i < 3; ++i) {
        write_i16_le(packed[i], &encoded.data[i * 2]);
    }
    write_u16_le(event.sequence, &encoded.data[6]);
    frame = encoded;
    return true;
}

/// Decode a joystick event and its signed-normalized axes.
/// Reject invalid type, length, or joystick ID without changing event.
/// Priority is not checked.
inline bool decode_joystick_event(const Frame& frame, JoystickEvent& event) {
    Identifier identifier = {};
    if (frame.length != 8 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::JoystickEvent ||
        identifier.signal_id >
            static_cast<std::uint16_t>(Joystick::Translation)) {
        return false;
    }

    const JoystickEvent decoded = {
        static_cast<Joystick>(identifier.signal_id),
        decode_snorm16(read_i16_le(&frame.data[0])),
        decode_snorm16(read_i16_le(&frame.data[2])),
        decode_snorm16(read_i16_le(&frame.data[4])),
        read_u16_le(&frame.data[6]),
    };
    event = decoded;
    return true;
}

/// Encode an encoder ID, signed delta, and sequence as a control frame.
/// Failure leaves frame unchanged.
inline bool encode_encoder_event(const EncoderEvent& event, Frame& frame) {
    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Control),
                         MessageType::EncoderEvent, event.encoder_id,
                         encoded.id)) {
        return false;
    }

    encoded.length = 4;
    write_i16_le(event.delta, &encoded.data[0]);
    write_u16_le(event.sequence, &encoded.data[2]);
    frame = encoded;
    return true;
}

/// Decode an encoder event, validating type, length, and ID width.
/// Failure leaves event unchanged; priority is not checked.
inline bool decode_encoder_event(const Frame& frame, EncoderEvent& event) {
    Identifier identifier = {};
    if (frame.length != 4 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::EncoderEvent ||
        identifier.signal_id > 0xFF) {
        return false;
    }

    EncoderEvent decoded = {
        static_cast<std::uint8_t>(identifier.signal_id),
        read_i16_le(&frame.data[0]),
        read_u16_le(&frame.data[2]),
    };
    event = decoded;
    return true;
}

/// Encode a known scene or Unknown in a one-byte telemetry frame.
/// Reject other scene values without changing frame.
inline bool encode_scene_status(const SceneStatus& status, Frame& frame) {
    const std::uint8_t scene = static_cast<std::uint8_t>(status.scene);
    if (scene > static_cast<std::uint8_t>(Scene::Administration) &&
        status.scene != Scene::Unknown) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::Telemetry, kSceneStatusSignalId,
                         encoded.id)) {
        return false;
    }

    encoded.length = 1;
    encoded.data[0] = scene;
    frame = encoded;
    return true;
}

/// Decode a known scene or Unknown from a matching telemetry frame.
/// Failure leaves status unchanged; priority is not checked.
inline bool decode_scene_status(const Frame& frame, SceneStatus& status) {
    Identifier identifier = {};
    if (frame.length != 1 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::Telemetry ||
        identifier.signal_id != kSceneStatusSignalId ||
        (frame.data[0] > static_cast<std::uint8_t>(Scene::Administration) &&
         frame.data[0] != static_cast<std::uint8_t>(Scene::Unknown))) {
        return false;
    }

    SceneStatus decoded = {
        static_cast<Scene>(frame.data[0]),
    };
    status = decoded;
    return true;
}

/// Encode a catalog generation and resource count as a background begin frame.
/// Failure leaves frame unchanged.
inline bool encode_resource_catalog_begin(
    const ResourceCatalogBegin& begin, Frame& frame) {
    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Background),
                         MessageType::ResourceCatalog,
                         kResourceCatalogSignalId, encoded.id)) {
        return false;
    }

    encoded.length = 5;
    encoded.data[0] = 0;
    write_u16_le(begin.generation, &encoded.data[1]);
    write_u16_le(begin.resource_count, &encoded.data[3]);
    frame = encoded;
    return true;
}

/// Decode a catalog begin frame, checking its type, ID, length, and tag.
/// Failure leaves begin unchanged; priority is not checked.
inline bool decode_resource_catalog_begin(
    const Frame& frame, ResourceCatalogBegin& begin) {
    Identifier identifier = {};
    if (frame.length != 5 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::ResourceCatalog ||
        identifier.signal_id != kResourceCatalogSignalId ||
        frame.data[0] != 0) {
        return false;
    }

    const ResourceCatalogBegin decoded = {
        read_u16_le(&frame.data[1]),
        read_u16_le(&frame.data[3]),
    };
    begin = decoded;
    return true;
}

/// Encode one to three bytes of a resource name with generation and offsets.
/// Reject zero IDs, empty or out-of-range fragments without changing frame;
/// name bytes are not validated as text.
inline bool encode_resource_name_fragment(
    const ResourceNameFragment& fragment, Frame& frame) {
    if (fragment.resource_id == 0 || fragment.total_length == 0 ||
        fragment.length == 0 ||
        fragment.length > kResourceNameFragmentBytes ||
        fragment.offset >= fragment.total_length ||
        static_cast<unsigned>(fragment.offset) + fragment.length >
            fragment.total_length) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Background),
                         MessageType::ResourceCatalog,
                         fragment.resource_id, encoded.id)) {
        return false;
    }

    encoded.length = static_cast<std::uint8_t>(5 + fragment.length);
    encoded.data[0] = 1;
    write_u16_le(fragment.generation, &encoded.data[1]);
    encoded.data[3] = fragment.total_length;
    encoded.data[4] = fragment.offset;
    for (std::uint8_t i = 0; i < fragment.length; ++i) {
        encoded.data[5 + i] = fragment.bytes[i];
    }
    frame = encoded;
    return true;
}

/// Decode a resource name fragment and validate its ID, tag, and bounds.
/// Failure leaves fragment unchanged; priority and text encoding are not checked.
inline bool decode_resource_name_fragment(
    const Frame& frame, ResourceNameFragment& fragment) {
    Identifier identifier = {};
    if (frame.length < 6 || frame.length > 8 ||
        !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::ResourceCatalog ||
        identifier.signal_id == 0 || frame.data[0] != 1) {
        return false;
    }

    const std::uint8_t length = static_cast<std::uint8_t>(frame.length - 5);
    const std::uint8_t total_length = frame.data[3];
    const std::uint8_t offset = frame.data[4];
    if (total_length == 0 || offset >= total_length ||
        static_cast<unsigned>(offset) + length > total_length) {
        return false;
    }

    ResourceNameFragment decoded = {};
    decoded.generation = read_u16_le(&frame.data[1]);
    decoded.resource_id = identifier.signal_id;
    decoded.total_length = total_length;
    decoded.offset = offset;
    decoded.length = length;
    for (std::uint8_t i = 0; i < length; ++i) {
        decoded.bytes[i] = frame.data[5 + i];
    }
    fragment = decoded;
    return true;
}

/// Encode finite resource amount and capacity as float32 values for a nonzero ID.
/// Negative values are accepted; failure leaves frame unchanged.
inline bool encode_resource_value(const ResourceValue& value, Frame& frame) {
    if (value.resource_id == 0 ||
        !std::isfinite(static_cast<double>(value.amount)) ||
        !std::isfinite(static_cast<double>(value.capacity))) {
        return false;
    }

    Frame encoded = {};
    if (!make_identifier(static_cast<std::uint8_t>(Priority::Telemetry),
                         MessageType::ResourceValue, value.resource_id,
                         encoded.id)) {
        return false;
    }

    encoded.length = 8;
    write_float32_le(value.amount, &encoded.data[0]);
    write_float32_le(value.capacity, &encoded.data[4]);
    frame = encoded;
    return true;
}

/// Decode finite resource amount and capacity for a nonzero ID.
/// Negative values are accepted; failure leaves value unchanged.
/// Priority is not checked.
inline bool decode_resource_value(const Frame& frame, ResourceValue& value) {
    Identifier identifier = {};
    if (frame.length != 8 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::ResourceValue ||
        identifier.signal_id == 0) {
        return false;
    }

    const float amount = read_float32_le(&frame.data[0]);
    const float capacity = read_float32_le(&frame.data[4]);
    if (!std::isfinite(static_cast<double>(amount)) ||
        !std::isfinite(static_cast<double>(capacity))) {
        return false;
    }

    const ResourceValue decoded = {
        identifier.signal_id,
        amount,
        capacity,
    };
    value = decoded;
    return true;
}

/// Return whether scene is exactly Flight.
inline bool is_flight_scene(Scene scene) {
    return scene == Scene::Flight;
}

/// Return whether a numeric group is in the supported Navball..Resources range.
inline bool is_valid_snapshot_group(std::uint16_t value) {
    return value >= static_cast<std::uint16_t>(SnapshotGroup::Navball) &&
           value <= static_cast<std::uint16_t>(SnapshotGroup::Resources);
}

/// Encode a valid snapshot group as a background frame with no payload.
/// Identical simultaneous requests have identical frames. Failure leaves frame
/// unchanged.
inline bool encode_snapshot_request(const SnapshotRequest& request,
                                    Frame& frame) {
    const std::uint16_t group = static_cast<std::uint16_t>(request.group);
    Frame encoded = {};
    if (!is_valid_snapshot_group(group) ||
        !make_identifier(static_cast<std::uint8_t>(Priority::Background),
                         MessageType::SnapshotRequest, group, encoded.id)) {
        return false;
    }
    encoded.length = 0;
    frame = encoded;
    return true;
}

/// Decode a supported group from a zero-length snapshot request.
/// Failure leaves request unchanged; priority is not checked.
inline bool decode_snapshot_request(const Frame& frame,
                                    SnapshotRequest& request) {
    Identifier identifier = {};
    if (frame.length != 0 || !decode_identifier(frame.id, identifier) ||
        identifier.type != MessageType::SnapshotRequest ||
        !is_valid_snapshot_group(identifier.signal_id)) {
        return false;
    }
    request.group = static_cast<SnapshotGroup>(identifier.signal_id);
    return true;
}

}  // namespace kcan
