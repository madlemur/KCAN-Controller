# KCAN Module Contract

This contract is for independent display and input modules connected to the
KCAN Controller. Modules may use any MCU architecture; they interoperate by
implementing the CAN wire protocol, not by sharing the controller's firmware,
SDK, or CAN-driver implementation.

The complete frame layouts and field encodings are in
[`can-protocol.md`](can-protocol.md). That document is authoritative if this
overview and a frame definition differ.

## Bus and hardware requirements

- Use classic CAN 2.0B with 29-bit extended identifiers at 1 Mbit/s.
- Support payloads of up to 8 bytes. CAN FD is not part of this protocol.
- Connect through a compatible CAN controller and physical-layer transceiver.
  An MCU without integrated CAN needs an external CAN controller.
- Use a suitable CAN bus topology with termination at the two physical ends
  only. A 120-ohm termination is typical; do not add another termination at
  every module.
- CAN does not specify module power or a connector pinout. Power each module
  according to its board design; do not assume power is supplied over CAN.
  Agree on connector, supply, and ground/reference wiring for a particular
  installation before building hardware.
- The controller's MCP2515 and its 16 MHz clock are implementation details,
  not requirements for other nodes.

## Firmware boundary

A module's board-specific firmware should translate between its hardware
(display, buttons, encoder, joystick, and so on) and KCAN protocol frames.
Keep the protocol handling independent of the selected MCU and CAN driver:

1. Receive CAN frames and pass only extended frames with valid KCAN identifiers
   and exact message-specific payload lengths to the protocol decoder.
2. Consume only the message types and signal IDs the module needs. Ignore
   unknown or malformed frames; do not reinterpret unsupported message types.
3. Encode module input as the appropriate KCAN event and transmit it on the
   bus. Use the specified priorities, payload layouts, byte order, and sequence
   fields. Apply hardware-specific input calibration, such as joystick
   deadbands, in the producing module before encoding its event.
4. Keep CAN servicing responsive. Avoid blocking bus processing for display
   updates, input debounce, or other slow hardware operations.

The repository's `include/kcan/protocol.h` is a reference C++ implementation
of the wire format, not a requirement to use C++ or a particular MCU SDK. Other
implementations can follow the language-neutral layouts in
[`can-protocol.md`](can-protocol.md).

The [navball module](../modules/navball/README.md) demonstrates this boundary
with an abstract display interface and a separate ESP-IDF hardware target.
The [joystick module](../modules/joystick/README.md) provides a hardware-
independent input core; its deadband settings are owned by the module.

## Message roles

These are the protocol's typical message directions:

| Message type | Typical direction | Module use |
|---|---|---|
| Telemetry | Controller to modules | Vessel altitude and speed |
| Vector3 | Controller to modules | Navball direction vectors |
| Quaternion | Controller to modules | Vessel attitude |
| SceneChange | Controller to modules | Detect whether flight data/controls are active |
| ResourceCatalog | Controller to modules | Discover resource IDs and names |
| ResourceValue | Controller to modules | Display current amount and capacity |
| ButtonEvent | Modules to controller | Send a button press or release |
| EncoderEvent | Modules to controller | Send a signed encoder delta |
| ActionGroupEvent | Modules to controller | Send an action-group press or release |
| JoystickEvent | Modules to controller | Send rotation or translation axes |
| SnapshotRequest | Modules to controller | Ask for a group of frames to be sent again now |
| ControllerStatus (a Telemetry signal) | Controller to modules | Optional: whether Wi-Fi and kRPC are up. Modules need not use it |

This table describes the wire protocol, not a promise that every message is
currently handled by the controller firmware. The current controller publishes
telemetry, navball status/readouts, maneuver delta-v, stage, scene changes,
and resource catalog/value frames. It accepts button, action-group, and joystick
events. The protocol codecs for `Vector3`, `Quaternion`, and `EncoderEvent`
exist, but the controller does not currently route those messages.

Modules should not assume that a message is available merely because its type
is defined; for example, flight data is relevant only while the scene is
`Flight`. Follow each message's decode rules and semantics in the protocol
document.

## Signal ID coordination

The 29-bit identifier contains priority, message type, and signal ID; it has no
source-node address. Signal IDs therefore identify logical signals, not
physical modules. Follow the IDs already defined for vessel telemetry,
navball data, scene changes, resources, and controls. When assigning
application-defined IDs, coordinate them across the entire bus for that
message type. Two independent producers must not transmit different payloads
with the same identifier: CAN arbitration cannot distinguish them by source.

Sequence numbers are 16-bit and may wrap. Input producers should increment the
sequence for each event/sample and follow the freshness behavior in the
protocol. In particular, button producers should send a release after a press;
the controller does not define a general input heartbeat or acknowledgement.
The controller's joystick timeout is documented in
[`can-protocol.md`](can-protocol.md).

## Staleness and recovery

Each module is self-contained: it reports only its own status and connection
problems. It decides how old a signal may be before it raises its own warning or
alarm; the controller only publishes nominal transmission rates. Judge two
things separately: whether any frame, decoded or not, has been seen on the bus
(a bus fault), and whether each signal the module uses is fresh (missing
data). Do not warn about the controller's Wi-Fi or kRPC state; the controller
shows that on its own status display, and ControllerStatus exists for that
display and for modules that choose to use it. A module that starts, or whose
data is stale, may send a SnapshotRequest for the groups it needs, and should
back off between repeats. The reply is broadcast to every module.

## Not yet standardized

The protocol does not currently define a module address, discovery or
configuration exchange, acknowledgement/retry service, connector, module
power rail, or assigned ranges for application-specific signal IDs. Designs
that need those features must coordinate them separately rather than assume
they are provided by the current controller.
