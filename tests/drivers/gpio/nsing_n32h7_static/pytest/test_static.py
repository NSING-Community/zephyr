# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Run the N32H7 ELF/source static invariants from Twister."""

import os
import subprocess
from pathlib import Path

import yaml

HERE = Path(__file__).resolve().parent
STATIC_TESTS_YAML = HERE.parent / "tests.yaml"


def _required_applications():
    data = yaml.safe_load(STATIC_TESTS_YAML.read_text(encoding="utf-8"))
    return data["tests"]["drivers.gpio.nsing_n32h7_static"]["required_applications"]


def test_n32h7_static_invariants(required_build_dirs):
    elfs = []
    seen = set()
    for build_dir in required_build_dirs:
        candidates = sorted(Path(build_dir).glob("**/zephyr/zephyr.elf"))
        assert candidates, f"missing ELF under: {build_dir}"
        for elf in candidates:
            if str(elf) in seen:
                continue
            seen.add(str(elf))
            header = elf.read_bytes()[:20]
            machine = int.from_bytes(header[18:20], "little")
            if machine == 40:  # EM_ARM; skip the native_sim helper image
                elfs.append(str(elf))
    required_apps = _required_applications()
    expected_elfs = 0
    for app in required_apps:
        if not str(app["platform"]).startswith("n32h"):
            continue
        expected_elfs += 1
        if app["application"] == "drivers.gpio.nsing_n32h7_dual":
            expected_elfs += 1  # sysbuild adds the CM4 companion ELF
    assert len(elfs) == expected_elfs, (len(elfs), expected_elfs, elfs, required_build_dirs)
    assert any("n32h7_dual_cm4" in elf for elf in elfs), elfs
    for elf in elfs:
        elf_path = Path(elf)
        assert elf_path.with_name("zephyr_pre0.elf").is_file(), elf_path
        assert elf_path.with_name("zephyr.map").is_file(), elf_path

    zephyr_base = Path(os.environ.get("ZEPHYR_BASE", Path(__file__).resolve().parents[5]))
    script = zephyr_base / "tests" / "drivers" / "gpio" / "nsing_n32h7_dual" / "check_static.sh"
    assert script.is_file(), script
    result = subprocess.run(
        ["sh", str(script), *elfs],
        cwd=str(zephyr_base),
        capture_output=True,
        text=True,
    )
    assert result.returncode == 0, result.stdout + result.stderr


def test_check_static_detects_missing_symbols(tmp_path):
    """Negative self-test: a broken ELF must fail the static checks."""
    zephyr_base = Path(os.environ.get("ZEPHYR_BASE", Path(__file__).resolve().parents[5]))
    script = zephyr_base / "tests" / "drivers" / "gpio" / "nsing_n32h7_dual" / "check_static.sh"
    fake_nm = tmp_path / "nm"
    fake_nm.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    fake_nm.chmod(0o755)
    dummy = []
    for name in ("h76.elf", "cm7.elf", "cm4.elf"):
        path = tmp_path / name
        path.write_bytes(b"\x00")
        dummy.append(str(path))
    env = os.environ.copy()
    env["NM"] = str(fake_nm)
    result = subprocess.run(
        ["sh", str(script), *dummy],
        cwd=str(zephyr_base),
        capture_output=True,
        text=True,
        env=env,
    )
    assert result.returncode != 0
    assert "FAIL" in result.stdout + result.stderr


def test_required_applications_cover_n32h7_suites():
    """The static build matrix must keep all N32H7 suites and CM4 targets."""
    apps = {(app["application"], app["platform"]) for app in _required_applications()}
    required = {
        ("drivers.gpio.nsing_n32h7", "n32h76x_stb/n32h76x"),
        ("drivers.gpio.nsing_n32h7", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.gpio.nsing_n32h7.cm7_local_backend", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7_l3", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7_l3", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.pinctrl.nsing_n32h7", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.pinctrl.nsing_n32h7", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.gpio.nsing_n32h7_no_exti", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7_no_exti", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.gpio.nsing_n32h7.filter_bypass", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7.filter_bypass", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.gpio.nsing_n32h7.pod_direct", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7.pod_direct", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.gpio.nsing_n32h7.asserts", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7.asserts", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.gpio.nsing_n32h7.hogs", "n32h787xib7_stb/n32h787/cm7"),
        ("drivers.gpio.nsing_n32h7.hogs", "n32h787xib7_stb/n32h787/cm4"),
        ("drivers.gpio.nsing_n32h7_dual", "n32h787xib7_stb/n32h787/cm7"),
    }
    assert required.issubset(apps), required - apps
