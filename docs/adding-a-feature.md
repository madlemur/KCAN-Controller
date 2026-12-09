# Adding a kRPC feature

A feature turns kRPC data into CAN frames. Its setup, update routing, and
periodic CAN output are registered in the following places.

| Part | Where | List |
|---|---|---|
| Stream setup | `session/vessel_stream_configurator.cpp` | `kSetupSteps[]` |
| Stream updates | `session/feature_host.cpp` | `FeatureHost::handle` |
| CAN frames | `include/can/periodic_signals.h` | `periodic_signals_detail::kTable` |

Event-driven data (for example resource values) skips the third part and goes
through the CAN transmit queue instead.

## 1. Write the feature class

Add `include/features/<name>.h` and `features/<name>.cpp` with a class in
`kcan::features`:

- `configure(...)` adds the kRPC streams through `StreamRegistry::add`. Use
  `checkpoint()` and `rollback()` if a later stream fails and an earlier one
  must be undone.
- `handle(...)` decodes one stream update and publishes it.

Add the new `FeatureKind` values to `include/krpc/feature.h`. Publish values
to Core 1 with `can_set_flight_value`, `can_set_navball_status` and the other
Core 0 functions in `can_controller.h`. Never touch the CAN driver from a
feature.

## 2. Register stream setup

In `vessel_stream_configurator.cpp` write `bool setup_<name>(SetupContext&)`
and add `{required, setup_<name>}` to `kSetupSteps[]`, after any step it
depends on (for example the control object comes from `setup_control`).

- `required = true` aborts the vessel configuration when the step fails. Use
  it only for data the controller cannot work without.
- Other steps print their own message and the vessel keeps working without
  them.

## 3. Register update dispatch

Add cases for the feature's `FeatureKind` values to `FeatureHost::handle` in
`session/feature_host.cpp`. If the feature owns a new `StreamRegistry`, add it
to `VesselSession` (including its `reset` and `remove_vessel_streams`) and to
`FeatureHost::route`. Reuse an existing stream when multiple outputs need the
same kRPC value: for example, the mean-altitude stream updates both the
combined flight frame and the sea-level readout. Preserve each output's own
range checks and invalidation behavior.

## 4. Register CAN frames

For a periodic frame add a row to `periodic_signals_detail::kTable` with its
snapshot group, period and encoder. Each row has its own schedule. The encoder
returns `Skip` while any required source value is missing or older than the
2 s freshness window, so a combined frame is never sent half-filled. Add the
value to `FlightState` if it is new. Snapshot
replies and periodic sending both walk the table, so no other change is
needed. Some independent signals, such as readout telemetry, encode an
explicit unavailable frame instead of skipping. For values sourced from
change-only kRPC streams, add their feature
kind to `telemetry_refresh_bindings` and implement its invalidation in
`PicoStreamUpdateHooks::invalidate_feature`, so unchanged values are
revalidated and failed queries cannot refresh stale data. Document the frame
in [can-protocol.md](can-protocol.md).

## 5. Test

- Add a host test next to the existing `tests/*_feature_test.cpp` files that
  feeds `decode` or `handle` representative values and checks what reaches
  the stubbed `can_*` functions.
- Update `tests/vessel_stream_configurator_test.cpp` if the new step changes the
  setup call order.
- Run the tests and build the firmware. See the README for the commands.
