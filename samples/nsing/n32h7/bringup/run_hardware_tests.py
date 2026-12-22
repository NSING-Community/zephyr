#!/usr/bin/env python3
# pylint: disable=duplicate-code
# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Build, flash and validate the N32H7 bring-up and dual-core samples.

The script is the reproducible hardware harness for the sample scenarios that
Twister declares as build-only: N32H78x product bring-up, DCMU mailbox
handshake, CM7 IWDG reset, UART RX burst echo on both consoles, and the
dual_core sample; N32H76x single-core product and IWDG reset.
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
BRINGUP_APP = Path(__file__).resolve().parent
DUAL_CORE_APP = ZEPHYR_BASE / "samples" / "nsing" / "n32h7" / "dual_core"
DEFAULT_BUILD_DIR = Path("/tmp/n32h7-bringup-hw")
H76_BOARD = "n32h76x_stb/n32h76x"
H76_DEFAULT_SERIAL = "/dev/ttyUSB0"
H76_DEFAULT_JLINK_DEVICE = "N32H765II"
FAULT_RE = re.compile(
    r"PROJECT EXECUTION FAILED|ZEPHYR FATAL ERROR|HARD FAULT|MPU FAULT|"
    r"USAGE FAULT|BUS FAULT|ASSERTION FAIL"
)


def run_cmd(cmd, cwd=None, check=True):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    return subprocess.run(cmd, cwd=cwd, check=check)


class Capture:
    def __init__(self, name, port):
        import serial

        self.name = name
        self.port = port
        self.ser = serial.Serial(port, 115200, timeout=0.05)
        self.data = bytearray()
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.error = None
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
        except Exception as exc:  # noqa: BLE001
            self.error = str(exc)

    def text(self):
        with self.lock:
            return self.data.decode("utf-8", errors="replace")

    def since_boot(self):
        text = self.text()
        marker = "*** Booting Zephyr OS"
        idx = text.rfind(marker)
        return text[idx:] if idx >= 0 else text

    def clear(self):
        with self.lock:
            self.data.clear()

    def mark(self):
        with self.lock:
            return len(self.data)

    def text_from(self, mark):
        with self.lock:
            return self.data[mark:].decode("utf-8", errors="replace")

    def wait_for(self, pattern, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if re.search(pattern, self.since_boot()):
                return True
            time.sleep(0.05)
        return False

    def wait_for_boot_count(self, count, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if self.text().count("*** Booting Zephyr OS") >= count:
                return True
            time.sleep(0.05)
        return False

    def write(self, data):
        self.ser.write(data)

    def readline(self, timeout):
        deadline = time.time() + timeout
        buf = bytearray()
        while time.time() < deadline:
            chunk = self.ser.read(1)
            if not chunk:
                continue
            if chunk == b"\n":
                return buf.decode(errors="replace").rstrip("\r")
            buf.extend(chunk)
        return buf.decode(errors="replace").rstrip("\r")

    def close(self):
        self.stop.set()
        self.thread.join(timeout=1)
        self.ser.close()


def build_sysbuild(app, build_dir, cm7_conf=None, cm4_conf=None):
    west = shutil.which("west")
    if west is None:
        sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
    cmd = [
        west,
        "build",
        "-b",
        "n32h787xib7_stb/n32h787/cm7",
        str(app),
        "--sysbuild",
        "-d",
        str(build_dir),
        "--pristine",
    ]
    if cm7_conf or cm4_conf:
        cmd += ["--"]
        if cm7_conf:
            cmd.append(f"-Dbringup_EXTRA_CONF_FILE={cm7_conf}")
        if cm4_conf:
            cmd.append(f"-Dn32h7_cm4_EXTRA_CONF_FILE={cm4_conf}")
    run_cmd(cmd, cwd=str(ZEPHYR_BASE.parent))


def build_single(app, build_dir, board, extra_conf):
    west = shutil.which("west")
    if west is None:
        sys.exit("west is not in PATH; activate the Zephyr virtualenv first")
    cmd = [
        west,
        "build",
        "-b",
        board,
        str(app),
        "-d",
        str(build_dir),
        "--pristine",
        "--",
        f"-DEXTRA_CONF_FILE={extra_conf}",
    ]
    run_cmd(cmd, cwd=str(ZEPHYR_BASE.parent))


def find_single_image(build_dir):
    image = build_dir / "zephyr" / "zephyr.hex"
    if not image.exists():
        sys.exit(f"missing image: {image}")
    return image


def jlink_run(script, jlink, device, speed):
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
        print(proc.stdout[-4000:])
        print(proc.stderr[-4000:], file=sys.stderr)
        sys.exit("J-Link flash failed")


def flash_single_hold(image, jlink, device, speed):
    jlink_run(
        f"connect\nr\nh\nerase\nloadfile {image}\nexit\n",
        jlink,
        device,
        speed,
    )


def flash_single_run(jlink, device, speed):
    jlink_run("connect\nr\ng\nexit\n", jlink, device, speed)


def find_images(build_dir):
    domains = build_dir / "domains.yaml"
    cm7_dir = None
    cm4_dir = None
    if domains.exists():
        text = domains.read_text(encoding="utf-8")
        for name, path in re.findall(r"-\s*name:\s*(\S+)\s*\n\s*build_dir:\s*(\S+)", text):
            if "cm4" in name.lower():
                cm4_dir = Path(path)
            elif cm7_dir is None:
                cm7_dir = Path(path)
    if cm7_dir is None or cm4_dir is None:
        sys.exit(f"cannot locate CM7/CM4 build directories under {build_dir}")
    for d in (cm7_dir, cm4_dir):
        if not (d / "zephyr" / "zephyr.hex").exists():
            sys.exit(f"missing image in {d}")
    return cm7_dir, cm4_dir


def flash_merged(build_dir, cm7_dir, cm4_dir, jlink, device, speed):
    merged = build_dir / "merged.hex"
    run_cmd(
        [
            sys.executable,
            str(ZEPHYR_BASE / "scripts" / "build" / "mergehex.py"),
            "-o",
            str(merged),
            str(cm7_dir / "zephyr" / "zephyr.hex"),
            str(cm4_dir / "zephyr" / "zephyr.hex"),
        ],
        cwd=str(ZEPHYR_BASE),
    )
    cmds = ["connect", "r", "h", "erase", f"loadfile {merged}", "r", "g", "exit"]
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
        sys.exit("J-Link flash failed")


def save_console_logs(build_dir, texts):
    build_dir.mkdir(parents=True, exist_ok=True)
    for name, text in texts.items():
        (build_dir / f"{name.lower()}_console.log").write_text(text, encoding="utf-8")


def check_no_fault(name, text):
    if FAULT_RE.search(text):
        print(f"{name} console reported a fault:")
        print(text)
        return False
    return True


def scenario_product(args, build_dir):
    if args.build:
        build_sysbuild(BRINGUP_APP, build_dir, "uart.conf;cm7_product.conf", "cm4_product.conf")
    cm7_dir, cm4_dir = find_images(build_dir)
    cap7 = Capture("CM7", args.cm7_serial)
    cap4 = Capture("CM4", args.cm4_serial)
    cap7.start()
    cap4.start()
    try:
        if not args.no_flash:
            flash_merged(
                build_dir, cm7_dir, cm4_dir, args.jlink, args.jlink_device, args.jlink_speed
            )
        ok7 = cap7.wait_for(r"Dual-core heartbeat: CM4=[1-9]", args.timeout)
        ok4 = cap4.wait_for(r"N32H7 CM7 bring-up", args.timeout)
        time.sleep(1.0)
    finally:
        cap7.close()
        cap4.close()
    text7 = cap7.since_boot()
    text4 = cap4.since_boot()
    save_console_logs(build_dir, {"cm7": text7, "cm4": text4})
    ok = ok7 and ok4
    ok &= check_no_fault("CM7", text7)
    ok &= check_no_fault("CM4", text4)
    ok &= "N32H7 CM7 bring-up" in text7
    if not ok:
        print("CM7 console:\n" + text7)
        print("CM4 console:\n" + text4)
    print("product: CM7 heartbeat", ok7, "CM4 boot", ok4)
    return ok


def scenario_dcmu(args, build_dir):
    if args.build:
        build_sysbuild(BRINGUP_APP, build_dir, "uart.conf;cm7_dcmu.conf", "cm4_dcmu.conf")
    cm7_dir, cm4_dir = find_images(build_dir)
    cap7 = Capture("CM7", args.cm7_serial)
    cap4 = Capture("CM4", args.cm4_serial)
    cap7.start()
    cap4.start()
    try:
        if not args.no_flash:
            flash_merged(
                build_dir, cm7_dir, cm4_dir, args.jlink, args.jlink_device, args.jlink_speed
            )
        ok7 = cap7.wait_for(r"DCMU shared: CM4 irq-count=1 payload=0x00000001", args.timeout)
        ok4 = cap4.wait_for(r"DCMU mbox: CM4 reply=0", args.timeout)
        time.sleep(0.5)
    finally:
        cap7.close()
        cap4.close()
    text7 = cap7.since_boot()
    text4 = cap4.since_boot()
    save_console_logs(build_dir, {"cm7": text7, "cm4": text4})
    ok = ok7 and ok4
    ok &= check_no_fault("CM7", text7)
    ok &= check_no_fault("CM4", text4)
    if not ok:
        print("CM7 console:\n" + text7)
        print("CM4 console:\n" + text4)
    print("dcmu: CM7 handshake", ok7, "CM4 reply", ok4)
    return ok


def scenario_iwdg_reset(args, build_dir):
    if args.build:
        build_sysbuild(BRINGUP_APP, build_dir, "uart.conf;iwdg_reset_test.conf", "cm4_dual.conf")
    cm7_dir, cm4_dir = find_images(build_dir)
    cap7 = Capture("CM7", args.cm7_serial)
    cap7.start()
    try:
        if not args.no_flash:
            flash_merged(
                build_dir, cm7_dir, cm4_dir, args.jlink, args.jlink_device, args.jlink_speed
            )
        ok = cap7.wait_for(r"IWDG: feed stopped; reset expected", args.timeout)
        if ok:
            ok = cap7.wait_for_boot_count(2, args.timeout)
        time.sleep(1.0)
    finally:
        cap7.close()
    full7 = cap7.text()
    save_console_logs(build_dir, {"cm7": full7})
    last_idx = full7.rfind("*** Booting Zephyr OS")
    last_boot = full7[last_idx:] if last_idx >= 0 else full7
    ok &= "IWDG: feed stopped; reset expected" in full7
    ok &= full7.count("*** Booting Zephyr OS") >= 2
    ok &= "reset cause: IWDG1" in last_boot
    ok &= check_no_fault("CM7", last_boot)
    if not ok:
        print("CM7 console:\n" + full7)
    print("iwdg_reset: IWDG1 reset observed", ok)
    return ok


def scenario_uart_burst(args, build_dir):
    if args.build:
        build_sysbuild(BRINGUP_APP, build_dir, "uart.conf;cm7_product.conf", "cm4_product.conf")
    cm7_dir, cm4_dir = find_images(build_dir)
    cap7 = Capture("CM7", args.cm7_serial)
    cap4 = Capture("CM4", args.cm4_serial)
    cap7.start()
    cap4.start()
    try:
        if not args.no_flash:
            flash_merged(
                build_dir, cm7_dir, cm4_dir, args.jlink, args.jlink_device, args.jlink_speed
            )
        ready7 = cap7.wait_for(r"console: RX interrupt echo enabled", args.timeout)
        ready4 = cap4.wait_for(r"console: RX interrupt echo enabled", args.timeout)
        time.sleep(0.5)
        ok = ready7 and ready4
        for length in (9, 16, 24, 32, 64, 128, 200):
            payload = bytes(0x61 + (i % 26) for i in range(length)).decode()
            for name, cap in (("CM7", cap7), ("CM4", cap4)):
                mark = cap.mark()
                cap.write(payload.encode() + b"\n")
                deadline = time.time() + 5.0
                matched = False
                while time.time() < deadline:
                    if payload in cap.text_from(mark):
                        matched = True
                        break
                    time.sleep(0.05)
                if not matched:
                    print(f"uart_burst: {name} {length}-byte echo failed")
                    ok = False
        text7 = cap7.since_boot()
        text4 = cap4.since_boot()
        save_console_logs(build_dir, {"cm7": text7, "cm4": text4})
        ok &= check_no_fault("CM7", text7)
        ok &= check_no_fault("CM4", text4)
    finally:
        cap7.close()
        cap4.close()
    print("uart_burst: burst echo", ok)
    return ok


def scenario_dual_core(args, build_dir):
    if args.build:
        build_sysbuild(DUAL_CORE_APP, build_dir)
    cm7_dir, cm4_dir = find_images(build_dir)
    cap7 = Capture("CM7", args.cm7_serial)
    cap4 = Capture("CM4", args.cm4_serial)
    cap7.start()
    cap4.start()
    try:
        if not args.no_flash:
            flash_merged(
                build_dir, cm7_dir, cm4_dir, args.jlink, args.jlink_device, args.jlink_speed
            )
        ok7 = cap7.wait_for(r"Releasing the Cortex-M4 image", args.timeout)
        ok4 = cap4.wait_for(r"Hello from the Cortex-M4 image", args.timeout)
        ok4 &= cap4.wait_for(r"Cortex-M4 alive for [1-9] s", args.timeout)
        time.sleep(0.5)
    finally:
        cap7.close()
        cap4.close()
    text7 = cap7.since_boot()
    text4 = cap4.since_boot()
    save_console_logs(build_dir, {"cm7": text7, "cm4": text4})
    ok = ok7 and ok4
    ok &= check_no_fault("CM7", text7)
    ok &= check_no_fault("CM4", text4)
    if not ok:
        print("CM7 console:\n" + text7)
        print("CM4 console:\n" + text4)
    print("dual_core: CM7", ok7, "CM4", ok4)
    return ok


def scenario_h76_product(args, build_dir):
    if args.build:
        build_single(BRINGUP_APP, build_dir, H76_BOARD, "h76_product.conf")
    image = find_single_image(build_dir)
    cap = Capture("H76", args.h76_serial)
    if not args.no_flash:
        flash_single_hold(image, args.jlink, args.h76_jlink_device, args.jlink_speed)
        cap.start()
        flash_single_run(args.jlink, args.h76_jlink_device, args.jlink_speed)
    else:
        cap.start()
    echoed = False
    try:
        ok = cap.wait_for(r"N32H7 CM7 bring-up: GPIOA=ready console=ready", args.timeout)
        ok &= cap.wait_for(r"console: RX interrupt echo enabled", args.timeout)
        ok &= cap.wait_for(r"GPIO LED test: PA2/PA3/PF10", args.timeout)
        if ok:
            payload = "h76_product_echo_42"
            mark = cap.mark()
            cap.write((payload + "\n").encode())
            deadline = time.time() + 5.0
            while time.time() < deadline:
                if payload in cap.text_from(mark):
                    echoed = True
                    break
                time.sleep(0.05)
            ok &= echoed
        time.sleep(0.5)
    finally:
        cap.close()
    text = cap.since_boot()
    save_console_logs(build_dir, {"cm7": text})
    ok &= "GPIO config: PA2=0 PA3=0 PF10=0" in text
    ok &= "GPIO LED test: PA2/PA3/PF10" in text
    ok &= check_no_fault("H76", text)
    if not ok:
        print("H76 console:\n" + text)
    print("h76_product: boot/GPIO", ok, "echo", echoed)
    return ok


def scenario_h76_iwdg_reset(args, build_dir):
    if args.build:
        build_single(
            BRINGUP_APP,
            build_dir,
            H76_BOARD,
            "h76_product.conf;iwdg_reset_test.conf",
        )
    image = find_single_image(build_dir)
    cap = Capture("H76", args.h76_serial)
    if not args.no_flash:
        flash_single_hold(image, args.jlink, args.h76_jlink_device, args.jlink_speed)
        cap.start()
        flash_single_run(args.jlink, args.h76_jlink_device, args.jlink_speed)
    else:
        cap.start()
    try:
        ok = cap.wait_for(r"IWDG: feed stopped; reset expected", args.timeout)
        if ok:
            ok = cap.wait_for_boot_count(2, args.timeout)
        if ok:
            ok = cap.wait_for(r"N32H7 CM7 bring-up: GPIOA=ready console=ready", args.timeout)
        time.sleep(0.5)
    finally:
        cap.close()
    full = cap.text()
    save_console_logs(build_dir, {"cm7": full})
    last_idx = full.rfind("*** Booting Zephyr OS")
    last_boot = full[last_idx:] if last_idx >= 0 else full
    ok &= full.count("*** Booting Zephyr OS") >= 2
    ok &= "IWDG: install=0 setup=0" in last_boot
    ok &= "N32H7 CM7 bring-up: GPIOA=ready console=ready" in last_boot
    ok &= check_no_fault("H76", last_boot)
    if not ok:
        print("H76 console:\n" + full)
    print("h76_iwdg_reset: IWDG1 reset observed", ok)
    return ok


H78X_SCENARIOS = {
    "product": scenario_product,
    "dcmu": scenario_dcmu,
    "iwdg_reset": scenario_iwdg_reset,
    "uart_burst": scenario_uart_burst,
    "dual_core": scenario_dual_core,
}

H76_SCENARIOS = {
    "h76_product": scenario_h76_product,
    "h76_iwdg_reset": scenario_h76_iwdg_reset,
}

SCENARIOS = {**H78X_SCENARIOS, **H76_SCENARIOS}


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument(
        "--scenarios",
        default="product,dual_core",
        help="comma-separated scenarios, 'all' (N32H78x) or 'all_h76' (N32H76x)",
    )
    parser.add_argument("--build-dir", default=str(DEFAULT_BUILD_DIR))
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--no-flash", action="store_true")
    parser.add_argument("--cm7-serial", default="/dev/ttyACM0")
    parser.add_argument("--cm4-serial", default="/dev/ttyUSB0")
    parser.add_argument("--jlink", default="JLinkExe")
    parser.add_argument("--jlink-device", default="N32H787XI_M7")
    parser.add_argument("--jlink-speed", type=int, default=100)
    parser.add_argument("--h76-serial", default=H76_DEFAULT_SERIAL)
    parser.add_argument("--h76-jlink-device", default=H76_DEFAULT_JLINK_DEVICE)
    parser.add_argument("--timeout", type=float, default=30.0)
    args = parser.parse_args()

    if args.scenarios == "all":
        names = list(H78X_SCENARIOS)
    elif args.scenarios == "all_h76":
        names = list(H76_SCENARIOS)
    else:
        names = [s.strip() for s in args.scenarios.split(",") if s.strip()]
    failed = []
    for name in names:
        if name not in SCENARIOS:
            sys.exit(f"unknown scenario: {name}")
        build_dir = Path(args.build_dir) / name
        print(f"===== scenario {name} =====", flush=True)
        if not SCENARIOS[name](args, build_dir):
            failed.append(name)
    print("RESULT:", "PASS" if not failed else f"FAIL {failed}")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
