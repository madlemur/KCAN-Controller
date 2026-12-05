# Four-row telemetry readout core

This hardware-independent core selects and formats four measurements for
eight-digit numeric displays and four-character labels. The initial selection
is altitude above ground, orbital speed, surface speed, and mission elapsed
time. `select()` changes a row at runtime. Rows may share a selection.
Ground altitude means height above terrain or sea level, whichever is closer.

`on_frame()` accepts scene changes and dedicated readout telemetry frames in
Flight. The controller supplies all ten selectable values when
`KCAN_FEATURE_READOUT` is enabled. Missing targets, maneuver nodes, or stale
data are reported as unavailable. For older controllers, the existing vessel
telemetry frame supplies sea-level altitude and surface speed until a dedicated
frame for that value is received in the current scene.

An adapter can supply other measurements with `update()` in metres, metres per
second, or seconds. It must use the named reference frame and call `invalidate()` when
a value ceases to exist (for example, when a target or maneuver node is
removed), and `clear()` on a vessel or scene change. Values expire after three
seconds without an update. Invalid inputs return false and are not stored.
`row()` returns the label, eight right-aligned glyphs, a separate decimal-point
position, a unit, and an availability/overflow state. The adapter is
responsible for reporting unavailable or overflow values and mapping units to
its indicator LEDs. Time values are expressed in seconds, kiloseconds, or
megaseconds, not a calendar or clock format.

## Integration still required

Hardware-specific CAN transport, segment wiring, unit indicators, and
selection controls remain to be implemented.
