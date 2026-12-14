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
can send the label to an alphanumeric display, the digits and decimal point to
the 7-segment display, and the unit to discrete indicators; hardware-specific
glyph mapping and transport remain with the adapter. Time values use
`ddddd-hh` for 24-hour-or-longer durations and `hh-mm-ss` for shorter durations.

`next_selection()` and `previous_selection()` support local controls without
binding the core to a particular input device. They wrap through the ten
`ReadoutValue` values in protocol enum order. `select()` remains available for
direct assignment, and duplicate selections are allowed.

## ESP32 proof of concept

The target uses a classic ESP32, a HiLetGo MAX7219 eight-digit SPI display,
and the EC Buying B0C1C6LKDB four-character 14-segment I2C display. The first
row initially shows ground altitude (`AGL`). Demo mode is enabled by default;
it cycles through all ten legends every five seconds and updates sample values
every 100 ms without CAN. Other connected numeric rows cycle through subsequent
selections. Live mode uses an SN65HVD230 CAN transceiver and shows the
controller's AGL telemetry.

The ESP32 proof of concept provides a 4-row by 3-column multiplexed unit LED
matrix: metres (`m`), kilometres (`km`), and per second (`/sec`) are columns,
and display lines are rows. Configure the four row and three column GPIOs in
menuconfig. Speed values illuminate both their scale column and `/sec`;
distance values illuminate only their scale column; time values illuminate no
unit LEDs because the duration format identifies the value. Unused rows remain
blank.

### Unit LED matrix wiring

The unit matrix uses the 3 columns and 4 rows described above, for 12 possible
LED positions. The firmware activates a row for approximately 800 microseconds
while setting the desired column levels. Connect each row and column through
one of the following polarity arrangements:

- **Common-anode / high-side row:** wire each LED anode to its row GPIO through
  no LED-level resistor, each LED cathode to its column GPIO through a series
  resistor, and make columns low to light an LED. The firmware currently uses
  this arrangement: each row is normally low and is driven high while scanned,
  while each active column is low and inactive columns are high.
- **Common-cathode / low-side row:** a low-side implementation can instead tie
  each row's LED cathodes together, but the firmware polarity must be changed
  so row pins sink and column pins source. This arrangement is not the firmware
  default.

Use a series resistor on every active current path, typically in the range of
220-1 kOhm depending on LED forward voltage and brightness. The matrix shares
common ground with the ESP32, and no row or column LED should be driven directly
from an ESP32 pin beyond its rated current. Use a transistor or other GPIO
buffer for higher-brightness LEDs or supply voltages above 3.3 V.

Wire the matrix as follows:

| Matrix position | LED meaning | Firmware GPIO setting |
|---|---|---|
| Row 0, column m | Row 0 metres | `KCAN_READOUT_UNIT_ROW0_GPIO`, `KCAN_READOUT_UNIT_M_GPIO` |
| Row 0, column km | Row 0 kilometres | `KCAN_READOUT_UNIT_ROW0_GPIO`, `KCAN_READOUT_UNIT_KM_GPIO` |
| Row 0, column /sec | Row 0 speed | `KCAN_READOUT_UNIT_ROW0_GPIO`, `KCAN_READOUT_UNIT_PER_SEC_GPIO` |
| Row 1, column m | Row 1 metres | `KCAN_READOUT_UNIT_ROW1_GPIO`, `KCAN_READOUT_UNIT_M_GPIO` |
| Row 1, column km | Row 1 kilometres | `KCAN_READOUT_UNIT_ROW1_GPIO`, `KCAN_READOUT_UNIT_KM_GPIO` |
| Row 1, column /sec | Row 1 speed | `KCAN_READOUT_UNIT_ROW1_GPIO`, `KCAN_READOUT_UNIT_PER_SEC_GPIO` |
| Row 2, column m | Row 2 metres | `KCAN_READOUT_UNIT_ROW2_GPIO`, `KCAN_READOUT_UNIT_M_GPIO` |
| Row 2, column km | Row 2 kilometres | `KCAN_READOUT_UNIT_ROW2_GPIO`, `KCAN_READOUT_UNIT_KM_GPIO` |
| Row 2, column /sec | Row 2 speed | `KCAN_READOUT_UNIT_ROW2_GPIO`, `KCAN_READOUT_UNIT_PER_SEC_GPIO` |
| Row 3, column m | Row 3 metres | `KCAN_READOUT_UNIT_ROW3_GPIO`, `KCAN_READOUT_UNIT_M_GPIO` |
| Row 3, column km | Row 3 kilometres | `KCAN_READOUT_UNIT_ROW3_GPIO`, `KCAN_READOUT_UNIT_KM_GPIO` |
| Row 3, column /sec | Row 3 speed | `KCAN_READOUT_UNIT_ROW3_GPIO`, `KCAN_READOUT_UNIT_PER_SEC_GPIO` |

Configure every matrix GPIO to a valid, distinct ESP32 output in **KCAN Readout
hardware**. Leave any unused matrix row and its configured GPIO present in the
firmware; the firmware will keep it inactive.
Each display line will eventually need a rotary encoder, but encoder inputs
are not yet implemented.
The firmware has not yet been verified on physical devices.

From the repository root:

```sh
idf.py -C modules/readout/esp32 menuconfig
idf.py -C modules/readout/esp32 build
idf.py -C modules/readout/esp32 flash monitor
```

In **KCAN Readout hardware**, set distinct SPI DIN, CLK, and LOAD/CS GPIOs
and I2C SDA/SCL GPIOs. The legend address defaults to `0x70`; change it if
the board's address jumpers differ. Brightness for both displays is adjustable.
For live CAN, disable demo mode and set CAN TX/RX GPIOs. GPIOs are unset by
default and startup fails until valid pins are selected. Choose pins safe for
the ESP32 board, avoiding flash and boot-strapping conflicts. ESP-IDF 6.x is
required.
Leave `CONFIG_TWAI_ISR_CACHE_SAFE` disabled; the module callbacks are not
configured for cache-disabled operation.

Connect the ESP32 SPI outputs to the numeric board's DIN, CLK and CS. The
MAX7219 count defaults to one. To use up to four chained numeric boards, set
the count to match, connect each DOUT to the next DIN, and share CLK and CS.
The first board is row 0; in live mode it shows AGL and subsequent rows show
orbital speed, surface speed, and mission time. Only row 0 has a legend.
Digit register 1 is assumed
to be the rightmost digit on each board; verify its pinout and ordering.
Power the MAX7219 board from a suitably sized 5 V supply and share ground
with the ESP32. A 5 V-powered MAX7219 does not guarantee a 3.3 V high input:
use a suitable 3.3 V-to-5 V logic buffer for DIN, CLK and CS. The firmware
uses 1 MHz SPI, Code B decoding, and a 100 ms refresh.

Connect legend SDA and SCL to the configured ESP32 pins and ground to common
ground. Verify the legend board's supply and I2C pull-up voltages before
connecting it: ESP32 GPIOs are not 5 V tolerant. Use a bidirectional I2C
level shifter if its pull-ups are connected to 5 V; do not assume the fifth
pin's function without checking the board pinout. The legend RAM wiring
follows the [EC Buying display layout](https://smittytone.net/docs/ht16k33_segment14.html);
other HT16K33/VK16K33 boards may use different layouts.
The firmware attempts to initialize the legend three times, 1.5 seconds apart.
If legend initialization fails, or a later legend update fails and
reinitialization attempts are exhausted, it logs the error and stops the
readout without rebooting. After a later legend update failure, it also
attempts to blank the numeric displays. Correct the connection and reset the
ESP32 to retry. Numeric SPI update errors are logged and retried on the next
refresh instead.

For live mode, connect ESP32 CAN TX/RX to SN65HVD230 TXD/RXD, power the
transceiver at 3.3 V, and connect common ground and CANH/CANL. Keep the two
120-ohm terminators at the bus ends; do not terminate every node. The receiver
acknowledges extended classic CAN frames at 1 Mbit/s but transmits no
application frames. It waits for the periodic scene status before accepting
flight data and attempts bus-off recovery. Unavailable or stale values are
blank; overflow is shown as eight minus signs. A disconnected SPI display
cannot be detected by the MAX7219's write-only interface.
