# Controller hardware smoke checklist

Use this checklist after rebuilding or changing the kRPC, CAN, Wi-Fi, or
display code. Record the firmware commit, Pico UF2, KSP/kRPC versions, and the
date below before starting.

- Commit under test:
- Uncommitted changes under test:
- Pico UF2:
- Pico UF2 SHA-256:
- Module firmware builds and configurations:
- KSP version:
- kRPC version:
- Date:

The historical known-good baseline is `f0138dd` (tag
`known-good-baseline-f0138dd`). A previously recorded controller build was
commit `cd8bc895eb8d`, with UF2 SHA-256
`50ff67d9ce04cbe691ea8576153b31dc616134dcf54098847cd80c1cb77ba790`;
these are not the build currently under test unless recorded above.

## Setup

- [ ] Flash the UF2 through the Pico W boot ROM.
- [ ] Confirm the OLED starts with Wi-Fi `CONNECTING`.
- [ ] Confirm the CAN status reaches `READY`.
- [ ] Confirm kRPC reaches `CONNECTED`.
- [ ] In VAB, keep the controller and status module running for at least
      30 seconds. The controller should log `CAN heartbeat queued: VAB` and
      `kRPC link alive: VAB`; the status module should remain `CTRL OK`.
      If it goes lost, capture both serial logs, including CAN flags and
      transmit/receive error counters.

## Flight scene

- [ ] Scene status announces `Flight` on entry and repeats at approximately
      one-second intervals. Connected modules accept flight data.
- [ ] Keep Flight active for at least 30 seconds with the status module and
      other displays connected. `CTRL OK` must continue while CAN traffic is
      flowing; capture serial output if it becomes stale or lost.
- [ ] Scene change out of `Flight` clears stale flight controls and resource
      values; connected displays stop showing cached flight data.
- [ ] Enter Flight with the controller already connected in Space Center,
      then return to Space Center and re-enter Flight; vessel telemetry resumes
      without restarting the controller. Repeat with a different active vessel.
- [ ] Altitude, speed, and vertical speed update on the CAN bus.
- [ ] Stage and maneuver node data are stable when present.
- [ ] SAS, RCS, target, and navball status update when available.
- [ ] Prograde, retrograde, target, and maneuver
      direction markers follow the active vessel; Navball snapshot requests
      replay currently available markers.
- [ ] Restart each connected display module; it learns the current scene from
      the heartbeat and resumes displaying available data.

## Resources

- [ ] The resource catalog names are
      complete and match the active vessel.
- [ ] Amount and capacity frames use the correct
      resource IDs.
- [ ] Switching vessels clears the old catalog and
      publishes a new catalog.

## Controls

- [ ] Press and release each physical button once.
- [ ] Action groups 0-9 toggle correctly.
- [ ] Extended action groups toggle when available.
- [ ] Repeated or delayed duplicate sequence numbers are ignored.
- [ ] Rotation joystick X, Y, and Z axes apply on the control interface.
- [ ] Translation joystick X, Y, and Z axes apply on the control interface.
- [ ] Stale joystick axes clear after `JOYSTICK_TIMEOUT_MS`.

## Recovery

- [ ] Disconnect kRPC, wait 10 seconds, reconnect, and confirm kRPC returns to
      `CONNECTED`.
- [ ] During a kRPC or Wi-Fi disconnect, scene status reports unknown and
      connected modules clear cached flight data. After reconnect, a new scene
      heartbeat restores the scene.
- [ ] Restart the kRPC server and confirm the controller reconnects.
- [ ] While in Flight, restart kRPC and confirm the scene and vessel streams
      are recreated and telemetry resumes; repeat after an active-vessel
      stream error or an interrupted scene transition if reproducible.
- [ ] Remove the Wi-Fi connection and confirm it retries instead of returning.
- [ ] Confirm kRPC remains offline until Wi-Fi reconnects, then resumes.
- [ ] Saturate the CAN input briefly and confirm no control frames are lost or
      duplicated.
- [ ] Remove and reconnect the CAN bus; confirm `READY` behavior is retained.

## Pass criterion

Mark the build passing only when every applicable setup, flight, resource,
control, and recovery item passes. Record skipped items and the unavailable
hardware or game conditions; telemetry features are not build-time switches.
Record hardware anomalies with serial output, an OLED photo, and a timestamp.
