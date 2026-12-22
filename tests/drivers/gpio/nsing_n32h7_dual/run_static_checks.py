#!/usr/bin/env python3
# pylint: disable=duplicate-code
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Build the N32H76x/N32H78x images and run check_static.sh on the ELFs."""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ZEPHYR_BASE = Path(__file__).resolve().parents[4]
APP_L2 = ZEPHYR_BASE / "tests" / "drivers" / "gpio" / "nsing_n32h7"
CHECK_STATIC = Path(__file__).resolve().parent / "check_static.sh"
DEFAULT_OUT = ZEPHYR_BASE.parent / "build-n32h7-static"


def build(west, board, app, build_dir, extra=None):
    cmd = [west, "build", "-b", board, str(app), "-d", str(build_dir), "--pristine"]
    if extra:
        cmd += ["--"] + extra
    print("+", " ".join(cmd), flush=True)
    subprocess.run(cmd, cwd=str(ZEPHYR_BASE.parent), check=True)


def elf_path(build_dir):
    elf = Path(build_dir) / "zephyr" / "zephyr.elf"
    if not elf.exists():
        sys.exit(f"missing ELF: {elf}")
    return str(elf)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--build-dir", default=str(DEFAULT_OUT))
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--local-backend", action="store_true", default=True)
    parser.add_argument("--no-local-backend", dest="local_backend", action="store_false")
    parser.add_argument("--nm", default=None)
    parser.add_argument("--objdump", default=None)
    args = parser.parse_args()

    out = Path(args.build_dir).resolve()
    h76_dir = out / "h76"
    cm7_dir = out / "cm7"
    cm4_dir = out / "cm4"
    local_dir = out / "cm7_local_backend"

    if args.build:
        west = shutil.which("west")
        if west is None:
            sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
        build(west, "n32h76x_stb/n32h76x", APP_L2, h76_dir)
        build(west, "n32h787xib7_stb/n32h787/cm7", APP_L2, cm7_dir)
        build(west, "n32h787xib7_stb/n32h787/cm4", APP_L2, cm4_dir)
        if args.local_backend:
            build(
                west,
                "n32h787xib7_stb/n32h787/cm7",
                APP_L2,
                local_dir,
                [
                    "-DCONFIG_N32H78X_START_M4=n",
                    "-DCONFIG_N32H7_DCMU_LOCK=n",
                    "-DCONFIG_N32H7_LOCK=y",
                    "-DCONFIG_MBOX=n",
                    "-DCONFIG_MBOX_N32H7_DCMU=n",
                ],
            )

    elfs = [elf_path(h76_dir), elf_path(cm7_dir), elf_path(cm4_dir)]
    if args.local_backend:
        elfs.append(elf_path(local_dir))

    cmd = ["sh", str(CHECK_STATIC)] + elfs
    print("+", " ".join(cmd), flush=True)
    return subprocess.call(cmd, cwd=str(ZEPHYR_BASE))


if __name__ == "__main__":
    sys.exit(main())
