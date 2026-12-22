# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Validate the Cortex-M4 hardware runner and quiet CM7 companion contract."""

import os
import subprocess
import sys
from pathlib import Path

ZEPHYR_BASE = Path(os.environ.get("ZEPHYR_BASE", Path(__file__).resolve().parents[5]))
RUNNER = ZEPHYR_BASE / "tests" / "drivers" / "gpio" / "nsing_n32h7_cm4" / "run_cm4_test.py"
COMPANION = ZEPHYR_BASE / "tests" / "drivers" / "gpio" / "nsing_n32h7_cm4" / "companion"


def test_cm4_runner_cli():
    proc = subprocess.run(
        [sys.executable, str(RUNNER), "--help"],
        cwd=str(ZEPHYR_BASE),
        capture_output=True,
        text=True,
        timeout=30,
    )
    assert proc.returncode == 0, proc.stderr
    for option in ("--build", "--companion-dir", "--cm4-serial", "--timeout", "--jlink-speed"):
        assert option in proc.stdout, option


def test_cm4_companion_sources():
    for rel in ("CMakeLists.txt", "prj.conf", "src/main.c"):
        path = COMPANION / rel
        assert path.is_file(), path
    prj = (COMPANION / "prj.conf").read_text(encoding="utf-8")
    assert "CONFIG_N32H78X_START_M4=y" in prj
    assert "CONFIG_SERIAL=n" in prj
    assert "CONFIG_CONSOLE=n" in prj
    assert "CONFIG_N32H7_DCMU_LOCK=y" in prj
