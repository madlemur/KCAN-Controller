# AI maintainer notes

These notes record verified implementation details and useful investigation
context; source code remains authoritative. They are not a complete inventory
of the repository.

## kRPC framing and transport

- `MessageFramer` retains partial varint prefixes and payloads, queues complete
  payloads in order, and compacts consumed input. It has no frame-size limit or
  recovery for a malformed prefix, so an invalid prefix can block later frames
  and buffered input can grow. See `include/krpc/message_framer.h` and
  `krpc_message_framer.cpp`.
- `Transport::connect` clears buffered input before attempting a connection;
  it does not reset traffic counters. `close` does not itself clear queued
  messages. Receive operations and callbacks use the supplied lock; traffic
  counters are atomic and count framed bytes. See `krpc_transport.cpp`.
- The lwIP backend accepts numeric IPv4 addresses, aborts on close, and rejects
  a send larger than `u16_t`. A failed `tcp_output` follows a successful
  `tcp_write`, so a false send result does not necessarily mean nothing was
  queued. See `krpc_lwip_tcp_backend.cpp`.
- `FieldReader` keeps a failure flag and returns views into its input buffer.
  Failed varint or length reads can advance the cursor. See
  `include/krpc/wire.h`.
- Relevant host checks: `kcan_transport_framing_test`,
  `kcan_transport_backend_test`, and `kcan_byte_stream_test`. These use fakes
  and do not establish lwIP hardware behavior.

## kRPC client and session

- `RpcClient` permits one pending tracked invocation. Each poll consumes at
  most one message, queues up to 64 stream updates (dropping the oldest on
  overflow), and reports errors from unmatched responses. `send_calls` is
  fire-and-forget and consumes an ID even if sending fails. `reset` clears
  queued state but leaves the poll callback installed.
  See `include/krpc/client.h` and `krpc_client.cpp`.
- The connection handshake handles the first incoming message as its response;
  it accepts a missing status as the protobuf default zero, but requires the
  requested protocol version. The session state machine enters a fixed
  five-second backoff on failures and invalid transitions. See
  `krpc_connection_handshake.cpp` and `session/krpc_session.cpp`.
- Message parsers have different output-on-failure behavior: some use temporary
  values, while others clear or partially update outputs. `parse_rpc_result`
  returns the first procedure result without validating later ones. Check
  `include/krpc/messages.h` before relying on failure or batch behavior.
- Relevant host checks: `kcan_byte_stream_test`, `kcan_krpc_session_test`, and
  `kcan_protocol_test`. They use fake streams or synthetic messages, not a live
  kRPC server.

## Stream lifecycle and updates

- `StreamRegistry` is local bookkeeping, not a guarantee of server cleanup:
  removal and rollback erase bindings even when an RPC fails. A failed
  `remove_feature` stops at that binding; `remove_all` continues. Failed
  rate setup attempts to remove the newly created stream.
- `KrpcStreamOperations::add_stream` cannot remove a server stream when the
  returned ID is malformed. The update processor treats a missing or unreadable
  outer stream-update field as a no-op, and can invalidate individual features
  while continuing. See `app/krpc_stream_operations.cpp` and
  `session/stream_update_processor.cpp`.
- `VesselSession::reset_vessel` clears local vessel state without removing
  server streams; `remove_vessel_streams` requests removals first and resets
  even on failure. `has_vessel_streams` checks the flight setup flag and
  resource catalog streams, not all registries. See `include/session/vessel_session.h`.
- Relevant host checks: `kcan_stream_operations_test`,
  `kcan_navball_status_feature_test`, and `kcan_protocol_test`.

## Vessel configuration and resources

- Vessel setup runs flight first as the only required step; readout, control,
  maneuver, navball, and resources are optional. A failed required setup can
  still leave side effects; surface hybrid frame removal is attempted and
  logged on the relevant failure paths. See `session/vessel_stream_configurator.cpp`.
- Publishing an empty resource catalog advances the generation but does not
  clear local catalog state. Resource stream setup rolls back newly added
  bindings on failure, but removal itself can fail. The update handler ignores
  CAN publication failure. See `features/resource_stream.cpp`.
- Pico scene publication returns true for valid scenes even when its CAN
  enqueue times out. Vessel teardown resets local state, attempts to remove
  saved hybrid frames, and publishes an empty catalog; failures are logged.
  See `app/pico_stream_update_hooks.cpp`.
- Resource catalog publishing validates names before enqueueing, but an
  enqueue timeout can leave a partially enqueued catalog or snapshot.
  Complete readings only are included in snapshots. The publisher's private
  `enqueue_begin` and `enqueue_name` are declared but not defined or used.
  See `app/resource_catalog_publisher.cpp` and `include/app/can_publish.h`.
- Relevant host checks: `kcan_vessel_stream_configurator_test`,
  `kcan_resource_catalog_publisher_test`, and `kcan_navball_status_feature_test`;
  these use fakes rather than a live server or CAN hardware.

## Flight, maneuver, navball, and readout features

- Flight altitude setup is required, but vertical-speed setup is optional.
  Altitude handling is gated by active flight while vertical-speed handling is
  not; invalid legacy altitude ranges clear the CAN flight value without
  discarding the readout value. See `features/flight_telemetry.cpp`.
- Maneuver node changes clear old values and replace dependent streams;
  failures to remove or add individual streams are logged but node handling
  still succeeds. Node decoding and handling differ on null: handling treats
  it as an empty list. See `features/maneuver.cpp`.
- Navball status setup attempts rollback after a stream failure but does not
  report rollback failure. Direction and readout setup instead retain
  successful streams on failure. Target direction and anti-target direction
  are published separately, so only one can succeed.
- Relevant host checks: `kcan_telemetry_feature_test`,
  `kcan_navball_status_feature_test`, and
  `kcan_vessel_stream_configurator_test`.

## Control bridge and input handling

- Each button, action group, and joystick has a 16-bit sequence tracker. The
  first value is accepted; subsequent values must be 1..32767 steps ahead
  modulo 65536. Accepted sequences are consumed before RPC sending, including
  on send failure and for filtered release events.
- Action groups toggle on press; parachute releases are ignored. Joystick
  activity is recorded only on successful sends. A failed stale-axis clear
  retains active state and restarts the timeout before retrying. These paths
  require a Flight scene and nonzero control object.
- The hardware-independent joystick module applies configurable axial deadbands
  and increments separate rotation/translation sequence numbers only after
  encoding succeeds. It produces frames but does not send them. See
  `modules/joystick/joystick_module.cpp`.
- `CanEventHub` keeps a bounded FIFO for button/action events and one
  overwriting mailbox per joystick. Input publication requires Flight;
  leaving Flight clears pending controls, but not the coalesced resource
  snapshot request. Joystick consumption favors the first pending slot.
- Host checks: `kcan_control_bridge_test`, `kcan_joystick_test`,
  `kcan_concurrency_test`, and `kcan_protocol_test`; they do not exercise a
  live kRPC server or joystick hardware.

## CAN state and telemetry scheduling

- `FlightState` copies state under a short spinlock and evaluates freshness
  afterward. Values expire at the timeout boundary; aggregate navball status
  requires all three fields. Unavailable readout snapshots can retain an old
  measurement, so consumers must honor the availability flag. Marker vectors
  are normalized and quantized through the CAN wire format on write.
- Periodic and snapshot replies share the signal table. Periodic rows advance
  their timers even when encoding skips or fails; emitter results are not
  inspected. Unavailable readouts are emitted as unavailable, while other
  missing periodic values are skipped. See `include/can/periodic_signals.h`.
- Snapshot requests coalesce with a 50 ms settle time and 250 ms reply gap;
  resource rebroadcasts are queued every 30 seconds without resetting the
  settle timer. Initial timer values are zero. See `include/can/snapshot_schedule.h`.
- Receiver-side `SignalFreshness` and `RequestBackoff` do not validate their
  configured limits. Backoff caps using integer `max_ms / 2`, which can reach
  an odd maximum before an exact doubling would. See `include/kcan/freshness.h`.
- Host checks: `kcan_periodic_signals_test`, `kcan_snapshot_protocol_test`,
  `kcan_concurrency_test`, `kcan_protocol_test`, and `kcan_freshness_test`.
  The concurrency test stresses host threads and checks observed snapshots;
  it does not prove correctness for all schedules or Pico hardware.
- No additional skill was used for the concurrency-test documentation pass;
  worker behavior was checked against `tests/can_concurrency_test.cpp`.

## Pico CAN, Wi-Fi, and status display

- The CAN transmit API only queues messages; successful enqueueing does not
  guarantee successful encoding or bus transmission. MCP2515 send failures
  are rate-limited in logs and frames are dropped; initialization and
  periodic encoding failures halt the CAN core. See `can_controller.cpp`.
- Disconnecting either network link clears flight/scene state and attempts an
  empty catalog enqueue without checking its result. Scene changes queued
  while disconnected are discarded by the CAN core.
- Wi-Fi reconnection blocks and retries indefinitely. The OLED performs a
  complete I2C redraw on each update and disables rendering after a reported
  I2C error. See `app/wifi_link.cpp` and `status_display.cpp`.
- These Pico hardware integrations are not covered by the host-only tests;
  use `docs/hardware-smoke-checklist.md` for on-device verification.

## Pico kRPC task

- The connected session services joystick and control events even while a
  synchronous RPC is waiting; control calls are sent without awaiting a
  response. Incoming stream updates queued during RPCs are processed before
  applying a telemetry refresh response.
- kRPC tuple values use repeated protobuf field 1, including vessel rotation
  `(x, y, z, w)`. Invalid stream values log the feature name, stream ID, null
  flag, length and first bytes; synchronous RPC failures log elapsed time and
  link closure.
- The CAN heartbeat retries failed submissions every 50 ms; transmit and
  receive queue drains are bounded per pass so they cannot starve it. The
  MCP2515 reserves TXB2 for the heartbeat; ordinary frames use TXB0 and TXB1.
- Maneuver-node availability is optional: the node list is polled even after
  its stream ends, and an expected `Maneuver node editing is not available`
  error is logged once until the feature recovers.
- A refresh response that reaches the flight-state freshness timeout, or
  becomes stale while processing queued updates, causes reconnection. Stream
  processing failures also cause reconnection. See `krpc_stream.cpp`.
- Session stream setup does not explicitly remove the scene stream when the
  subsequent active-vessel subscription fails; the connection is closed
  afterward. The outer loop recreates vessel state on each connection.
- The observed active vessel is cached independently of configured flight
  state, but IDs from known non-Flight scenes are discarded. Flight entry and
  failed setup request a fresh direct active-vessel lookup before configuration;
  a failed active-vessel stream is replaced, and a five-second direct
  scene/active-vessel check reconciles missed updates. The scene check is also
  the link watchdog. See `session/stream_update_processor.cpp`.
- This Pico-specific loop is not exercised end-to-end by host tests; the
  firmware build and hardware smoke checklist provide complementary validation.

## Navball module core

- The module accepts status and marker data only after a Flight scene; scene
  changes and Unknown reset cached flight data, while repeated Flight
  heartbeats preserve it. `uses_identifier` filters identifiers but does not
  validate payloads. See `modules/navball/navball_module.cpp`.
- Timing is opt-in via `tick`; once enabled, seen values remain usable until
  the three-second alarm boundary. A stale CAN link takes precedence over
  missing data. Snapshot requests are decided by the caller, not sent by the
  module; `needs_snapshot` does not itself check CAN-link state.
- The sphere and grid are static: quaternion orientation is not applied.
  The demo feed ignores `on_frame` results and may partially update the
  module before an encoding failure. See `modules/navball/demo_feed.cpp`.
- `Rgb565Canvas` borrows its pixel buffer and does not validate attachment
  dimensions or buffer lifetime. Drawing clips individual pixels; ellipse
  outlines use two-degree samples and may have gaps at larger radii.
- Host checks: `kcan_navball_test`, `kcan_navball_golden_test`, and
  `kcan_navball_canvas_test`. Hardware panel and CAN behavior require an
  on-device smoke check.

## ESP32 TWAI transport

- `TwaiTransport` configures a 1 Mbit/s node, a 64-entry receive queue, and
  five transmit slots. It has no shutdown or destructor cleanup; its lifetime
  must cover the node and callbacks. Startup cleanup failures can leave the
  object unable to restart. See `modules/esp32/twai_transport.cpp`.
- Receive callbacks enqueue invalid frame formats marked invalid, while driver
  receive failures and queue drops contribute to `missed_frames`. Transmit
  copies payloads into persistent slots; successful submission does not prove
  delivery, and slot exhaustion can time out. Bus-off recovery is requested
  once until a non-bus-off state callback or a failed recovery request.
- `report_errors` logs cumulative counts only when they change; its reporting
  watermark assumes a single calling task. The host check
  `kcan_twai_transport_test` uses immediate fake queues and fake driver
  callbacks, not real interrupts, timing, arbitration, or ESP32 hardware.
- No additional skill was used for this C++ documentation pass; contracts
  were checked against the transport implementation and host fakes.

## Status module and monochrome display

- The receive-only status module treats decoded scene-status frames as both
  scene updates and controller heartbeats. An Unknown scene clears scene
  availability, but an expired heartbeat leaves the last scene in place.
  All passed and explicitly ignored frames count toward a rate averaged over
  the last completed window; tick timing determines its duration.
- `MonoCanvas` borrows an unvalidated SSD1306-layout buffer; text draws only
  foreground pixels, folding lowercase and treating unknown glyphs as spaces.
  The status layout expects 128x64 and clips overflow; it caps the displayed
  missed count at 9999 without modifying the snapshot. Heartbeat age is omitted
  above 99.9 seconds. See `modules/status/status_screen.cpp`.
- Host checks: `kcan_status_test` and `kcan_status_screen_test`. They do not
  exercise the physical OLED or CAN hardware. No additional skill was used;
  documentation was checked against the module, font, and test implementations.

## ESP32 status hardware adapter

- The receive task and UI loop serialize access to `StatusModule` with a
  mutex. A failed TWAI status query returns default bus counters and skips
  recovery and error reporting for that iteration. Receive-task creation is
  not checked. See `modules/status/esp32/main/app_main.cpp`.
- SSD1306 initialization allocates an I2C bus and device without a cleanup
  path, including on partial failure. Each refresh sends all eight pages;
  an I2C error can leave a partial image, is logged, and is retried at the
  next UI iteration. Hardware behavior remains unverified on devices.
- No additional skill was used for this C++ pass; notes were checked against
  the adapter and SSD1306 driver.

## ESP32 navball hardware adapter

- The receive task updates local CAN activity for every dequeued frame,
  including invalid or unrelated frames; only valid, matching identifiers
  enter the bounded navball queue. Queue overflow is logged and drops frames.
  Link status polling attempts bus-off recovery. Snapshot backoff advances
  even when request submission fails, and runs before queued frames are drained.
- `LcdDisplay` allocates its framebuffer in PSRAM and flushes through an
  internal DMA buffer in 16-row chunks. Transfer submission errors abort and
  the completion wait is indefinite; a refresh can be partial. Initialization
  has no resource cleanup or shutdown path. See
  `modules/navball/esp32/main/lcd_display.cpp`.
- Demo and live modes compile different paths; the existing configuration
  selects demo mode. Hardware behavior is unverified. No additional skill
  was used; documentation was checked against the ESP32 adapter and driver.

## Four-row readout core

- Direct `update` accepts measurements independently of scene state and leaves
  an earlier reading intact on rejection. `on_frame` accepts telemetry only
  in a known Flight scene and invalidates a decoded reading that fails
  validation. Unknown or changed scenes clear readings, but repeated known
  scene frames do not. Values expire at three seconds; duplicate row
  selections share a measurement.
- Formatting scales to metric units and reduces decimal precision to fit
  eight digit positions; overflow retains the selected unit. The MAX7219
  encoder blanks unavailable rows and renders overflow as minus signs.
  Digit and legend encoders may partially modify output before rejecting a
  glyph; the legend retry helper makes at most three attempts.
- The ESP32 proof of concept does not yet display units or implement rotary
  controls, and has not been verified on physical devices; see
  `modules/readout/README.md`. Host check: `kcan_readout_test`. No additional
  skill was used; documentation was checked against implementation and tests.

## ESP32 readout hardware adapter

- The MAX7219 is write-only: SPI success does not establish that a display is
  connected. Numeric update errors are logged and the loop continues. Legend
  initialization is retried up to three times; exhausted retries stop the
  readout, attempting to blank numeric rows after a later legend update error.
- Live mode processes at most one received CAN frame per loop iteration and
  aborts on CAN status or recovery failure. Demo mode skips CAN. The display
  setup paths have no SPI or I2C resource cleanup. Only the first row's label
  is sent to the legend. See `modules/readout/esp32/main/app_main.cpp`.
- Demo and live modes compile different paths; the existing configuration
  selects demo mode. Hardware behavior is unverified. No additional skill was
  used; documentation was checked against the application and readout core.

## CAN protocol codecs

- Identifier packing and decoding validate the numeric type range 1..11,
  not membership in the named enum; unnamed type 6 is accepted. Readout
  decoding checks message type, signal ID, payload length, and finiteness,
  but not priority. An empty payload denotes an unavailable reading.
- Endian helpers require caller-provided buffers of the appropriate size.
  The float helpers assume a four-byte float; readout encoding explicitly
  requires IEEE-754 binary64. Normalization rejects invalid inputs before
  modifying components. See `include/kcan/protocol.h`.
- Encoders use temporary frames and decoders validate before committing their
  outputs, so failed conversions leave outputs unchanged. Decoders check type,
  length, and relevant signal IDs but do not enforce priority. Vectors and
  quaternions are normalized before encoding and after quantized decoding;
  zero vectors are rejected. Resource-name fragments validate bounds, not
  text encoding; finite negative resource amounts and capacities are accepted.
- Host checks: `kcan_protocol_test`, `kcan_readout_test`,
  `kcan_snapshot_protocol_test`, and `kcan_navball_test`. No additional
  skill was used; documentation was checked against the codec implementations.

Documentation choices: C++ API comments use Doxygen `///` and live on
declarations where available; implementation-only helpers are documented at
their definitions. Notes are limited to observed behavior and avoid duplicating
every function comment.

## Documentation coverage checks

- A Clang 18 host-mode scan found no functions or methods lacking attached
  comments in 23 host test files, 60 host-compatible headers, and 34 selected
  host-compatible implementation files after documenting deleted guard copy
  operations. Clang can associate an implementation with its documented
  declaration.
- This is not a completeness or accuracy proof: the scan uses one set of
  preprocessor settings, does not inspect lambda call operators, and excludes
  hardware-dependent sources and fake header declarations. Hardware adapters
  and Python scripts need their own checks. No additional skill was used.

## Validation scripts

- `scripts/check_compile_metadata.py` searches command text for forbidden
  macro-name substrings; it skips a missing compile database and does not
  validate its structure.
- `scripts/validate_krpc_fixtures.py` checks fixture metadata and hexadecimal
  syntax, not kRPC payload semantics. Its default fixture directory is relative
  to the current working directory.
- Skill used: `python-fact-grounded-coding`; the docstrings were based on the
  script implementations, with Python syntax checked separately.
