#!/usr/bin/env python3
# pylint: disable=duplicate-code
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Build, flash and run the N32H78x CM7+CM4 dual-core test on hardware.

The Cortex-M4 image has no standalone boot mode.  Both images are therefore
merged into one Intel HEX file and programmed through the Cortex-M7 J-Link
access port.  The script captures both consoles (CM7 USART1 and CM4 USART3)
and requires both ztest images to report success.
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
DEFAULT_BUILD_DIR = ZEPHYR_BASE.parent / "build-n32h7-dual"
DEFAULT_APP = Path(__file__).resolve().parent
DEFAULT_JLINK_DEVICE = "N32H787XI_M7"


def find_serial_devices():
    """Return likely console adapters in deterministic order."""
    acm = sorted(Path("/dev").glob("ttyACM*"))
    usb = sorted(Path("/dev").glob("ttyUSB*"))
    return acm, usb


def resolve_serial_args(args):
    acm, usb = find_serial_devices()
    cm7 = args.cm7_serial or os.environ.get("N32H7_CM7_SERIAL")
    cm4 = args.cm4_serial or os.environ.get("N32H7_CM4_SERIAL")
    if cm7 is None:
        if Path("/dev/ttyACM0") in acm:
            cm7 = "/dev/ttyACM0"
        elif acm:
            cm7 = str(acm[0])
        elif usb:
            cm7 = str(usb[0])
    if cm4 is None:
        if Path("/dev/ttyUSB0") in usb and cm7 != "/dev/ttyUSB0":
            cm4 = "/dev/ttyUSB0"
        else:
            candidates = [str(p) for p in acm + usb if str(p) != cm7]
            if candidates:
                cm4 = candidates[0]
    return cm7, cm4


def run_cmd(cmd, cwd=None, check=True):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    return subprocess.run(cmd, cwd=cwd, check=check)


def build_dual(app, build_dir):
    west = shutil.which("west")
    if west is None:
        sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
    run_cmd(
        [
            west,
            "build",
            "-b",
            "n32h787xib7_stb/n32h787/cm7",
            str(app),
            "--sysbuild",
            "-d",
            str(build_dir),
            "--pristine",
        ],
        cwd=str(ZEPHYR_BASE.parent),
    )


def find_images(build_dir):
    domains = build_dir / "domains.yaml"
    cm7_dir = None
    cm4_dir = None
    if domains.exists():
        text = domains.read_text(encoding="utf-8")
        entries = re.findall(r"-\s*name:\s*(\S+)\s*\n\s*build_dir:\s*(\S+)", text)
        for name, path in entries:
            if "cm4" in name.lower():
                cm4_dir = Path(path)
            elif cm7_dir is None:
                cm7_dir = Path(path)
    if cm7_dir is None or cm4_dir is None:
        dirs = sorted(p.parent.parent for p in build_dir.glob("*/zephyr/zephyr.elf"))
        for d in dirs:
            if "cm4" in d.name.lower():
                cm4_dir = d
            elif cm7_dir is None:
                cm7_dir = d
    if cm7_dir is None or cm4_dir is None:
        sys.exit(f"cannot locate CM7/CM4 build directories under {build_dir}")

    cm7_hex = cm7_dir / "zephyr" / "zephyr.hex"
    cm4_hex = cm4_dir / "zephyr" / "zephyr.hex"
    cm7_elf = cm7_dir / "zephyr" / "zephyr.elf"
    cm4_elf = cm4_dir / "zephyr" / "zephyr.elf"
    for path in (cm7_hex, cm4_hex, cm7_elf, cm4_elf):
        if not path.exists():
            sys.exit(f"missing build artifact: {path}")
    return cm7_dir, cm4_dir, cm7_hex, cm4_hex, cm7_elf, cm4_elf


def merge_images(build_dir, cm7_hex, cm4_hex):
    merged = build_dir / "n32h7_dual_merged.hex"
    mergehex = ZEPHYR_BASE / "scripts" / "build" / "mergehex.py"
    run_cmd(
        [
            sys.executable,
            str(mergehex),
            "-o",
            str(merged),
            str(cm7_hex),
            str(cm4_hex),
        ],
        cwd=str(ZEPHYR_BASE),
    )
    return merged


def jlink_flash(merged_hex, jlink, device, speed):
    cmds = [
        "connect",
        "r",
        "h",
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
        import serial  # pyserial

        self.ser = serial.Serial(self.port, 115200, timeout=0.05)
        time.sleep(0.1)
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
        """Return console text from the most recent boot banner onward.

        Adapters and host tty buffers can still hold output from an earlier
        run (for example a stale fault dump) when capture starts.  Only text
        after the latest boot banner belongs to this run.
        """
        text = self.text()
        marker = "*** Booting Zephyr OS"
        idx = text.rfind(marker)
        if idx < 0:
            return ""
        return text[idx:]

    def close(self):
        self.stop.set()
        if self.thread is not None:
            self.thread.join(timeout=1)
        if self.ser is not None:
            self.ser.close()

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
    parser.add_argument(
        "--build", action="store_true", help="build the dual-core sysbuild before running"
    )
    parser.add_argument("--no-flash", action="store_true")
    parser.add_argument("--cm7-serial", default=None)
    parser.add_argument("--cm4-serial", default=None)
    parser.add_argument("--jlink", default="JLinkExe")
    parser.add_argument("--jlink-device", default=DEFAULT_JLINK_DEVICE)
    parser.add_argument("--jlink-speed", type=int, default=100)
    parser.add_argument("--timeout", type=float, default=360.0)
    parser.add_argument(
        "--allow-missing-cm4",
        action="store_true",
        help="run with CM7 console only (CM4 still flashed)",
    )
    args = parser.parse_args()

    build_dir = Path(args.build_dir).resolve()
    if args.build:
        build_dual(Path(args.app).resolve(), build_dir)
    cm7_dir, cm4_dir, cm7_hex, cm4_hex, _cm7_elf, _cm4_elf = find_images(build_dir)
    print(f"CM7 build: {cm7_dir}")
    print(f"CM4 build: {cm4_dir}")

    cm7_port, cm4_port = resolve_serial_args(args)
    if not cm7_port:
        sys.exit("CM7 serial port not found; pass --cm7-serial")
    if not cm4_port and not args.allow_missing_cm4:
        sys.exit("CM4 serial port not found; pass --cm4-serial or --allow-missing-cm4")
    print(f"CM7 serial: {cm7_port}; CM4 serial: {cm4_port or '<disabled>'}")

    merged = merge_images(build_dir, cm7_hex, cm4_hex)

    captures = [SerialCapture("CM7", cm7_port)]
    if cm4_port:
        captures.append(SerialCapture("CM4", cm4_port))
    for cap in captures:
        cap.start()
    try:
        if not args.no_flash:
            jlink_flash(merged, args.jlink, args.jlink_device, args.jlink_speed)
        results = {}
        for cap in captures:
            ok = cap.wait_for(
                [
                    r"PROJECT EXECUTION SUCCESSFUL",
                    r"PROJECT EXECUTION FAILED",
                    r"ZEPHYR FATAL ERROR",
                ],
                args.timeout,
            )
            if not ok and not cap.error:
                print(f"TIMEOUT waiting for {cap.name} console", file=sys.stderr)
        for cap in captures:
            results[cap.name] = analyze(cap.name, cap.since_boot())
        log_dir = build_dir
        for cap in captures:
            (log_dir / f"{cap.name.lower()}_console.log").write_text(
                cap.since_boot(), encoding="utf-8"
            )
        passed = all(results.values()) and len(results) == len(captures)
        print("RESULT:", "PASS" if passed else "FAIL")
        return 0 if passed else 1
    finally:
        for cap in captures:
            cap.close()


if __name__ == "__main__":
    sys.exit(main())
