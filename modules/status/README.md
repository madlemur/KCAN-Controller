# KCAN status module

A receive-only module that shows system information and no flight data: the
current scene and the health of the CAN bus. It never transmits, so it does not
request snapshots; the scene reads as unknown until a scene change or a
periodic scene rebroadcast arrives.

## Source layout

- `status_module.{h,cpp}`: frame handling and the `StatusSnapshot`.
- `mono_canvas.{h,cpp}`: 1-bit canvas in SSD1306 page layout with scaled text,
  using the shared font in `include/kcan/bitmap_font.h`.
- `status_screen.{h,cpp}`: lays a snapshot out on a 128x64 canvas.
- `esp32/`: ESP-IDF application for an ESP32 with an SSD1306 OLED.

Everything outside `esp32/` is hardware-independent and host-tested in
`tests/status_module_test.cpp` and `tests/status_screen_test.cpp`.

## Module behavior

A display or console target feeds the module frames and clock ticks, then reads
a `StatusSnapshot`:

- `on_frame()`: every received frame counts toward the bus rate. Scene changes
  set the scene; the controller's status frame (sent once per second) is the
  heartbeat. A status frame reporting an unknown scene clears the displayed
  scene; a later scene-change frame is needed to show it again. Its Wi-Fi and
  kRPC bits are deliberately ignored.
  `on_ignored_frame()` counts frames the module cannot decode.
- `tick(now_ms)`: call before `on_frame()` and `snapshot()`. Heartbeat age is
  `Fresh` under 2.5 s, `Stale` under 5 s, then `Alarm`.
- `set_bus_counters()`: the hardware driver reports the CAN peripheral's state
  (`Active`, `ErrorPassive`, `BusOff`), TX/RX error counters and frames dropped
  by a full receive buffer.
- `snapshot()`: scene, heartbeat state and age, frames per second, bus counters.

## Display

The 128x64 screen places the scene (`SCENE ?` when unknown) in the top 16 rows,
the yellow band on a two-color OLED. The blue region below shows the controller
heartbeat (`CTRL OK 0.4S`, `CTRL STALE 3.2S`, `CTRL LOST`, or `CTRL NONE` before
the first one), the bus state, frames per second, and TX/RX error counters with
missed frames.

## ESP32 target

Built for the classic ESP32 (ESP-WROOM) with an SSD1306 on I2C, tested against
the ideaspark ESP32 OLED board (SDA GPIO21, SCL GPIO22). The SN65HVD230
transceiver connects to TWAI pins you choose in menuconfig; there are no
default CAN pins, and the firmware stops at startup until they are set.

```sh
cd modules/status/esp32
idf.py menuconfig   # KCAN Status hardware: CAN TX/RX GPIOs, OLED options
idf.py build flash monitor
```

Use ESP-IDF 5.3 or later. `CONFIG_TWAI_SUPPRESS_DEPRECATE_WARN` is set because
IDF 6 deprecates the legacy TWAI driver this uses. The module acknowledges bus
traffic (TWAI normal mode) but sends nothing, and recovers on its own from
bus-off. The build has been compiled but not yet run on hardware.
