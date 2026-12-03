# Controller hardware smoke checklist

Use this checklist after rebuilding or changing the kRPC, CAN, Wi-Fi, or
display code. Record the firmware commit, Pico UF2, KSP/kRPC versions, and the
date below before starting.

- Commit under test: `cd8bc895eb8d`
- Pico UF2: `build/KCAN-Controller.uf2`
- Pico UF2 SHA-256: `50ff67d9ce04cbe691ea8576153b31dc616134dcf54098847cd80c1cb77ba790`
- Known-good baseline: `f0138dd` (tag: `known-good-baseline-f0138dd`)
- KSP version:
- kRPC version:
- Date:

## Setup

- [ ] Flash the UF2 through the Pico W boot ROM.
- [ ] Confirm the OLED starts with Wi-Fi `CONNECTING`.
- [ ] Confirm the CAN status reaches `READY`.
- [ ] Confirm kRPC reaches `CONNECTED`.

## Flight scene

- [ ] Record the CMake feature flags enabled in the test build.
- [ ] Scene change to `Flight` publishes the scene frame.
- [ ] Scene change out of `Flight` clears stale flight controls and resource
      values.
- [ ] When `KCAN_FEATURE_FLIGHT_TELEMETRY=ON`, altitude, speed, and vertical
      speed update on the CAN bus.
- [ ] When `KCAN_FEATURE_MANEUVER_TELEMETRY=ON`, stage and maneuver node data
      are stable when present.
- [ ] With `KCAN_FEATURE_NAVBALL=ON`, SAS, RCS, target, and navball status
      remain active regardless of the other telemetry flags.
- [ ] With `KCAN_FEATURE_NAVBALL=ON`, prograde, retrograde, target, and maneuver
      direction markers follow the active vessel; Navball snapshot requests
      replay currently available markers.
- [ ] With `KCAN_FEATURE_NAVBALL=OFF`, navball status and direction frames are
      not emitted and navball-specific kRPC streams are not configured.

## Resources

- [ ] When `KCAN_FEATURE_RESOURCE_STREAMS=OFF`, no resource catalog or resource
      value frames are expected.
- [ ] When `KCAN_FEATURE_RESOURCE_STREAMS=ON`, the resource catalog names are
      complete and match the active vessel.
- [ ] When resources are enabled, amount and capacity frames use the correct
      resource IDs.
- [ ] When resources are enabled, switching vessels clears the old catalog and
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
- [ ] Restart the kRPC server and confirm the controller reconnects.
- [ ] Remove the Wi-Fi connection and confirm it retries instead of returning.
- [ ] Confirm kRPC remains offline until Wi-Fi reconnects, then resumes.
- [ ] Saturate the CAN input briefly and confirm no control frames are lost or
      duplicated.
- [ ] Remove and reconnect the CAN bus; confirm `READY` behavior is retained.

## Pass criterion

Mark the build passing only when every setup, flight, resource, control, and
recovery item enabled by the test build passes. Skipped items must be recorded
with their CMake feature flag set to `OFF`. Hardware anomalies should be
recorded with serial output, an OLED photo, and a timestamp.
