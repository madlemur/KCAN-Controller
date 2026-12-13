#!/usr/bin/env python3
import json
import sys
from pathlib import Path


def fail(message):
    """Write a validation error to stderr and return the failure exit code."""
    print(f"fixture validation failed: {message}", file=sys.stderr)
    return 1


def validate(path):
    """Check one fixture JSON file and return zero on success or one on error.

    Reports the first detected error to stderr. Checks fixture metadata and hex
    syntax, not the meaning of the encoded kRPC messages. A non-object
    top-level JSON value is not handled.
    """
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        return fail(f"{path}: {error}")

    if document.get("version") != 1:
        return fail(f"{path}: unsupported fixture version")

    fixtures = document.get("fixtures")
    if not isinstance(fixtures, list) or not fixtures:
        return fail(f"{path}: fixtures must be a non-empty list")

    names = set()
    kinds = {"client", "server", "stream-update"}
    for fixture in fixtures:
        if not isinstance(fixture, dict):
            return fail(f"{path}: fixture must be an object")
        name = fixture.get("name")
        kind = fixture.get("kind")
        hex_value = fixture.get("hex")
        if not isinstance(name, str) or not name:
            return fail(f"{path}: fixture name is required")
        if name in names:
            return fail(f"{path}: duplicate fixture name '{name}'")
        names.add(name)
        if kind not in kinds:
            return fail(f"{path}: invalid kind '{kind}' for '{name}'")
        if not isinstance(hex_value, str) or not hex_value:
            return fail(f"{path}: hex is required for '{name}'")
        if len(hex_value) % 2 != 0:
            return fail(f"{path}: hex length must be even for '{name}'")
        try:
            bytes.fromhex(hex_value)
        except ValueError as error:
            return fail(f"{path}: invalid hex for '{name}': {error}")

    return 0


if __name__ == "__main__":
    paths = [Path(argument) for argument in sys.argv[1:]]
    if not paths:
        paths = list(Path("tests/fixtures").glob("*.json"))
    if not paths:
        return_value = fail("no fixture JSON files found")
    else:
        return_value = 0
        for fixture_path in paths:
            result = validate(fixture_path)
            if result != 0:
                return_value = result
    raise SystemExit(return_value)
