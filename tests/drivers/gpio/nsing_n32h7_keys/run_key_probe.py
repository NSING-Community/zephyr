#!/usr/bin/env python3
# pylint: disable=duplicate-code
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Build, flash and validate control-board KEY1/2/3 and WKUP inputs.

The control board drives KEY1/KEY2/KEY3 (PC0/PC1/PC2, active low) and WKUP
(PA0, active high) through its serial command interface.  The DUT image prints
pin states and EXTI callback counts; this script drives the key sequence and
verifies the PA0/PC0 shared EXTI line-0 conflict behavior.
"""

import argparse
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

ZEPHYR_BASE = Path(__file__).resolve().parents[4]
APP_DIR = Path(__file__).resolve().parent
DEFAULT_BUILD_DIR = Path("/tmp/n32h7-key-probe")
FAULT_RE = re.compile(
    r"ZEPHYR FATAL ERROR|HARD FAULT|MPU FAULT|USAGE FAULT|BUS FAULT|"
    r"ASSERTION FAIL"
)
STATE_RE = re.compile(
    r"KEYPROBE STATE PA0=(-?\d+) PC0=(-?\d+) PC1=(-?\d+) PC2=(-?\d+) "
    r"CB=(\d+),(\d+),(\d+),(\d+)"
)


def run_cmd(cmd, cwd=None):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    subprocess.run(cmd, cwd=cwd, check=True)


class Capture:
    def __init__(self, port):
        import serial

        self.ser = serial.Serial(port, 115200, timeout=0.05)
        self.data = bytearray()
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)

    def start(self):
        time.sleep(0.1)
        self.ser.reset_input_buffer()
        self.thread.start()

    def _run(self):
        try:
            while not self.stop.is_set():
                chunk = self.ser.read(4096)
                if chunk:
                    with self.lock:
                        self.data.extend(chunk)
        except OSError:
            pass

    def text(self):
        with self.lock:
            return self.data.decode("utf-8", errors="replace")

    def since_boot(self):
        text = self.text()
        idx = text.rfind("*** Booting Zephyr OS")
        return text[idx:] if idx >= 0 else text

    def close(self):
        self.stop.set()
        self.thread.join(timeout=1)
        self.ser.close()


class Control:
    def __init__(self, port):
        import serial

        self.ser = serial.Serial(port, 115200, timeout=0.5)

    def send(self, cmd, wait=0.3):
        self.ser.reset_input_buffer()
        self.ser.write((cmd + "\n").encode())
        time.sleep(wait)
        return self.ser.read(512).decode(errors="replace").strip()

    def close(self):
        self.ser.close()


def build_image(build_dir, board):
    west = shutil.which("west")
    if west is None:
        sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
    run_cmd(
        [
            west,
            "build",
            "-b",
            board,
            str(APP_DIR),
            "-d",
            str(build_dir),
            "--pristine",
        ],
        cwd=str(ZEPHYR_BASE.parent),
    )
    image = build_dir / "zephyr" / "zephyr.hex"
    if not image.exists():
        sys.exit(f"missing image: {image}")
    return image


def jlink_flash(image, jlink, device, speed):
    script = f"connect\nr\nh\nerase\nloadfile {image}\nr\ng\nexit\n"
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
        input=script,
        capture_output=True,
        text=True,
        timeout=180,
    )
    if proc.returncode != 0:
        print(proc.stdout[-3000:])
        print(proc.stderr[-3000:], file=sys.stderr)
        sys.exit("J-Link flash failed")


def wait_text(cap, pattern, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if re.search(pattern, cap.since_boot()):
            return True
        time.sleep(0.05)
    return False


def latest_state(cap):
    matches = STATE_RE.findall(cap.since_boot())
    if not matches:
        return None
    return tuple(int(v) for v in matches[-1])


def wait_state(cap, index, expected, timeout=3.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        state = latest_state(cap)
        if state is not None and state[index] == expected:
            return True
        time.sleep(0.05)
    return False


def check_control(cmd, expected, ctl, wait=0.3):
    response = ctl.send(cmd, wait=wait)
    print(f"CTL {cmd} -> {response}")
    return expected in response


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--board", default="n32h787xib7_stb/n32h787/cm7")
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD_DIR))
    parser.add_argument("--serial", default="/dev/ttyACM0")
    parser.add_argument("--ctl-serial", default="/dev/ttyACM1")
    parser.add_argument("--jlink", default="JLinkExe")
    parser.add_argument("--jlink-device", default="N32H787XI_M7")
    parser.add_argument("--jlink-speed", type=int, default=100)
    parser.add_argument("--timeout", type=float, default=20.0)
    args = parser.parse_args()

    build_dir = Path(args.build_dir).resolve()
    image = build_dir / "zephyr" / "zephyr.hex"
    if args.build or not image.exists():
        image = build_image(build_dir, args.board)

    cap = Capture(args.serial)
    ctl = Control(args.ctl_serial)
    ok = True
    cap.start()
    try:
        # ON takes about five seconds to release NRST; wait for completion
        # before sending key commands.
        ok &= check_control("ON", "OK PWR=ON", ctl, wait=6.5)
        ok &= check_control("KEYALL 0", "OK KEYS=UP", ctl, wait=0.5)
        jlink_flash(image, args.jlink, args.jlink_device, args.jlink_speed)

        if not wait_text(cap, r"KEYPROBE PHASE1_READY", args.timeout):
            ok = False
            print("missing KEYPROBE PHASE1_READY")
        if not wait_text(cap, r"KEYPROBE CONFLICT", 2.0):
            ok = False
        else:
            match = re.search(r"KEYPROBE CONFLICT pa0=(-?\d+) pc0=(-?\d+)", cap.since_boot())
            if match is None:
                ok = False
            else:
                print("CONFLICT:", match.group(0))
                ok &= int(match.group(1)) == 0
                ok &= int(match.group(2)) == -16  # -EBUSY

        keys = [
            ("KEY1", "DOWN", "UP", 1, 0, 1),
            ("KEY2", "DOWN", "UP", 2, 0, 1),
            ("KEY3", "DOWN", "UP", 3, 0, 1),
        ]
        for name, down, up, index, pressed, released in keys:
            ok &= check_control(f"{name} 1", f"OK {name}={down}", ctl)
            ok &= wait_state(cap, index, pressed)
            ok &= check_control(f"{name} 0", f"OK {name}={up}", ctl)
            ok &= wait_state(cap, index, released)

        if not wait_text(cap, r"KEYPROBE PHASE1_DONE", 15.0):
            ok = False
        else:
            match = re.search(
                r"KEYPROBE PHASE1_DONE cb1=(\d+) cb2=(\d+) cb3=(\d+)",
                cap.since_boot(),
            )
            if match is None:
                ok = False
            else:
                print("PHASE1:", match.group(0))
                ok &= tuple(int(v) for v in match.groups()) == (2, 2, 2)

        if not wait_text(cap, r"KEYPROBE PHASE2_READY", 5.0):
            ok = False
        ok &= check_control("WKUP 1", "OK WKUP=DOWN", ctl)
        ok &= wait_state(cap, 0, 1)
        ok &= check_control("WKUP 0", "OK WKUP=UP", ctl)
        ok &= wait_state(cap, 0, 0)

        if not wait_text(cap, r"KEYPROBE PHASE2_DONE", 15.0):
            ok = False
        else:
            match = re.search(r"KEYPROBE PHASE2_DONE cb0=(\d+)", cap.since_boot())
            if match is None:
                ok = False
            else:
                print("PHASE2:", match.group(0))
                ok &= int(match.group(1)) == 2

        ok &= wait_text(cap, r"KEYPROBE DONE", 2.0)
        text = cap.since_boot()
        ok &= not bool(FAULT_RE.search(text))
        print("===== DUT console =====")
        print(text)
        print("RESULT:", "PASS" if ok else "FAIL")
        return 0 if ok else 1
    finally:
        ctl.close()
        cap.close()


if __name__ == "__main__":
    sys.exit(main())
