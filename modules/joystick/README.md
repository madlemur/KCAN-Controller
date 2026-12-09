# KCAN joystick input module

This hardware-independent module core is intended for joystick hardware
integrations. A hardware-specific input loop supplies normalized X/Y/Z samples
to `JoystickInputModule::sample`; the module applies its axial deadband,
encodes a `JoystickEvent` frame, and keeps independent sequence numbers for
rotation and translation. The caller is responsible for sending the returned
frame over CAN. No joystick hardware or CAN driver is included yet.

Configure each stick's deadband in this module's CMake project. Both settings
default to `0.05` and must be in `[0, 1)`:

```sh
cmake -S modules/joystick -B /tmp/kcan-joystick-build \
  -DROTATION_DEADBAND=0.05 \
  -DTRANSLATION_DEADBAND=0.05
cmake --build /tmp/kcan-joystick-build
ctest --test-dir /tmp/kcan-joystick-build --output-on-failure
```

Each axis is independently remapped after deadband so the remaining range
fills `[-1, 1]`. For example, with a deadband of `0.05`, `0.525` maps to `0.5`.
The controller forwards module-produced axes without applying another
deadband.
