#!/usr/bin/env python3
"""Verify that tracked C++ source, header, and resource files are valid UTF-8."""

from __future__ import annotations

import pathlib
import subprocess
import sys

TARGET_EXTENSIONS = {".cpp", ".h", ".rc"}


def iter_files(argv: list[str]) -> list[pathlib.Path]:
    if argv:
        return [pathlib.Path(arg) for arg in argv]

    result = subprocess.run(
        ["git", "ls-files", "-z", "*.cpp", "*.h", "*.rc"],
        capture_output=True,
        check=True,
    )
    paths: list[pathlib.Path] = []
    for raw in result.stdout.split(b"\x00"):
        if not raw:
            continue
        path = pathlib.Path(raw.decode("utf-8"))
        if path.suffix.lower() in TARGET_EXTENSIONS and path.is_file():
            paths.append(path)
    return sorted(paths)


def check_file(path: pathlib.Path) -> str | None:
    data = path.read_bytes()
    try:
        data.decode("utf-8")
    except UnicodeDecodeError as exc:
        line_no = data[: exc.start].count(b"\n") + 1
        return f"{path}:{line_no}: invalid UTF-8 ({exc})"
    return None


def main(argv: list[str]) -> int:
    files = iter_files(argv)
    if not files:
        print("No target files found to validate.", file=sys.stderr)
        return 1

    errors: list[str] = []
    for path in files:
        err = check_file(path)
        if err:
            errors.append(err)

    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1

    print(f"UTF-8 validation passed for {len(files)} file(s).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
