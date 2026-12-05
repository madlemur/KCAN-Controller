# Adding a kRPC feature

A feature turns kRPC data into CAN frames. It has three parts, and each part
is one entry in a list, so the existing code does not need to be edited
elsewhere.

| Part | Where | List |
|---|---|---|
| Stream setup | `session/vessel_stream_configurator.cpp` | `kSetupSteps[]` |
| Stream updates | `session/feature_host.cpp` | `kFeatures[]` |
| CAN frames | `include/can/periodic_signals.h` | `periodic_signal_table()` |

Event-driven data (for example resource values) skips the third part and goes
through the CAN transmit queue instead.

## 1. Write the feature class

Add `include/features/<name>.h` and `features/<name>.cpp` with a class in
`kcan::features`:

- `configure(...)` adds the kRPC streams through `StreamRegistry::add`. Use
  `checkpoint()` and `rollback()` if a later stream fails and an earlier one
  must be undone.
- `handle(...)` decodes one stream update and publishes it.
- `static bool owns(FeatureKind)` returns true for the `FeatureKind` values
  the feature uses.
- `static bool dispatch(...)` calls `handle(...)` with the common argument
  list. Copy it from an existing feature.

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

Add `{Feature::owns, Feature::dispatch}` to `kFeatures[]` in
`session/feature_host.cpp`. If the feature owns a new `StreamRegistry`, add it
to `VesselSession` (including its `reset` and `remove_vessel_streams`) and to
`FeatureHost::route`.

## 4. Register CAN frames

For a periodic frame add a row to `periodic_signal_table()` with its snapshot
group, period and encoder. The encoder returns `Skip` while any source value
is missing or older than the 2 s freshness window, so a combined frame is
never sent half-filled. Add the value to `FlightState` if it is new. Snapshot
replies and periodic sending both walk the table, so no other change is
needed. Some independent signals, such as readout telemetry, encode an
explicit unavailable frame instead of skipping. For values sourced from
change-only kRPC streams, add their feature
kind to `telemetry_refresh_bindings` and implement its invalidation in
`PicoStreamUpdateHooks::invalidate_feature`, so unchanged values are
revalidated and failed queries cannot refresh stale data. Document the frame
in [can-protocol.md](can-protocol.md).

## 5. Optional compile-time flag

To make the feature optional:

1. Add `option(KCAN_FEATURE_<NAME> ... ON)` to `CMakeLists.txt` and pass the
   definition to the `kcan_can` and `kcan_krpc` targets, as the existing
   options do.
2. Wrap only the list entries in `#ifdef KCAN_FEATURE_<NAME>`: the
   `kSetupSteps[]`, `kFeatures[]` and signal-table entries. Do not put the
   flag around code inside a feature or in `can_controller.cpp`.
3. Mention the option in `README.md`.

`python3 scripts/check_feature_options.py` fails if an option is not passed to
both targets, never guarded in source, or not in the README.

## 6. Test

- Add a host test next to the existing `tests/*_feature_test.cpp` files that
  feeds `decode` or `handle` representative values and checks what reaches
  the stubbed `can_*` functions.
- Update `tests/vessel_stream_manager_test.cpp` if the new step changes the
  setup call order.
- Run the tests, then build the firmware with the feature on and off. See
  the README for the commands.
