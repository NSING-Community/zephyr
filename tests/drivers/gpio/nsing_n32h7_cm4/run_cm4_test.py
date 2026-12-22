#!/usr/bin/env python3
# pylint: disable=duplicate-code
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Build, flash and run a Cortex-M4 test image with a Cortex-M7 companion.

The Cortex-M4 has no standalone boot path on N32H78x.  This harness builds
the quiet CM7 companion (releases CM4 and provides the DCMU global-lock
manager), builds the CM4 test image, merges both HEX files and programs the
merged image through the CM7 J-Link access port.  It captures the CM4 console
and requires the ztest suite to report success.
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

ZEPHYR_BASE = Path(__file__).resolve().parents[4]
DEFAULT_APP = ZEPHYR_BASE / "tests" / "drivers" / "gpio" / "nsing_n32h7"
DEFAULT_COMPANION = Path(__file__).resolve().parent / "companion"
DEFAULT_BUILD_DIR = Path("/tmp/n32h7-cm4-build")
DEFAULT_CM4_BOARD = "n32h787xib7_stb/n32h787/cm4"
DEFAULT_CM7_BOARD = "n32h787xib7_stb/n32h787/cm7"


def run_cmd(cmd, cwd=None, check=True):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    return subprocess.run(cmd, cwd=cwd, check=check)


def build_image(west, board, app_dir, build_dir, west_args):
    cmd = [west, "build", "-b", board, str(app_dir), "-d", str(build_dir), "--pristine"]
    if west_args:
        cmd += ["--"] + list(west_args)
    run_cmd(cmd, cwd=str(ZEPHYR_BASE.parent))


def merge_images(merged, companion_hex, cm4_hex):
    mergehex = ZEPHYR_BASE / "scripts" / "build" / "mergehex.py"
    run_cmd(
        [
            sys.executable,
            str(mergehex),
            "-o",
            str(merged),
            str(companion_hex),
            str(cm4_hex),
        ],
        cwd=str(ZEPHYR_BASE),
    )


def jlink_flash(merged_hex, jlink, device, speed):
    cmds = [
        "connect",
        "r",
        "h",
        "erase",
        f"loadfile {merged_hex}",
        "r",
        "g",
        "exit",
    ]
    proc = subprocess.run(
        [
            jlink,
            "-NoGui",
            "1",
            "-if",
            "SWD",
            "-speed",
            str(speed),
            "-device",
            device,
            "-AutoConnect",
            "1",
            "-ExitOnError",
            "1",
        ],
        input="\n".join(cmds) + "\n",
        capture_output=True,
        text=True,
        timeout=180,
    )
    if proc.returncode != 0:
        print(proc.stdout[-4000:])
        print(proc.stderr[-4000:], file=sys.stderr)
        sys.exit(f"J-Link flash failed (rc={proc.returncode})")


class SerialCapture:
    def __init__(self, name, port):
        self.name = name
        self.port = port
        self.data = bytearray()
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.error = None
        self.ser = None
        self.thread = None

    def start(self):
        import serial

        self.ser = serial.Serial(self.port, 115200, timeout=0.05)
        time.sleep(0.2)
        self.ser.reset_input_buffer()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        try:
            while not self.stop.is_set():
                chunk = self.ser.read(4096)
                if chunk:
                    with self.lock:
                        self.data.extend(chunk)
        except Exception as exc:  # noqa: BLE001
            self.error = str(exc)

    def text(self):
        with self.lock:
            return self.data.decode("utf-8", errors="replace")

    def since_boot(self):
        text = self.text()
        marker = "*** Booting Zephyr OS"
        idx = text.rfind(marker)
        if idx < 0:
            return ""
        return text[idx:]

    def wait_for(self, patterns, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            text = self.since_boot()
            for pat in patterns:
                if re.search(pat, text):
                    return True
            if self.error:
                return False
            time.sleep(0.1)
        return False

    def close(self):
        self.stop.set()
        if self.thread is not None:
            self.thread.join(timeout=1)
        if self.ser is not None:
            self.ser.close()


def analyze(name, text):
    success = "PROJECT EXECUTION SUCCESSFUL" in text
    fail_pat = re.compile(
        r"(PROJECT EXECUTION FAILED|FAIL - |ASSERTION FAIL|ZEPHYR FATAL ERROR|"
        r"HARD FAULT|MPU FAULT|USAGE FAULT|BUS FAULT|Faulting instruction)"
    )
    failed = bool(fail_pat.search(text))
    print(f"===== {name} console ({len(text)} bytes) =====")
    print(text)
    return success and not failed


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--app", default=str(DEFAULT_APP))
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD_DIR))
    parser.add_argument("--companion-dir", default=str(DEFAULT_COMPANION))
    parser.add_argument("--companion-build-dir", default=None)
    parser.add_argument("--board", default=DEFAULT_CM4_BOARD)
    parser.add_argument("--companion-board", default=DEFAULT_CM7_BOARD)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--no-build", action="store_true")
    parser.add_argument(
        "--west-arg", action="append", default=[], help="extra west build argument after --"
    )
    parser.add_argument(
        "--extra-config",
        action="append",
        default=[],
        help="extra Kconfig assignment, e.g. CONFIG_ASSERT=y",
    )
    parser.add_argument(
        "--extra-overlay", action="append", default=[], help="extra DTC overlay file path"
    )
    parser.add_argument("--no-flash", action="store_true")
    parser.add_argument("--cm4-serial", default=None)
    parser.add_argument("--cm7-serial", default=None)
    parser.add_argument("--jlink", default="JLinkExe")
    parser.add_argument("--jlink-device", default="N32H787XI_M7")
    parser.add_argument("--jlink-speed", type=int, default=100)
    parser.add_argument("--timeout", type=float, default=180.0)
    args = parser.parse_args()

    build_dir = Path(args.build_dir).resolve()
    companion_dir = Path(args.companion_dir).resolve()
    companion_build = (
        Path(args.companion_build_dir).resolve()
        if args.companion_build_dir
        else build_dir / "companion"
    )
    app_build = build_dir / "app"
    west_args = list(args.west_arg)
    if args.extra_overlay:
        west_args.append("-DEXTRA_DTC_OVERLAY_FILE=" + ";".join(args.extra_overlay))
    if args.extra_config:
        conf = build_dir / "extra.conf"
        build_dir.mkdir(parents=True, exist_ok=True)
        conf.write_text("\n".join(args.extra_config) + "\n", encoding="utf-8")
        west_args.append(f"-DEXTRA_CONF_FILE={conf}")

    if args.build and not args.no_build:
        west = shutil.which("west")
        if west is None:
            sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
        build_image(west, args.companion_board, companion_dir, companion_build, [])
        build_image(west, args.board, Path(args.app).resolve(), app_build, west_args)

    companion_hex = companion_build / "zephyr" / "zephyr.hex"
    cm4_hex = app_build / "zephyr" / "zephyr.hex"
    for path in (companion_hex, cm4_hex):
        if not path.exists():
            sys.exit(f"missing build artifact: {path}")

    merged = build_dir / "n32h7_cm4_merged.hex"
    merge_images(merged, companion_hex, cm4_hex)

    cm4_port = args.cm4_serial or os.environ.get("N32H7_CM4_SERIAL")
    if cm4_port is None:
        usb = sorted(Path("/dev").glob("ttyUSB*"))
        cm4_port = str(usb[0]) if usb else None
    if cm4_port is None:
        sys.exit("CM4 serial port not found; pass --cm4-serial")
    cm7_port = args.cm7_serial or os.environ.get("N32H7_CM7_SERIAL")
    print(f"CM4 serial: {cm4_port}; CM7 serial: {cm7_port or '<disabled>'}")
    print(f"CM4 image: {cm4_hex}")

    captures = [SerialCapture("CM4", cm4_port)]
    if cm7_port:
        captures.append(SerialCapture("CM7", cm7_port))
    for cap in captures:
        cap.start()
    try:
        if not args.no_flash:
            jlink_flash(merged, args.jlink, args.jlink_device, args.jlink_speed)
        captures[0].wait_for(
            [r"PROJECT EXECUTION SUCCESSFUL", r"PROJECT EXECUTION FAILED", r"ZEPHYR FATAL ERROR"],
            args.timeout,
        )
        results = {}
        for cap in captures:
            text = cap.since_boot()
            (build_dir / f"{cap.name.lower()}_console.log").write_text(text, encoding="utf-8")
            if cap is captures[0]:
                results[cap.name] = analyze(cap.name, text)
            else:
                # The CM7 companion has its console disabled by design; keep
                # its capture for diagnostics but do not require a ztest
                # success marker from it.
                print(f"===== {cap.name} companion console ({len(text)} bytes) =====")
                if text:
                    print(text)
                results[cap.name] = "ZEPHYR FATAL ERROR" not in text and "HARD FAULT" not in text
        passed = all(results.values()) and len(results) == len(captures)
        print("RESULT:", "PASS" if passed else "FAIL")
        return 0 if passed else 1
    finally:
        for cap in captures:
            cap.close()


if __name__ == "__main__":
    sys.exit(main())
