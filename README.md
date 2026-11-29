# KCAN Controller

Firmware for a Raspberry Pi Pico W that connects kRPC vessel data and controls
to a CAN 2.0B bus through an MCP2515 CAN controller.

The CAN wire format, message types, and control mappings are documented in
[docs/can-protocol.md](docs/can-protocol.md).
The MCU-neutral contract for adding independent CAN display and input modules
is in [docs/module-contract.md](docs/module-contract.md).
The first example, a navball module with an ESP-IDF hardware target, is in
[modules/navball/README.md](modules/navball/README.md).

## Requirements

- Raspberry Pi Pico SDK 2.3.1
- CMake and Ninja
- An ARM embedded toolchain supported by the Pico SDK
- A running kRPC server reachable by the Pico W
- The MCP2515 driver submodule (included when cloned recursively)

Set `PICO_SDK_PATH` to the Pico SDK directory, then configure the project with
your local network and kRPC settings:

```sh
cmake -S . -B build -G Ninja \
  -DPICO_BOARD=pico_w \
  -DWIFI_SSID="your-ssid" \
  -DWIFI_PASSWORD="your-password" \
  -DKRPC_HOST="your-krpc-host" \
  -DKRPC_PORT=50000
cmake --build build
```

The firmware image is generated at `build/KCAN-Controller.uf2`. The `build/`
directory is ignored by Git; do not commit local credentials or build caches.

Joystick axial deadbands can be configured with `ROTATION_DEADBAND` and
`TRANSLATION_DEADBAND` (both default to `0.05`). The joystick stale-input
timeout is configurable with `JOYSTICK_TIMEOUT_MS` (default `500`).

## Tests

The host-side CAN protocol tests can be run with:

```sh
c++ -std=c++17 -Iinclude tests/protocol_test.cpp -o /tmp/kcan-protocol-test
/tmp/kcan-protocol-test
```

The navball module stub has a separate host test; see
[modules/navball/README.md](modules/navball/README.md).

## External component

The MCP2515 driver is included as a Git submodule under
`external/pico-mcp2515` and retains its upstream MIT license.
