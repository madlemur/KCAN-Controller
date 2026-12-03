#!/usr/bin/env python3
from pathlib import Path
import sys


def main():
    root = Path(__file__).resolve().parents[1]
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    source = (root / "session" / "vessel_stream_configurator.cpp").read_text(encoding="utf-8")
    can_source = (root / "can_controller.cpp").read_text(encoding="utf-8")

    options = {
        "KCAN_FEATURE_FLIGHT_TELEMETRY": "Flight telemetry",
        "KCAN_FEATURE_MANEUVER_TELEMETRY": "Maneuver telemetry",
        "KCAN_FEATURE_RESOURCE_STREAMS": "Resource streams",
    }

    errors = []
    for option, label in options.items():
        if f"option({option}" not in cmake:
            errors.append(f"{label}: missing CMake option declaration")
        if f"target_compile_definitions(kcan_krpc PRIVATE {option}=1)" not in cmake:
            errors.append(f"{label}: missing CMake compile definition")
        if f"#ifdef {option}" not in source:
            errors.append(f"{label}: missing source preprocessor guard")
        if option in (
            "KCAN_FEATURE_FLIGHT_TELEMETRY",
            "KCAN_FEATURE_MANEUVER_TELEMETRY",
        ) and f"#ifdef {option}" not in can_source:
            errors.append(f"{label}: missing CAN transmission preprocessor guard")
        if option in (
            "KCAN_FEATURE_FLIGHT_TELEMETRY",
            "KCAN_FEATURE_MANEUVER_TELEMETRY",
        ) and f"target_compile_definitions(kcan_can PRIVATE {option}=1)" not in cmake:
            errors.append(f"{label}: missing kcan_can compile definition")

    if errors:
        for error in errors:
            print(f"feature option check failed: {error}", file=sys.stderr)
        return 1

    print("feature option check passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
