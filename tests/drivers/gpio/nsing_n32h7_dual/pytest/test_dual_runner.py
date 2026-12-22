# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Validate the dual-core hardware and reset-injection runner contracts."""

import os
import subprocess
import sys
from pathlib import Path

ZEPHYR_BASE = Path(os.environ.get("ZEPHYR_BASE", Path(__file__).resolve().parents[5]))
DUAL_DIR = ZEPHYR_BASE / "tests" / "drivers" / "gpio" / "nsing_n32h7_dual"

RUNNERS = {
    "run_dual_test.py": ("--build", "--cm7-serial", "--cm4-serial", "--timeout", "--jlink-speed"),
    "run_reset_inject.py": (
        "--image",
        "--cm7-serial",
        "--cm4-serial",
        "--ctl-serial",
        "--jlink-reset-device",
        "--reset-type",
    ),
}


def test_dual_runners_cli():
    for name, options in RUNNERS.items():
        script = DUAL_DIR / name
        assert script.is_file(), script
        proc = subprocess.run(
            [sys.executable, str(script), "--help"],
            cwd=str(ZEPHYR_BASE),
            capture_output=True,
            text=True,
            timeout=30,
        )
        assert proc.returncode == 0, proc.stderr
        for option in options:
            assert option in proc.stdout, (name, option)


def test_dual_sysbuild_assets():
    for rel in ("CMakeLists.txt", "prj.conf", "Kconfig.sysbuild", "sysbuild.cmake", "cm4/prj.conf"):
        assert (DUAL_DIR / rel).is_file(), rel
