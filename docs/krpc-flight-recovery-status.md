# Flight-scene heartbeat investigation

Status as of 2026-12-18. The issue is **open**; the latest changes have not
been verified on hardware. The user stopped for the night after supplying the
latest controller serial capture. No new commit was made for this investigation;
the work is in the current worktree, on top of `3c9c455`.

## Observed behavior

- Earlier runs reported `CTRL LOST` in VAB as well as Flight. In the latest
  hardware report, VAB was stable; switching to Flight made the status module
  go stale, then lost. The user reported that the controller appeared locked
  and that changing scenes did not recover it.
- The latest supplied controller capture showed kRPC connecting, initial scene
  `3` (VAB), an `ObjectDestroyedException` for object ID `25`, an expected
  action-group range error when probing group 10, and a stream error for
  maneuver nodes: `Maneuver node editing is not available. Either the vessel
  is in a situation where maneuver nodes cannot be used, or the tracking
  station has not been upgraded to support them.`
- The supplied capture still said `First kRPC scene value: decoded=3`, not
  `kRPC scene changed`. It also lacked the `CAN heartbeat queued` and
  `kRPC link alive` diagnostics that had been added. The log therefore does not
  demonstrate that the latest firmware was running. The serial monitor's
  `Disconnected` message alone does not prove that kRPC or CAN disconnected.
- The maneuver-node error is an optional feature being unavailable; it is not
  proof of a controller lockup. The exact cause of the Flight heartbeat loss
  remains unconfirmed.

## Work done

- Vessel state now discards IDs from known non-Flight scenes and re-queries
  `SpaceCenter.get_ActiveVessel` on Flight entry and after failed setup. The
  active-vessel stream is restarted if it ends. The scene and active vessel
  are also checked directly every five seconds.
- kRPC quaternion decoding now accepts the real `Tuple4` representation:
  repeated protobuf field 1, in `x, y, z, w` order. Legacy zero-valued target
  IDs are accepted as no target. Invalid stream values log the feature name,
  stream ID, null flag and first payload bytes.
- The maneuver-node list is now included in telemetry refresh, even after its
  stream ends. The expected unavailable error is logged once until recovery;
  a successful later query can restore maneuver data.
- CAN heartbeat submissions retry every 50 ms if they fail. The MCP2515
  reserves TXB2 for the heartbeat; ordinary telemetry uses TXB0/TXB1. CAN
  receive and queued-transmit drains are bounded per loop pass. Bus-off
  detection and recovery run independently of transmit attempts.
- Added controller diagnostics: `CAN heartbeat queued` with MCP status/error
  flags and TX/RX counters, bus-health changes, `kRPC link alive`, and
  procedure names in RPC errors. The status module logs heartbeat state changes
  and local bus counters. OLED I2C writes are bounded and failures identify
  command versus page-data writes.
- Added a boot marker: `KCAN controller firmware: diagnostics v2 (...)`.
- Host tests: **23/23 pass**. The controller Debug and Release builds both
  succeeded, as did the ESP32 status-module build. No live KSP/CAN hardware
  verification was performed in this session.

## Next steps

1. Flash [the default controller UF2](../build/KCAN-Controller.uf2) and
   [the status-module binary](../modules/status/esp32/build/kcan_status_esp32.bin).
   The Release controller output was also rebuilt at
   [build-pico/KCAN-Controller.uf2](../build-pico/KCAN-Controller.uf2);
   both outputs should show the `diagnostics v2` boot marker.
2. Capture controller and status-module serial logs together. Start in VAB,
   wait at least 30 seconds, then enter Flight and keep it running for at
   least 30 seconds. Record whether `CAN heartbeat queued` continues and
   whether `kRPC link alive` continues after the status module goes lost.
3. If the controller still logs `First kRPC scene value` instead of the new
   marker, verify the UF2 actually flashed before interpreting the result.
4. If heartbeat submissions continue with normal MCP flags but the status
   module goes lost, investigate bus delivery/ACK, filtering, and wiring;
   `queued` means accepted by the MCP2515, not proof of bus ACK or reception.
   If flags or counters rise, or heartbeat submissions fail, capture those
   values. If no heartbeat logs appear after Flight, capture the last output
   from both cores/modules and investigate the controller loop.

Relevant implementation: [controller CAN loop](../can_controller.cpp),
[kRPC runtime](../krpc_stream.cpp),
[stream update processing](../session/stream_update_processor.cpp),
[heartbeat scheduling](../include/can/heartbeat_schedule.h), and
[status module firmware](../modules/status/esp32/main/app_main.cpp).
