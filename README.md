# KCAN Controller

[![Tests](https://github.com/madlemur/KCAN-Controller/actions/workflows/tests.yml/badge.svg)](https://github.com/madlemur/KCAN-Controller/actions/workflows/tests.yml)
[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue)](LICENSE.txt)

Firmware for a Raspberry Pi Pico W that connects kRPC vessel data and controls
to a CAN 2.0B bus through an MCP2515 CAN controller.

The CAN wire format, message types, and control mappings are documented in
[docs/can-protocol.md](docs/can-protocol.md).
The MCU-neutral contract for adding independent CAN display and input modules
is in [docs/module-contract.md](docs/module-contract.md).
Adding a kRPC feature to the controller is described in
[docs/adding-a-feature.md](docs/adding-a-feature.md).
AI maintainer notes on selected implementation details are in
[docs/ai-maintainer-notes.md](docs/ai-maintainer-notes.md).
The current Flight-scene heartbeat investigation and next steps are recorded in
[docs/krpc-flight-recovery-status.md](docs/krpc-flight-recovery-status.md).
The first example, a navball module with an ESP-IDF hardware target, is in
[modules/navball/README.md](modules/navball/README.md).
The hardware-independent joystick input module is in
[modules/joystick/README.md](modules/joystick/README.md).
The four-row readout module is in
[modules/readout/README.md](modules/readout/README.md).
The receive-only CAN status module is in
[modules/status/README.md](modules/status/README.md).

## Architecture

```mermaid
flowchart LR
    Game["KSP + kRPC server"]
    subgraph Pico["Pico W controller"]
        KRPC["Core 0: Wi-Fi, kRPC and session"]
        CAN["Core 1: CAN scheduling and dispatch"]
        KRPC <-->|"shared state and queues"| CAN
    end
    MCP["MCP2515 + CAN transceiver"]
    Bus["CAN 2.0B bus"]
    Navball["Navball display"]
    Readout["Readout display"]
    Status["Status display"]
    Inputs["Input modules"]

    Game <-->|"Wi-Fi / TCP"| KRPC
    CAN <-->|SPI| MCP
    MCP <--> Bus
    Bus <--> Navball
    Bus --> Readout
    Bus --> Status
    Inputs --> Bus
```

Core 0 manages kRPC streams, vessel state, and control RPCs. Core 1 handles CAN
transmission, reception, and snapshot requests. Modules communicate over the
bus and keep their hardware adapters separate from their application logic.
The joystick module is currently a hardware-independent core; it does not yet
include a hardware or CAN adapter.

The scene-status frame is both the scene announcement and the controller
heartbeat. This wire format is incompatible with the earlier separate scene
and controller-status frames: update the controller and modules together.

The ESP32 module targets use ESP-IDF minimal builds and do not include Wi-Fi
or Bluetooth components. The controller's Wi-Fi connection is unaffected.

## Requirements

- Raspberry Pi Pico SDK 2.3.1
- CMake and Ninja
- An ARM embedded toolchain supported by the Pico SDK
- A running kRPC server reachable by the Pico W
- The MCP2515 driver submodule (included when cloned recursively)

Set `PICO_SDK_PATH` to the Pico SDK directory. Configure your local network
and kRPC settings in a Git-ignored source header:

```sh
cp include/config/local_config.h.example include/config/local_config.h
```

Edit `include/config/local_config.h` with your Wi-Fi and kRPC values. The
header is ignored by Git and credentials are not passed as CMake compile
definitions. Then configure and build:

```sh
cmake -S . -B build -G Ninja \
  -DPICO_BOARD=pico_w
cmake --build build
```

The firmware image is generated at `build/KCAN-Controller.uf2`. The `build/`
directory is ignored by Git; do not commit local credentials or build caches.

## Build targets

The controller CMake project separates reusable firmware areas into targets:

- `kcan_protocol`: MCU-neutral protocol interfaces and header definitions.
- `kcan_status`: SH1106 status display implementation.
- `kcan_can`: CAN queue, flight snapshot, receive dispatch, and MCP2515 integration.
- `kcan_krpc`: transport, message parsing, RPC client, and vessel stream handling.
- `KCAN-Controller`: Pico W executable that connects the targets.

Joystick axial deadbands are configured by the joystick input module (both
default to `0.05`). The controller's joystick stale-input timeout is
configurable with `JOYSTICK_TIMEOUT_MS` (default `500`).

CAN control RPCs are sent without waiting for their kRPC response, so a slow
or unavailable kRPC server does not block subsequent button and joystick
processing. Setup and stream-management RPCs continue to use response
timeouts.

The controller includes flight, maneuver, resource, navball, and readout
telemetry in every build. The former `KCAN_FEATURE_*` build switches have
been removed; modules can still consume only the frames they need.

The controller re-queries the active vessel when entering Flight from another
scene and after failed vessel setup, so destroyed editor/previous-flight object
IDs are not reused. It retries incomplete vessel setup every two seconds and
checks the scene and active vessel directly every five seconds; a failed
active-vessel stream is restarted without dropping the kRPC connection. A
failed scene check causes the controller to reconnect after its normal
five-second backoff.

## OLED status display

An SH1106-compatible 128x64 I2C OLED displays Wi-Fi state, IP address, kRPC
state, CAN readiness, and network/CAN traffic rates. Rates update every two
seconds: network TCP payload bytes per second and CAN frames per second,
aggregated across receive and transmit traffic. Rates above 999 display as
`MAX`. Connect the display to 3.3 V and GND, SDA to GP4, and SCL to GP5; the
default I2C bus is 0 and the default address is `0x3C`.
Configure `OLED_I2C_BUS`, `OLED_I2C_SDA_PIN`, `OLED_I2C_SCL_PIN`, and
`OLED_I2C_ADDRESS` at CMake configure time to match different wiring or address.
The controller continues to run if the display is not detected.

## Tests

The host-side CAN, kRPC parser and framing, fake-TCP transport, CAN TX/RX,
session-state, control-call generation, vessel stream setup, and byte-stream/RPC
client tests (including timeout, closed-link, and reconnect behavior) can be
run with CMake.
The fake-TCP test exercises the production framing and transport lifecycle;
live lwIP behavior still requires the hardware smoke checklist.

```sh
cmake -S tests -B build-tests -G Ninja \
  -DCMAKE_CXX_FLAGS="-Wall -Wextra"
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

A separate CI job builds the Pico firmware with the Pico SDK and the ARM
toolchain.

The host suite also tests the module cores, navball rendering, and the shared
ESP32 TWAI transport. Module-specific build instructions are in their READMEs.

Before flashing or changing firmware behavior on hardware, use
[docs/hardware-smoke-checklist.md](docs/hardware-smoke-checklist.md).
kRPC capture fixture JSON files are documented in
[tests/fixtures/README.md](tests/fixtures/README.md) and can be validated with:

```sh
python3 scripts/validate_krpc_fixtures.py
```

## API documentation

The [Doxyfile](Doxyfile) generates HTML documentation from the Doxygen-style
source comments, this README, and the guides in `docs/` and module directories.
Install Doxygen, then run from the repository root:

```sh
doxygen Doxyfile
```

Open `build/docs/html/index.html` to browse the generated documentation.
Build output, downloaded dependencies, and generated ESP-IDF files are excluded.

## External component

The MCP2515 driver is included as a Git submodule under
`external/pico-mcp2515` and retains its upstream MIT license.

## Source layout

- `include/kcan/`: CAN protocol reference implementation.
- `include/krpc/`: SDK-neutral wire, message, transport, and RPC client APIs.
- `include/can/`: CAN flight snapshot, periodic signal table, TX/RX
  dispatch, and event hub APIs.
- `features/`, `include/features/`: one class per kRPC feature, routed in
  `session/feature_host.cpp` and configured in `session/vessel_stream_configurator.cpp`.
- `include/session/`: Vessel session and stream manager, resource catalog,
  stream router, and control bridge state and RPC command generation.
- `krpc_stream.cpp`, `krpc_transport.cpp`, `krpc_messages.cpp`,
  `krpc_client.cpp`: Pico kRPC integration and client implementation.
- `VesselSession` owns scene/vessel transitions and stream teardown through
  `StreamOperations`; the kRPC adapter implements the live stream RPCs.
- `can_controller.cpp`, `can_tx.cpp`, `can_rx.cpp`: Pico CAN integration.
- `modules/esp32/`: shared ESP-IDF 6 TWAI transport for the ESP32 modules.
- `modules/`: hardware-independent module cores and their available hardware
  adapters.
- `tests/`: Host-side protocol and refactor tests.
- `docs/`: Protocol, module contract, feature guide, and hardware smoke
  documentation.
