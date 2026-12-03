#!/usr/bin/env python3
"""Check that every KCAN_FEATURE_* CMake option is wired up consistently.

Options are discovered from CMakeLists.txt, so adding a feature option needs
no change here. Each one must be passed to the kcan_can and kcan_krpc targets,
guarded in at least one source file, and documented in the README.
"""
from pathlib import Path
import re
import sys

SOURCE_DIRS = ("app", "features", "session", "include", "modules", ".")
SOURCE_SUFFIXES = {".cpp", ".h"}
SKIP_PARTS = {"build", "managed_components", "tests", "pico_sdk_import.cmake"}


def source_files(root):
    seen = set()
    for directory in SOURCE_DIRS:
        base = root / directory
        pattern = "*" if directory == "." else "**/*"
        for path in base.glob(pattern):
            if (path.suffix in SOURCE_SUFFIXES and path not in seen
                    and not SKIP_PARTS & set(path.relative_to(root).parts)):
                seen.add(path)
                yield path


def main():
    root = Path(__file__).resolve().parents[1]
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    readme = (root / "README.md").read_text(encoding="utf-8")
    sources = "\n".join(
        path.read_text(encoding="utf-8") for path in source_files(root))

    options = re.findall(r"^option\((KCAN_FEATURE_\w+)", cmake, re.MULTILINE)
    errors = []
    if not options:
        errors.append("no KCAN_FEATURE_* options found in CMakeLists.txt")

    for option in options:
        for target in ("kcan_can", "kcan_krpc"):
            definition = (
                f"target_compile_definitions({target} PRIVATE {option}=1)")
            if definition not in cmake:
                errors.append(f"{option}: missing {target} compile definition")
        guard = re.compile(
            rf"#\s*(ifdef|ifndef)\s+{option}\b|#\s*(el)?if\b.*\bdefined\(\s*{option}\s*\)")
        if not guard.search(sources):
            errors.append(f"{option}: no source preprocessor guard")
        if option not in readme:
            errors.append(f"{option}: not documented in README.md")

    if errors:
        for error in errors:
            print(f"feature option check failed: {error}", file=sys.stderr)
        return 1

    print(f"feature option check passed ({len(options)} options)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
