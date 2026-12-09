# Four-row telemetry readout core

This hardware-independent core selects and formats four measurements for
eight-digit numeric displays and four-character labels. The initial selection
is altitude above ground, orbital speed, surface speed, and mission elapsed
time. `select()` changes a row at runtime. Rows may share a selection.
Ground altitude means height above terrain or sea level, whichever is closer.

`on_frame()` accepts scene status and dedicated readout telemetry frames in
Flight. Unknown scene status clears the cached readings. The controller
supplies all ten selectable values. Missing targets, maneuver nodes, or stale
data are reported as unavailable.

An adapter can supply other measurements with `update()` in metres, metres per
second, or seconds. It must use the named reference frame and call `invalidate()` when
a value ceases to exist (for example, when a target or maneuver node is
removed), and `clear()` on a vessel or scene change. Values expire after three
seconds without an update. Invalid inputs return false and are not stored.
`row()` returns the label, eight right-aligned glyphs, a separate decimal-point
position, a unit, and an availability/overflow state. The adapter is
responsible for reporting unavailable or overflow values and mapping units to
its indicator LEDs. The unit is `None` when the row is unavailable. A renderer
can send the label to the 12-segment display, the digits and decimal point to
the 7-segment display, and the unit to discrete indicators; hardware-specific
glyph mapping and transport remain with the adapter. Time values are expressed
in seconds, kiloseconds, or megaseconds, not a calendar or clock format.

`next_selection()` and `previous_selection()` support local controls without
binding the core to a particular input device. They wrap through the ten
`ReadoutValue` values in protocol enum order. `select()` remains available for
direct assignment, and duplicate selections are allowed.

## Integration still required

The ESP32 target implements the numeric displays and CAN reception; the
HT16K33 I2C legends, unit indicators, and rotary-encoder selection controls
remain to be implemented. Selections are currently fixed at their defaults.
**Units are not yet displayed**, so values must not be interpreted without
accounting for the automatic scaling described above.

## ESP32 numeric-display target

The target uses a classic ESP32, an SN65HVD230 CAN transceiver, and four
daisy-chained HiLetGo MAX7219 eight-digit 7-segment SPI boards. It has been
implemented for this hardware but not yet verified on physical devices. From
the repository root:

```sh
idf.py -C modules/readout/esp32 menuconfig
idf.py -C modules/readout/esp32 build
idf.py -C modules/readout/esp32 flash monitor
```

In **KCAN Readout hardware**, set distinct SPI DIN, CLK, and LOAD/CS GPIOs
and CAN TX/RX GPIOs. All are unset by default and startup fails until valid
pins are selected. Choose pins safe for the ESP32 board, avoiding flash and
boot-strapping conflicts. Brightness is also configurable. ESP-IDF 6.x is
required.
Leave `CONFIG_TWAI_ISR_CACHE_SAFE` disabled; the module callbacks are not
configured for cache-disabled operation.

Connect the ESP32 SPI outputs to the first board's DIN, CLK and CS; connect
each board's DOUT to the next board's DIN and share CLK and CS across the
chain. The first board is row 0 (AGL by default), followed by rows 1 to 3
(orbital speed, surface speed, mission time). Digit register 1 is assumed to
be the rightmost digit on each board. Verify the board's pinout and ordering.
Power the MAX7219 boards from a suitably sized 5 V supply and share ground
with the ESP32. A 5 V-powered MAX7219 does not guarantee a 3.3 V high input:
use a suitable 3.3 V-to-5 V logic buffer for DIN, CLK and CS. The firmware
uses 1 MHz SPI, Code B decoding, and a 100 ms refresh.

Connect ESP32 CAN TX/RX to SN65HVD230 TXD/RXD, power the transceiver at 3.3 V,
and connect common ground and CANH/CANL. Keep the two 120-ohm terminators at
the bus ends; do not terminate every node. The receiver acknowledges extended
classic CAN frames at 1 Mbit/s but transmits no application frames. It waits
for the periodic scene announcement before accepting flight data and attempts
bus-off recovery. Unavailable or stale values are blank; overflow is shown as
eight minus signs. A disconnected SPI display cannot be detected by the
MAX7219's write-only interface.
