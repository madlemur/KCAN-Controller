# KCAN status module

A receive-only module that shows system information and no flight data: the
current scene and the health of the CAN bus. It never transmits, so it does not
request snapshots; the scene reads as unknown until the next scene change.

The core is hardware-independent. A display or console target feeds it frames
and clock ticks, then reads a `StatusSnapshot`:

- `on_frame()`: every received frame counts toward the bus rate. Scene changes
  set the scene; the controller's status frame (sent once per second) is the
  heartbeat. Its Wi-Fi and kRPC bits are deliberately ignored.
- `tick(now_ms)`: call before `on_frame()` and `snapshot()`. Heartbeat age is
  `Fresh` under 2.5 s, `Stale` under 5 s, then `Alarm`.
- `set_bus_counters()`: the hardware driver reports the CAN peripheral's state
  (`Active`, `ErrorPassive`, `BusOff`), TX/RX error counters and frames dropped
  by a full receive buffer.
- `snapshot()`: scene, heartbeat state and age, frames per second, bus counters.
  `scene_name()` and `bus_state_name()` give display text.

There is no hardware target yet. Tests are in `tests/status_module_test.cpp`.
