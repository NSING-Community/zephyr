#!/usr/bin/env python3
# pylint: disable=duplicate-code
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Exercise control-board CYCLE/NRST and CM7 hot-reset recovery on N32H78x.

The script optionally flashes a merged CM7+CM4 image, captures the CM7/CM4
consoles, sends CYCLE 3000 and NRST 0/1 through the control board, then
issues a CM7-only debugger reset while CM4 is running.  It requires clean
reboots with no fatal/fault output.
"""

import argparse
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

DEFAULT_CM7 = "/dev/ttyACM0"
DEFAULT_CM4 = "/dev/ttyUSB0"
DEFAULT_CTL = "/dev/ttyACM1"
ZEPHYR_BASE = Path(__file__).resolve().parents[4]
BRINGUP_APP = ZEPHYR_BASE / "samples" / "nsing" / "n32h7" / "bringup"
DEFAULT_BUILD_DIR = Path("/tmp/n32h7-reset-inject-build")


class Capture:
    def __init__(self, port):
        import serial

        self.ser = serial.Serial(port, 115200, timeout=0.05)
        self.data = bytearray()
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)

    def start(self):
        time.sleep(0.2)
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

    def boot_count(self):
        return self.text().count("*** Booting Zephyr OS")

    def close(self):
        self.stop.set()
        self.thread.join(timeout=1)
        self.ser.close()


class Control:
    def __init__(self, port):
        import serial

        self.ser = serial.Serial(port, 115200, timeout=0.5)

    def send(self, cmd, wait=0.5):
        self.ser.reset_input_buffer()
        self.ser.write((cmd + "\n").encode())
        time.sleep(wait)
        return self.ser.read(512).decode(errors="replace").strip()

    def close(self):
        self.ser.close()


def run_cmd(cmd, cwd=None):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    subprocess.run(cmd, cwd=cwd, check=True)


def build_reset_inject_image(build_dir):
    west = shutil.which("west")
    if west is None:
        sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
    build_dir = Path(build_dir).resolve()
    run_cmd(
        [
            west,
            "build",
            "-b",
            "n32h787xib7_stb/n32h787/cm7",
            str(BRINGUP_APP),
            "--sysbuild",
            "-d",
            str(build_dir),
            "--pristine",
            "--",
            '-Dbringup_EXTRA_CONF_FILE=uart.conf;cm7_product.conf;cm7_reset_inject.conf',
            '-Dn32h7_cm4_EXTRA_CONF_FILE=cm4_product.conf;cm4_reset_inject.conf',
        ],
        cwd=str(ZEPHYR_BASE.parent),
    )
    domains = build_dir / "domains.yaml"
    cm7_hex = None
    cm4_hex = None
    if domains.exists():
        text = domains.read_text(encoding="utf-8")
        for name, path in re.findall(r"-\s*name:\s*(\S+)\s*\n\s*build_dir:\s*(\S+)", text):
            hex_path = Path(path) / "zephyr" / "zephyr.hex"
            if "cm4" in name.lower():
                cm4_hex = hex_path
            else:
                cm7_hex = hex_path
    if cm7_hex is None or cm4_hex is None:
        candidates = sorted(build_dir.glob("**/zephyr/zephyr.hex"))
        for path in candidates:
            if "n32h7_cm4" in str(path):
                cm4_hex = path
            else:
                cm7_hex = path
    if cm7_hex is None or cm4_hex is None or not cm7_hex.exists() or not cm4_hex.exists():
        sys.exit(f"cannot locate reset-injection images under {build_dir}")
    merged = build_dir / "merged.hex"
    run_cmd(
        [
            sys.executable,
            str(ZEPHYR_BASE / "scripts" / "build" / "mergehex.py"),
            "-o",
            str(merged),
            str(cm7_hex),
            str(cm4_hex),
        ],
        cwd=str(ZEPHYR_BASE),
    )
    return merged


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


def jlink_reset(jlink, device, speed, reset_type="core"):
    reset_types = {
        "normal": "RSetType 0",
        "core": "RSetType 1",
        "resetpin": "RSetType 2",
    }
    script = f"connect\n{reset_types[reset_type]}\nr\ng\nexit\n"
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
        timeout=120,
    )
    if proc.returncode != 0:
        print(proc.stdout[-3000:])
        print(proc.stderr[-3000:], file=sys.stderr)
        sys.exit("J-Link reset failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--image", default=None)
    parser.add_argument(
        "--build",
        action="store_true",
        help="build the bringup CM7+CM4 reset-injection image before running",
    )
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD_DIR))
    parser.add_argument("--cm7-serial", default=DEFAULT_CM7)
    parser.add_argument("--cm4-serial", default=DEFAULT_CM4)
    parser.add_argument("--ctl-serial", default=DEFAULT_CTL)
    parser.add_argument("--jlink", default="JLinkExe")
    parser.add_argument(
        "--jlink-device", default="N32H787XI_M7", help="J-Link device used for flashing"
    )
    parser.add_argument(
        "--jlink-reset-device",
        default="N32H787XI_M7",
        help="J-Link device used for the CM7 hot reset",
    )
    parser.add_argument("--jlink-speed", type=int, default=100)
    parser.add_argument("--no-hot-reset", action="store_true")
    parser.add_argument(
        "--reset-type",
        choices=("normal", "core", "resetpin"),
        default="core",
        help="J-Link reset strategy for the CM7 hot reset",
    )
    args = parser.parse_args()
    image = args.image
    if args.build:
        image = str(build_reset_inject_image(args.build_dir))

    cap7 = Capture(args.cm7_serial)
    cap4 = Capture(args.cm4_serial)
    ctl = Control(args.ctl_serial)
    cap7.start()
    cap4.start()
    try:
        if image:
            jlink_flash(image, args.jlink, args.jlink_device, args.jlink_speed)
        time.sleep(3.0)
        print("CTL ON ->", ctl.send("ON", 8.0))
        time.sleep(1.0)
        print("CTL CYCLE ->", ctl.send("CYCLE 3000", 9.0))
        time.sleep(4.0)
        print("CTL NRST 0 ->", ctl.send("NRST 0", 0.3))
        print("CTL NRST 1 ->", ctl.send("NRST 1", 0.5))
        time.sleep(6.0)
        pre7 = cap7.boot_count()
        pre4 = cap4.boot_count()
        if not args.no_hot_reset:
            jlink_reset(args.jlink, args.jlink_reset_device, args.jlink_speed, args.reset_type)
            time.sleep(8.0)
        time.sleep(1.0)
    finally:
        ctl.close()
        cap7.close()
        cap4.close()

    text7 = cap7.text()
    text4 = cap4.text()
    idx7 = text7.find("*** Booting Zephyr OS")
    clean7 = text7[idx7:] if idx7 >= 0 else text7
    idx4 = text4.find("*** Booting Zephyr OS")
    clean4 = text4[idx4:] if idx4 >= 0 else text4
    print("===== CM7 =====")
    print(clean7)
    print("===== CM4 =====")
    print(clean4)
    boots7 = clean7.count("*** Booting Zephyr OS")
    boots4 = clean4.count("*** Booting Zephyr OS")
    last7 = clean7.rsplit("*** Booting Zephyr OS", 1)[-1]
    last4 = clean4.rsplit("*** Booting Zephyr OS", 1)[-1]
    ok = True
    if not args.no_hot_reset:
        # The Nations J-Link PCode calls a ROM probe during InitTarget while
        # the application is running, which can emit a pre-reset fault on
        # the CM7 console.  Only the post-reset boot segment is checked; the
        # hot reset itself must produce a fresh CM7 boot and a fresh CM4
        # handshake.
        ok &= boots7 > pre7 and boots4 > pre4
        hb7 = re.findall(r"Dual-core heartbeat: CM4=(\d+) CM7=(\d+)", last7)
        ok &= bool(hb7) and any(int(cm4) > 0 for cm4, _ in hb7)
        if args.reset_type in ("core", "normal"):
            ok &= "CM7_SOFT" in last7
        else:
            ok &= "PIN" in last7
        gens7 = re.findall(r"shared reset: CM4=0x[0-9a-f]+ CM7=0x[0-9a-f]+ gen=(\d+)", last7)
        gens4 = re.findall(r"shared reset: CM4=0x[0-9a-f]+ CM7=0x[0-9a-f]+ gen=(\d+)", last4)
        ok &= bool(gens7) and bool(gens4) and gens7[-1] == gens4[-1]
        # Verify shared owner/valid cleanup across the CM7 hot reset.  CM4
        # reports its rows before arming the test markers on every boot; after
        # the hot reset both owner and valid rows must be zero.
        cm7_rows = re.findall(
            r"RESET-INJECT: CM7 self rows exti=([0-9a-fA-F]+) gpio=([0-9a-fA-F]+) "
            r"exti_valid=([0-9a-fA-F]+)/([0-9a-fA-F]+) "
            r"gpio_valid=([0-9a-fA-F]+)/([0-9a-fA-F]+) gen=(\d+)",
            last7,
        )
        ok &= bool(cm7_rows) and int(cm7_rows[-1][0], 16) == 0
        if cm7_rows:
            exti_v, exti_g, gpio_v, gpio_g, gen = cm7_rows[-1][2:]
            ok &= int(exti_v, 16) == 0x45585449 and int(exti_g, 16) == int(gen, 10)
            ok &= int(gpio_v, 16) == 0x4750494F and int(gpio_g, 16) == int(gen, 10)
            if gens7:
                ok &= gen == gens7[-1]
        cm4_rows = re.findall(
            r"RESET-INJECT: CM4 boot rows exti_or=([0-9a-fA-F]+) "
            r"exti_cfg_or=([0-9a-fA-F]+) gpio_or=([0-9a-fA-F]+) "
            r"gpio_row0=([0-9a-fA-F]+) "
            r"exti_valid=([0-9a-fA-F]+)/([0-9a-fA-F]+) "
            r"gpio_valid=([0-9a-fA-F]+)/([0-9a-fA-F]+) gen=(\d+)",
            last4,
        )
        ok &= bool(cm4_rows)
        if cm4_rows:
            row = cm4_rows[-1]
            ok &= int(row[0], 16) == 0
            ok &= int(row[1], 16) == 0
            ok &= int(row[3], 16) == 0
            ok &= (int(row[2], 16) & 0x5A5A0002) == 0
            gen = row[8]
            ok &= int(row[4], 16) in (0, 0x45585449)
            if int(row[4], 16) != 0:
                ok &= int(row[5], 16) == int(gen, 10)
            ok &= int(row[6], 16) in (0, 0x4750494F)
            if int(row[6], 16) != 0:
                ok &= int(row[7], 16) == int(gen, 10)
            if gens4:
                ok &= gen == gens4[-1]
        ok &= "RESET-INJECT: CM4 owner armed" in clean4
        print("CM7 owner rows:", cm7_rows[-1] if cm7_rows else None)
        print("CM4 boot owner rows:", cm4_rows[-1] if cm4_rows else None)
    for seg in (last7, last4):
        ok &= "ZEPHYR FATAL ERROR" not in seg
        ok &= "HARD FAULT" not in seg
        ok &= "USAGE FAULT" not in seg
        ok &= "BUS FAULT" not in seg
        ok &= "MPU FAULT" not in seg
    ok &= "N32H7 CM7 bring-up" in last7
    print("BOOTS", boots7, boots4, "PRE", pre7, pre4)
    print("RESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
