#!/usr/bin/env python3
import json
import sys
from pathlib import Path

FORBIDDEN = (
    "WIFI_PASSWORD",
    "WIFI_SSID",
    "KRPC_HOST",
)


def main():
    """Check compile commands for forbidden macro names and report the result.

    Returns zero if no names are found or the metadata file is absent, and one
    on a read/JSON error or match. Matching is substring-based; structurally
    invalid JSON entries are not handled.
    """
    root = Path(__file__).resolve().parents[1]
    compile_commands = root / "build" / "compile_commands.json"
    if not compile_commands.exists():
        print("compile metadata check skipped: build/compile_commands.json missing")
        return 0

    try:
        entries = json.loads(compile_commands.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        print(f"compile metadata check failed: {error}", file=sys.stderr)
        return 1

    offenders = []
    for entry in entries:
        command = entry.get("command") or entry.get("arguments")
        text = command if isinstance(command, str) else " ".join(command or [])
        for name in FORBIDDEN:
            if name in text:
                offenders.append((entry.get("file", "<unknown>"), name))

    if offenders:
        for file_name, name in offenders:
            print(f"compile metadata contains forbidden macro: {name} in {file_name}",
                  file=sys.stderr)
        return 1

    print("compile metadata check passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
