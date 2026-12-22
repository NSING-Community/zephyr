#!/usr/bin/env python3
# pylint: disable=duplicate-code
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Run the N32H7 pure-logic unit tests with gcov and enforce a baseline.

Hardware-specific register paths are covered by the on-target ztest suites;
this coverage run measures the pure GPIO/pinctrl table, validation, DS encode
and EXTI line-table logic that is shared by every N32H7 build.
"""

import argparse
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ZEPHYR_BASE = HERE.parents[3]
MIN_PURE_LINE_PCT = 95.0


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--out", default="/tmp/tw-unit-n32h7-cov")
    parser.add_argument("--no-run", action="store_true")
    args = parser.parse_args()

    out = Path(args.out)
    if not args.no_run:
        west = shutil.which("west")
        if west is None:
            sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
        subprocess.run(
            [
                west,
                "twister",
                "-p",
                "unit_testing",
                "-T",
                str(HERE),
                "-O",
                str(out),
                "--clobber-output",
                "--coverage",
            ],
            cwd=str(ZEPHYR_BASE.parent),
            check=True,
        )

    gcda = next(out.rglob("main.c.gcda"), None)
    if gcda is None:
        sys.exit(f"no main.c.gcda under {out}")
    gcov_dir = gcda.parent
    proc = subprocess.run(
        ["gcov", "-b", "-o", ".", gcda.name],
        cwd=str(gcov_dir),
        capture_output=True,
        text=True,
        check=True,
    )
    text = proc.stdout
    print(text)
    results = {}
    current = None
    for line in text.splitlines():
        m = re.match(r"File '(.+)'", line)
        if m:
            current = Path(m.group(1)).name
            continue
        m = re.match(r"Lines executed:([0-9.]+)% of (\d+)", line)
        if m and current:
            results[current] = (float(m.group(1)), int(m.group(2)))
    print("Coverage summary:", results)
    required = (
        "n32h7_gpioport_pure.h",
        "n32h7_exti_table_pure.h",
        "n32h7_lock_pure.h",
    )
    ok = True
    for name in required:
        pct, lines = results.get(name, (0.0, 0))
        if pct < MIN_PURE_LINE_PCT:
            print(f"FAIL: {name} line coverage {pct:.2f}% < {MIN_PURE_LINE_PCT:.0f}%")
            ok = False
        else:
            print(f"PASS: {name} line coverage {pct:.2f}% ({lines} lines)")

    # Twister's gcovr JSON is the input consumed by coverage_analysis.py and
    # the Codecov workflow; ensure the pure headers are present there too.
    cov_json = out / "coverage.json"
    if not cov_json.is_file():
        print(f"FAIL: missing Twister coverage JSON: {cov_json}")
        ok = False
    else:
        data = json.loads(cov_json.read_text(encoding="utf-8"))
        covered = {Path(entry["file"]).name for entry in data.get("files", [])}
        for name in required:
            if name not in covered:
                print(f"FAIL: {name} missing from {cov_json}")
                ok = False
            else:
                print(f"PASS: {name} present in Twister coverage JSON")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
