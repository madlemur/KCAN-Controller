# KCAN navball module

The module core is hardware-independent; the ESP32-S3 target adds a concrete
ESP-IDF application for an ESP32-S3R8, 412x412 SPD2010 display, and an external
SN65HVD230 CAN transceiver.

Source layout:

- `navball_module.{h,cpp}`: frame decoding, link state and rendering logic.
- `rgb565_canvas.{h,cpp}`: RGB565 drawing primitives and the colour palette,
  using the shared 3x5 font in `include/kcan/bitmap_font.h`. Host-tested; no
  ESP-IDF dependencies.
- `demo_feed.{h,cpp}`: synthetic frames for demo mode. Host-tested.
- `esp32/main/lcd_display.*`: SPD2010 panel driver; owns the framebuffer and
  hands it to the canvas.
- `esp32/main/app_main.cpp`: TWAI setup, the receive task and the UI loop.

The 412x412 SPD2010 panel is commonly connected over QSPI. QSPI is enabled by
default; the application also supports 1-bit SPI panels using the same
controller. It uses Espressif's
[SPD2010 `esp_lcd` component](https://components.espressif.com/components/espressif/esp_lcd_spd2010)
and the ESP32-S3's TWAI CAN controller. The SN65HVD230 is the physical-layer
transceiver; it does not replace the MCU's TWAI controller.

## Hardware configuration

The ESP-IDF project is in [`esp32/`](esp32/). Configure the LCD pins for the
specific board with menuconfig; there are no assumed board GPIO assignments.
CAN TX/RX pins are only needed in normal mode. From the repository root:

```sh
idf.py -C modules/navball/esp32 set-target esp32s3
idf.py -C modules/navball/esp32 menuconfig
idf.py -C modules/navball/esp32 build
```

In **KCAN Navball hardware**, set the LCD clock, chip select, and data pins.
When using normal CAN mode, also set CAN TX/RX pins. Connect CAN TX to the
transceiver TXD and CAN RX to RXD; power the SN65HVD230 module at 3.3 V,
connect grounds, and connect its CANH/CANL to the bus. If exposed, hold the
transceiver's RS pin low for 1 Mbit/s operation. The firmware uses classic CAN
2.0B extended frames at 1 Mbit/s. Keep the two 120-ohm bus-end terminations; do
not terminate every node.

Reset and backlight GPIOs are optional. If the board routes them through an
I/O expander rather than directly to MCU GPIOs, initialize that expander in the
board integration before enabling the panel/backlight.

The ESP-IDF defaults select the ESP32-S3 target and octal PSRAM. The framebuffer
is allocated in PSRAM, with small internal DMA buffers used to flush the panel.
Use ESP-IDF 6.x; this target uses the TWAI node driver. A fresh configuration
also enables demo mode; disable it in menuconfig for live CAN operation.
An existing `sdkconfig` retains its previously selected mode.
Leave `CONFIG_TWAI_ISR_CACHE_SAFE` disabled; the module callbacks are not
configured for cache-disabled operation.

## Runtime behavior

In live mode, the CAN task receives extended frames and queues only the frames
the module uses: scene status, the navball status signal, and the five marker
vectors. A separate display task updates the navball at 10 Hz so SPI transfers
do not block CAN reception. TWAI runs in normal mode
to acknowledge valid bus traffic and send snapshot requests. Its transmit queue
handles navball snapshot requests. The adapter recovers from bus-off and
restarts TWAI after recovery.

```mermaid
flowchart LR
    Bus["CAN bus"] --> TWAI["ESP32 TWAI transport<br/>ISR receive queue"]
    TWAI --> RX["Receive task<br/>filter frames"]
    RX --> Queue["Module frame queue"]
    Queue --> Logic["Navball logic<br/>decode and render"]
    Logic --> Interface["NavballDisplay interface"]
    Interface --> LCD["ESP32 LCD adapter"]
    LCD --> Panel["SPD2010 panel"]
    Logic -.->|snapshot needed| App["ESP32 app<br/>request backoff"]
    App -.->|snapshot request| TWAI
```

The receive and display tasks are separate so a panel transfer cannot block
CAN reception. The arrows from the module logic through the display interface
represent drawing calls; the LCD adapter owns the framebuffer and display I/O.

To test the display before CAN hardware is available, use **Run display demo
without CAN hardware** in `idf.py menuconfig` under **KCAN Navball hardware**.
The application then skips TWAI initialization and CAN GPIO requirements, and
feeds a synthetic Flight scene, changing SAS/RCS/target status, and animated
examples of all five navball markers to the same module renderer. Disable
this option to return to normal CAN operation. You can iterate on the navball
module and LCD adapter while using the demo; no transceiver is needed.

The display shows SAS/RCS/target status and a CAN-link warning around the edge.
Altitude, speed, vertical speed, maneuver delta-v, and stage frames are
ignored; this module does not display or decode them.
The navball has blue sky and brown ground hemispheres, a spherical grid with
static heading ticks around the rim and AoA ticks along the vertical centerline,
and any available Prograde, Retrograde, Target, Anti-target, and Maneuver
direction markers. The module waits for a Flight scene before accepting flight
data. Status badges follow an arc across the top rim, with the CAN warning at
the lower left.

The warning pill covers only the navball's own link: `NO CAN` (no bus traffic
for 500 ms) or `NO DATA` (in Flight, no navball status or marker for 3 s).
Scene status carries no Wi-Fi or kRPC details; controller problems are shown
by the controller's own status display. Markers and status badges are hidden
once their data is older than 3 s. While flight data is missing, the module
re-requests snapshots with a back-off from 2 s up to 30 s.
The shared timing helpers are in `include/kcan/freshness.h`.

The controller supplies navball status and direction streams in every build.

## Current protocol limitations

- Vector3 markers use the active vessel reference frame. The display maps X
  right, Y up, and positive Z toward the viewer.
- Quaternion frames are not applied because their reference frame and
  relationship to navball vectors are unspecified.
- A scene-status heartbeat must arrive after module startup before flight data
  is displayed. The controller repeats it once per second.

## Host test

From the repository root, the MCU-independent core can be tested without
ESP-IDF:

```sh
c++ -std=c++17 -Iinclude -Imodules/navball \
  modules/navball/navball_module.cpp tests/navball_module_test.cpp \
  -o /tmp/kcan-navball-module-test
/tmp/kcan-navball-module-test
```
