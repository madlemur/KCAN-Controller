#!/usr/bin/env python3
"""Prepare nested README files as Doxygen pages without changing their sources."""

import pathlib
import re
import sys


ROOT = pathlib.Path(__file__).resolve().parents[1]
path = pathlib.Path(sys.argv[1]).resolve()
content = path.read_text(encoding="utf-8")

if path.name == "README.md" and path != ROOT / "README.md":
    relative_directory = path.parent.relative_to(ROOT)
    page_id = "_".join(relative_directory.parts)
    lines = content.splitlines()
    heading = re.match(r"^#\s+(.+)$", lines[0]) if lines else None
    if heading:
        content = f"\\page {page_id} {heading.group(1)}\n\n"
        content += "\n".join(lines[1:])

sys.stdout.write(content)
