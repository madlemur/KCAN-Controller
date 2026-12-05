# KCAN Protocol

This document defines the CAN frames exchanged by the KCAN Controller.

All telemetry options are enabled by default so CAN modules can consume the
frames they need from a common controller build. They can be disabled at
firmware build time if extra traffic or processing becomes a concern. With
`KCAN_FEATURE_FLIGHT_TELEMETRY=ON`, altitude, speed, and vertical-speed frames
are emitted; `KCAN_FEATURE_MANEUVER_TELEMETRY=ON` enables stage and maneuver
delta-v frames; `KCAN_FEATURE_RESOURCE_STREAMS=ON` enables resource catalog
and resource value frames; `KCAN_FEATURE_NAVBALL=ON` enables navball status and
direction markers; `KCAN_FEATURE_READOUT=ON` enables the independent
four-row readout telemetry below.
The controller still watches the maneuver-node list when maneuver telemetry is
disabled if navball or readout is enabled, for the Maneuver direction marker
or time-to-node value.

For example, the vessel telemetry frame uses identifier `08010001` and eight
bytes of little-endian payload:

```text
ID:   08010001
Data: 15 CD 5B 07 06 12 0F 00
```

Those bytes encode altitude `123456789 cm` and speed `987654 cm/s`.

The wire-format implementation is in
[`include/kcan/protocol.h`](../include/kcan/protocol.h).

## Physical transport

- CAN 2.0B extended (29-bit) identifiers
- 1 Mbit/s nominal bitrate
- MCP2515 clock: 16 MHz
- Maximum data payload: 8 bytes
- CAN payload fields are little-endian
- Payloads must have the exact length listed for their message type

The controller initializes the MCP2515 in normal mode and transmits and
receives on the external CAN bus.
The 16 MHz MCP2515 clock above is specific to the controller hardware; other
modules may use any CAN controller that meets the bus requirements.

## Extended identifier

The KCAN identifier occupies the 29 protocol bits of a CAN 2.0B extended
identifier:

```text
 28        24 23                16 15                         0
+------------+--------------------+-----------------------------+
| priority 5 | message type 8     | signal ID 16               |
+------------+--------------------+-----------------------------+
```

Constructed as:

```text
identifier = (priority << 24) | (message_type << 16) | signal_id
```

The Linux-style external CAN frame format flag is `0x80000000`; it is transport
metadata and is not part of `Frame.id` in the KCAN implementation.

### Priority values

| Priority | Value | Intended use |
|---|---:|---|
| Emergency | 0 | Highest-priority emergency traffic |
| Control | 4 | Buttons, encoders, action groups, and joysticks |
| Telemetry | 8 | Vessel and navball data |
| Background | 16 | Lowest-priority traffic |

Any priority from 0 through 31 can be represented. Encoder and higher-level
encode helpers currently assign `Control` or `Telemetry`; they do not
automatically use other priority values.

### Message types

| Name | Value | Payload |
|---|---:|---|
| Telemetry | 1 | 8 bytes |
| ButtonEvent | 2 | 3 bytes |
| EncoderEvent | 3 | 4 bytes |
| Vector3 | 4 | 6 bytes |
| Quaternion | 5 | 8 bytes |
| SceneChange | 6 | 1 byte |
| ResourceCatalog | 7 | 5-byte begin or 6–8-byte name fragment |
| ResourceValue | 8 | 8 bytes |
| ActionGroupEvent | 9 | 3 bytes |
| JoystickEvent | 10 | 8 bytes |
| SnapshotRequest | 11 | 0 bytes |

Message-type values 1 through 11 are the complete supported range. Values
outside that range are invalid.

## Integer encoding

Multi-byte integers use little-endian byte order.

| Type | Size |
|---|---:|
| `uint16` | 2 bytes |
| `int16` | 2 bytes |
| `uint32` | 4 bytes |

For example, `uint32_t 0x075BCD15` is transmitted as:

```text
15 CD 5B 07
```

## Telemetry

Telemetry identifies the entire message by both:

- Message type `Telemetry (1)`
- Vessel telemetry signal ID `1`

Identifier:

```text
priority = 8
type     = 1
signal   = 1

08010001
```

Payload, in little-endian order:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 4 | uint32 | Altitude above sea level in centimeters |
| 4 | 4 | uint32 | Surface speed in centimeters per second |

```text
8 bytes:
+-------------------------------+-------------------------------+
| altitude_cm                   | speed_cm_per_s                |
| uint32, little-endian         | uint32, little-endian         |
+-------------------------------+-------------------------------+
```

Example:

```text
altitude_cm    = 123456789
speed_cm_per_s = 987654

ID:   08010001
Data: 15 CD 5B 07 06 12 0F 00
```

While in Flight, vessel telemetry is checked every 250 ms and sent only while
both altitude and speed have been validated within the 2-second freshness
window. The controller re-queries active flight and navball readouts in a
batch once per second because kRPC streams send only changed values. A failed
query invalidates the affected reading; disconnects and vessel or scene
changes clear the cached flight state.
The speed uses a hybrid reference frame with the vessel's position and
orientation and the surface-speed frame's velocity. This remains defined at
zero surface speed and follows the vessel across sphere-of-influence changes.

### Four-row readout telemetry

With `KCAN_FEATURE_READOUT=ON`, the controller sends each value separately
every 250 ms in Flight and in Flight snapshot replies. The priority is 8,
message type is Telemetry (1), and the signal IDs are:

| Signal ID | Value | Unit |
|---|---|---|
| `0201` | Ground altitude (minimum of terrain and sea-level altitude) | m |
| `0202` | Orbital speed | m/s |
| `0203` | Surface speed | m/s |
| `0204` | Mission elapsed time | s |
| `0205` | Apoapsis altitude | m |
| `0206` | Periapsis altitude | m |
| `0207` | Target-relative speed | m/s |
| `0208` | Time to next maneuver node | s |
| `0209` | Sea-level altitude | m |
| `020A` | Target distance | m |

An available value is an eight-byte little-endian IEEE-754 binary64; a
zero-length payload means unavailable. Altitudes and maneuver time may be
negative. Values expire after two seconds without a successful stream update
or the controller's once-per-second validation query. Target and node values
are invalidated when their source disappears or changes. The module also
expires readings after three seconds without CAN updates. Target speed uses
a hybrid frame whose velocity follows the target-speed frame without its
singular rotation.

### Navball edge-readout telemetry

These telemetry frames use the indicated signal IDs and are checked every
250 ms while in Flight. Each value is fresh for 2 seconds after its most recent
kRPC stream update or successful validation query, and the controller stops
sending a signal when its source expires.
The combined navball status is sent only while all of its status fields are
fresh.
The status frame requires `KCAN_FEATURE_NAVBALL=ON`; the flight and maneuver
readout frames follow their respective feature options.

The vessel telemetry frame contains altitude and speed, and the navball flight
readout contains altitude and vertical speed. The controller sends either
combined frame only while both of its values are fresh. Navball status fields
age independently; expired status bits are treated as inactive, and a status
frame is sent while at least one field remains fresh. Direction markers,
maneuver delta-v, and stage are aged independently.

| Signal ID | Length | Payload |
|---:|---:|---|
| `0x0101` | 1 | Status flags: bit 0 SAS active, bit 1 RCS active, bit 2 has target |
| `0x0103` | 4 | IEEE-754 `float32` maneuver delta-v in m/s |
| `0x0110` | 8 | `uint32` altitude in cm followed by signed `int32` vertical speed in cm/s |
| `0x0112` | 1 | Unsigned current stage |

Multi-byte values are little-endian. Unknown status flag bits are reserved and
must be zero. The navball receiver displays `NO CAN` if no CAN frame has been
received for 500 ms; this is a receiver-local timeout, not a protocol field.

## Vector3

Each Vector3 frame is a normalized three-component vector.

Identifier:

```text
priority = 8 (Telemetry)
type     = 4 (Vector3)
signal   = application-defined 16-bit ID
```

Payload:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 2 | int16 | X component |
| 2 | 2 | int16 | Y component |
| 4 | 2 | int16 | Z component |

Before encoding, the three components are normalized to unit length. A vector
with a non-finite component or zero magnitude is invalid and cannot be
encoded. Decoding also verifies that the received component magnitude is finite
and nonzero, then renormalizes the decoded components.

Defined navball signal IDs:

| Signal | ID |
|---|---:|
| Prograde | 1 |
| Retrograde | 2 |
| Target | 3 |
| Anti-target | 4 |
| Maneuver | 5 |

For example, Prograde uses:

```text
ID: 08040001
```

When `KCAN_FEATURE_NAVBALL=ON`, the controller publishes Prograde and
Retrograde from the active vessel's reference frame, Target and Anti-target
from the current target's position in that frame, and Maneuver from the first
maneuver node. Target and Maneuver directions are omitted when their source is
unavailable. Direction markers are transmitted periodically while available
and are included in Navball snapshot replies. This remains enabled when
`KCAN_FEATURE_MANEUVER_TELEMETRY=OFF`; that option disables stage and maneuver
delta-v readouts, not the navball Maneuver marker.

## Quaternion

Each Quaternion frame is a unit quaternion with component order `W, X, Y, Z`.

Identifier:

```text
priority = 8 (Telemetry)
type     = 5 (Quaternion)
signal   = application-defined 16-bit ID
```

Payload:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 2 | int16 | W component |
| 2 | 2 | int16 | X component |
| 4 | 2 | int16 | Y component |
| 6 | 2 | int16 | Z component |

Before encoding, all four components are normalized to unit length. A
quaternion with a non-finite component or zero magnitude is invalid and cannot
be encoded. Decoding also renormalizes the quaternion.

The vessel-attitude quaternion signal ID is `1`; it uses:

```text
ID: 08050001
```

## SNORM16 component format

Vector and quaternion components use signed normalized 16-bit values.
The encoding process:

1. Normalize the complete vector or quaternion.
2. Clamp is not required for valid input because normalization keeps components
   in the range `[-1, 1]`.
3. Multiply by `32767`.
4. Round positive values using `+0.5`; round negative values using `-0.5`.
5. Store the 16-bit result in little-endian order.

Decoding uses:

```text
-32768 -> -1.0
all other int16 values -> int16_value / 32767.0
```

Thus, `0x4000` decodes as `16384 / 32767`, and a positive `32767` decodes as
`1.0`. Because encoding round-trips through an unsigned or signed integer,
small quantization differences are expected.

## Button events

Buttons use control priority:

```text
priority = 4 (Control)
type     = 2 (ButtonEvent)
signal   = button ID (0 through 255)
```

Payload:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 1 | uint8 | State |
| 1 | 2 | uint16 | Sequence |

Button state values:

| Name | Value |
|---|---:|
| Released | 0 |
| Pressed | 1 |

An event state outside its documented range makes the frame invalid. The
sequence is a 16-bit number stored in little-endian order and may wrap. The
controller implements button IDs 0 through 15; IDs 16 through 255 are ignored.
The controller assigns button IDs 0 through 15 to named vessel controls; their
mapping is listed below. Button events are applied only in Flight. For these
controls, Pressed sets the control to `true` and Released sets it to `false`,
except for Parachutes, which is activated on Pressed and ignores Released.

| Button ID | Control |
|---:|---|
| 0 | SAS |
| 1 | RCS |
| 2 | Gear |
| 3 | Brakes |
| 4 | Lights |
| 5 | Abort |
| 6 | Reaction wheels |
| 7 | Engine gimbals |
| 8 | Legs |
| 9 | Antennas |
| 10 | Cargo bays |
| 11 | Intakes |
| 12 | Parachutes (press-only) |
| 13 | Radiators |
| 14 | Resource harvesters active |
| 15 | Solar panels |

Example for SAS (button 0), pressed, sequence 65535:

```text
ID:   04020000
Data: 01 FF FF
```

## Encoder events

Encoders use control priority:

```text
priority = 4 (Control)
type     = 3 (EncoderEvent)
signal   = encoder ID (0 through 255)
```

Payload:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 2 | int16 | Delta |
| 2 | 2 | uint16 | Sequence |

The delta is a signed two-byte little-endian value. It supports the full
`-32768` through `32767` range. The sequence is a little-endian 16-bit value
and may wrap.

Example for encoder 3, delta `-32768`, sequence `0x1234`:

```text
ID:   04030003
Data: 00 80 34 12
```

## Action group events

Action group events use control priority and message type
`ActionGroupEvent (9)`. The signal ID is the action group index, from `0` to
`250`:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 1 | uint8 | State: `0` (Released) or `1` (Pressed) |
| 1 | 2 | uint16 | Sequence |

The controller toggles the action group on Pressed and ignores Released.
Repeated or stale sequence numbers are ignored; the sequence is tracked
independently for each button and action group. The controller probes kRPC group
10 for the active vessel: if that call succeeds, it accepts groups `0`–`250`
(Extended Action Groups is available); otherwise it accepts only stock groups
`0`–`9`. Groups outside the detected range are rejected. Like named vessel
controls, action group events are ignored outside Flight.

Example for action group 250, pressed, sequence 1:

```text
ID:   040900FA
Data: 01 01 00
```

## Joystick events

Joystick samples use control priority and message type `JoystickEvent (10)`.
The signal ID selects one of the two joysticks:

| Signal ID | Joystick |
|---:|---|
| 0 | Rotation |
| 1 | Translation |

Payload:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 2 | int16 | X axis, SNORM16 |
| 2 | 2 | int16 | Y axis, SNORM16 |
| 4 | 2 | int16 | Z axis, SNORM16 |
| 6 | 2 | uint16 | Sequence |

Each axis independently ranges from `-1.0` to `1.0`, encoded using the SNORM16
format described above. The sequence is little-endian, may wrap, and is tracked
independently for each joystick. Rotation maps X/Y/Z to kRPC Pitch/Yaw/Roll;
Translation maps X/Y/Z to Right/Up/Forward.

The joystick input module applies an independent axial deadband to each axis,
then linearly remaps the remaining range to fill `0.0` through `1.0` in
magnitude. For example, with deadband `0.05`, inputs in `[-0.05, 0.05]` become
zero, while `0.525` maps to `0.5`. Its `ROTATION_DEADBAND` and
`TRANSLATION_DEADBAND` CMake options configure each stick's deadband; both
default to `0.05` and must be in `[0, 1)`. The controller forwards the
normalized values it receives without applying another deadband.
If one joystick has not received a sample for `JOYSTICK_TIMEOUT_MS`, its three
kRPC axes are reset to zero; the default timeout is 500 ms. Samples are
coalesced per joystick between CAN reception and kRPC processing, so delayed
processing uses the latest available sample. Joystick events are ignored
outside Flight.

Example for the Rotation joystick, X=`0.5`, Y=`-1.0`, Z=`0`, sequence `1`:

```text
ID:   040A0000
Data: 00 40 01 80 00 00 01 00
```

## Scene changes

Scene changes use control priority:

```text
priority = 4 (Control)
type     = 6 (SceneChange)
signal   = 1
```

The payload is one byte containing the decoded kRPC game scene value (not
the zigzag-encoded kRPC stream value):

| Value | Scene |
|---:|---|
| 0 | SpaceCenter |
| 1 | Flight |
| 2 | TrackingStation |
| 3 | EditorVAB |
| 4 | EditorSPH |
| 5 | MissionBuilder |
| 6 | AstronautComplex |
| 7 | MissionControl |
| 8 | ResearchAndDevelopment |
| 9 | Administration |

For example, entering Flight uses:

```text
ID:   04060001
Data: 01
```

Leaving Flight for the space center uses:

```text
ID:   04060001
Data: 00
```

Values from 10 through 255 are invalid. The controller must not process flight
telemetry or flight controls unless the most recently decoded scene is `Flight`.
Until a valid scene-change frame arrives, the controller should treat flight
activity as inactive.

## Snapshot requests

A module that has just started, or whose data has gone stale, can ask the
controller to send a group of frames again now instead of waiting for the next
periodic transmission. Requests use background priority:

```text
priority = 16 (Background)
type     = 11 (SnapshotRequest)
signal   = snapshot group
length   = 0
```

| Group | Signal | Frames the controller sends again |
|---|---:|---|
| Scene | 1 | SceneChange when known, and ControllerStatus |
| Navball | 2 | Navball status and direction markers, when `KCAN_FEATURE_NAVBALL=ON` |
| Flight | 3 | Altitude, speed and vertical speed |
| Maneuver | 4 | Stage and maneuver delta-v, when maneuver telemetry is enabled |
| Resources | 5 | Resource catalog, names and values |

The reply is broadcast like any other frame; there is no addressing, so other
modules also see it. A request has no payload, so identical requests sent at the
same moment by several modules are identical frames and do not conflict. A
frame with a group outside 1 through 5, or with a payload, is invalid and
ignored. The controller coalesces requests and may rate-limit its replies, and
it sends only values that are currently valid. Modules should back off between
repeated requests.

For a Resources request, the controller replays the current catalog and the
latest amount/capacity pairs that have both been received. If no vessel
catalog is available, it replies with an empty catalog. Periodic flight,
navball, and maneuver telemetry and their snapshot replies omit values that
have not yet been received or have expired.

As a safety net, the controller also replays the Scene and Resources groups
every 30 seconds without being asked, so a module that missed an event-driven
broadcast recovers even if it never sends a request.

## Controller status

The controller sends a status frame periodically so modules can tell a live
controller from a silent one:

```text
priority = 8 (Telemetry)
type     = 1 (Telemetry)
signal   = 0x0200
length   = 1
```

| Bit | Meaning |
|---:|---|
| 0 | Wi-Fi connected |
| 1 | kRPC connected |
| 2 | Scene known |
| 3–7 | Reserved; must be zero |

A frame with a reserved bit set is invalid. Modules should still decide for
themselves how old a frame can be before treating its data as stale: when all
updates for a signal stop, the controller stops sending that signal and does
not send a separate expiry frame. A cleared Scene known bit indicates that
the controller has no current scene; a set bit alone does not identify it.

## Vessel resource catalog

The resource catalog describes the names available on the current vessel.
Names come from kRPC `Vessel.Resources.Names`, so resources added by mods are
included. A new catalog replaces the previous one.

The catalog uses background priority and message type `ResourceCatalog (7)`.
The begin frame uses signal ID `0`:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 1 | uint8 | Frame kind: `0` (begin) |
| 1 | 2 | uint16 | Catalog generation |
| 3 | 2 | uint16 | Number of resource names |

Each name uses one or more fragment frames. The CAN signal ID is the resource
ID, assigned consecutively from `1` in the order returned by kRPC. The payload
is:

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 1 | uint8 | Frame kind: `1` (name fragment) |
| 1 | 2 | uint16 | Catalog generation |
| 3 | 1 | uint8 | Total UTF-8 name length in bytes |
| 4 | 1 | uint8 | Fragment offset in bytes |
| 5 | 1–3 | bytes | Name bytes at this offset |

Fragments for a name must be concatenated by offset. A generation and resource
ID together identify a name in a catalog. Name lengths range from 1 to 255
bytes; resource IDs range from 1 to 65535. The begin frame's count and each
name's total length indicate when the complete catalog has arrived. A begin
frame with count zero clears the catalog. Generation is a 16-bit value and may
wrap.

## Vessel resource values

Each resource value frame uses telemetry priority and message type
`ResourceValue (8)`. Its signal ID is the resource ID from the current catalog.

| Offset | Size | Type | Field |
|---:|---:|---|---|
| 0 | 4 | IEEE-754 float32 | Current amount |
| 4 | 4 | IEEE-754 float32 | Maximum capacity |

Both values are little-endian. Resource amounts and capacities use the units
reported by kRPC, which may vary by resource. Resource value frames do not carry
a catalog generation; consumers should discard prior values when a new begin
frame arrives and associate values only with IDs in the active catalog.

## Decode rules

All decode helpers require:

- The exact payload length for the message type
- A valid 29-bit protocol identifier
- A supported message type
- Message-specific signal-ID and payload constraints

A frame that fails one of these checks is rejected and no decoded output is
updated.

`decode_identifier()` validates the identifier and extracts:

```cpp
struct Identifier {
    uint8_t priority;
    MessageType type;
    uint16_t signal_id;
};
```

An identifier above `0x1FFFFFFF` is invalid.

## C++ usage

Include the protocol header:

```cpp
#include "kcan/protocol.h"
```

Encoding and decoding use a small neutral frame representation:

```cpp
kcan::Frame frame = {};
kcan::Telemetry telemetry = {123456789, 987654};

if (kcan::encode_telemetry(telemetry, frame)) {
    // frame.id and frame.data[] are ready for a CAN driver.
}

kcan::Telemetry decoded = {};
if (kcan::decode_telemetry(frame, decoded)) {
    // Use decoded.altitude_cm and decoded.speed_cm_per_s.
}
```

To send a frame through the MCP2515 controller, set the CAN extended-frame flag
and copy the protocol payload:

```cpp
struct can_frame tx_frame{};
tx_frame.can_id = CAN_EFF_FLAG | frame.id;
tx_frame.can_dlc = frame.length;

for (std::uint8_t i = 0; i < frame.length; ++i) {
    tx_frame.data[i] = frame.data[i];
}
```

Received frames should strip transport flags before decoding:

```cpp
frame.id = rx_frame.can_id & CAN_EFF_MASK;
frame.length = rx_frame.can_dlc;
```

## Reserved and future behavior

- Unknown message types must be ignored or rejected.
- The protocol currently does not define acknowledgements or retransmission.
- Sequence freshness is implementation-specific; the controller rejects
  duplicate or stale button, action-group, and joystick events.
- Signal IDs 0 and 255 are not reserved by the implementation, but applications
  may assign them explicit meanings.
