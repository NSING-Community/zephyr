# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Validate the repository hardware runner scripts and their CLI contracts.

The N32H7 CM4/dual-core/board-reset suites require physical hardware and are
executed by the repository runner scripts (rather than by Twister's ztest
harness).  This pytest scenario keeps their declarations in ``tests.yaml``
and checks that the scripts remain runnable with the documented build,
serial, timeout and reset options.
"""

import ast
import contextlib
import os
import subprocess
import sys
from pathlib import Path

ZEPHYR_BASE = Path(os.environ.get("ZEPHYR_BASE", Path(__file__).resolve().parents[5]))

RUNNERS = {
    "tests/drivers/gpio/nsing_n32h7_dual/run_dual_test.py": (
        "--build",
        "--cm7-serial",
        "--cm4-serial",
        "--timeout",
        "--jlink-speed",
    ),
    "tests/drivers/gpio/nsing_n32h7_dual/run_reset_inject.py": (
        "--image",
        "--cm7-serial",
        "--cm4-serial",
        "--ctl-serial",
        "--jlink-reset-device",
        "--reset-type",
    ),
    "tests/drivers/gpio/nsing_n32h7_cm4/run_cm4_test.py": (
        "--build",
        "--companion-dir",
        "--cm4-serial",
        "--timeout",
        "--jlink-speed",
    ),
    "samples/nsing/n32h7/bringup/run_hardware_tests.py": (
        "--build",
        "--scenarios",
        "--cm7-serial",
        "--cm4-serial",
        "--h76-serial",
        "--h76-jlink-device",
        "--timeout",
        "--jlink-speed",
    ),
    "tests/drivers/gpio/nsing_n32h7_keys/run_key_probe.py": (
        "--build",
        "--board",
        "--build-dir",
        "--serial",
        "--ctl-serial",
        "--timeout",
        "--jlink-speed",
    ),
}


def test_hardware_runner_cli_contracts():
    for rel, options in RUNNERS.items():
        script = ZEPHYR_BASE / rel
        assert script.is_file(), f"missing hardware runner: {script}"
        proc = subprocess.run(
            [sys.executable, str(script), "--help"],
            cwd=str(ZEPHYR_BASE),
            capture_output=True,
            text=True,
            timeout=30,
        )
        assert proc.returncode == 0, f"{rel} --help failed: {proc.stderr}"
        for opt in options:
            assert opt in proc.stdout, f"{rel} missing CLI option {opt}"


def test_bringup_uart_pytest_and_conf_mapping():
    bringup = ZEPHYR_BASE / "samples" / "nsing" / "n32h7" / "bringup"
    uart_test = bringup / "pytest" / "test_uart_rx_burst.py"
    assert uart_test.is_file(), uart_test
    source = uart_test.read_text(encoding="utf-8")
    assert "def test_console_rx_burst" in source
    compile(source, str(uart_test), "exec")
    constants = {}
    for node in ast.parse(source).body:
        if (
            isinstance(node, ast.Assign)
            and len(node.targets) == 1
            and isinstance(node.targets[0], ast.Name)
        ):
            with contextlib.suppress(ValueError, TypeError):
                constants[node.targets[0].id] = ast.literal_eval(node.value)
    assert constants["BURST_LENGTHS"] == (9, 16, 24, 32, 64, 128, 200)
    assert constants["ECHO_READY"] == "console: RX interrupt echo enabled"

    for name in (
        "cm7_dual.conf",
        "cm4_dual.conf",
        "cm7_quiet.conf",
        "cm7_recovery.conf",
        "cm7_product.conf",
        "cm4_product.conf",
        "cm7_dcmu.conf",
        "cm4_dcmu.conf",
        "h76_product.conf",
        "iwdg_reset_test.conf",
    ):
        assert (bringup / name).is_file(), f"missing bringup conf: {name}"
    tests_yaml = (bringup / "tests.yaml").read_text(encoding="utf-8")
    assert "run_hardware_tests.py" in tests_yaml
    assert "test_uart_rx_burst.py" in tests_yaml
    for scenario in (
        "cm7.dual",
        "cm4.dual",
        "cm7.quiet",
        "cm7.recovery",
        "cm7.reset_inject",
        "cm4.reset_inject",
        "h76.single",
        "h76.iwdg_reset",
        "uart_rx_burst.pytest",
    ):
        assert f"sample.nsing.n32h7.bringup.{scenario}" in tests_yaml
    assert "pytest_root:" in tests_yaml
    assert "pytest/test_uart_rx_burst.py" in tests_yaml
    runner = (bringup / "run_hardware_tests.py").read_text(encoding="utf-8")
    assert "console: RX interrupt echo enabled" in runner
    assert "(9, 16, 24, 32, 64, 128, 200)" in runner
    assert "scenario_dual_core" in runner
    assert "scenario_h76_product" in runner
    assert "scenario_h76_iwdg_reset" in runner
    assert "h76_product.conf;iwdg_reset_test.conf" in runner
    assert "n32h76x_stb/n32h76x" in runner
    assert "N32H765II" in runner
    assert "/dev/ttyUSB0" in runner


def test_coverage_pipeline_declarations():
    unit_dir = ZEPHYR_BASE / "tests" / "unit" / "nsing" / "n32h7_gpio_exti"
    tests_yaml = (unit_dir / "tests.yaml").read_text(encoding="utf-8")
    assert "unit.nsing.n32h7_gpio_exti.coverage" in tests_yaml
    assert "CONFIG_COVERAGE=y" in tests_yaml
    runner = (unit_dir / "run_coverage.py").read_text(encoding="utf-8")
    assert '"--coverage"' in runner
    for header in (
        "n32h7_gpioport_pure.h",
        "n32h7_exti_table_pure.h",
        "n32h7_lock_pure.h",
    ):
        assert header in runner
    readme = (unit_dir / "README.rst").read_text(encoding="utf-8")
    assert "coverage_analysis.py" in readme
    assert "codecov.yaml" in readme
    maintainers = (ZEPHYR_BASE / "MAINTAINERS.yml").read_text(encoding="utf-8")
    assert "unit.nsing.n32h7_gpio_exti.coverage" in maintainers
    codecov = (ZEPHYR_BASE / ".github" / "workflows" / "codecov.yaml").read_text(encoding="utf-8")
    assert "unit_testing" in codecov
    assert "--coverage" in codecov


def test_metadata_and_maintainers_coverage():
    import yaml

    maintainers = yaml.safe_load((ZEPHYR_BASE / "MAINTAINERS.yml").read_text(encoding="utf-8"))
    n32h7 = maintainers["Nations N32H7 Platforms"]
    tests = set(n32h7["tests"])
    for required in (
        "drivers.gpio.nsing_n32h7_cm4.runner",
        "drivers.gpio.nsing_n32h7_dual.hw_runner",
        "drivers.gpio.nsing_n32h7_keys",
        "drivers.gpio.build.n32h7",
        "drivers.pinctrl.build.n32h7",
        "drivers.clock_control.build.n32h7",
        "drivers.build_all.mbox.n32h7",
        "drivers.watchdog.build.n32h7",
        "drivers.uart.build.n32h7",
        "drivers.interrupt_controller.common.n32h7_exti.build",
    ):
        assert required in tests, required
    files = n32h7["files"]
    for required in (
        "tests/drivers/build_all/pinctrl/",
        "tests/drivers/build_all/clock_control/",
        "tests/drivers/build_all/mbox/n32h7.overlay",
        "tests/drivers/build_all/watchdog/boards/*n32h7*",
        "tests/drivers/build_all/uart/n32h7.overlay",
        "tests/drivers/build_all/interrupt_controller/common/n32h7.overlay",
        "tests/drivers/gpio/nsing_n32h7_keys/",
    ):
        assert required in files, required

    yaml_files = [
        "tests/drivers/gpio/nsing_n32h7/tests.yaml",
        "tests/drivers/gpio/nsing_n32h7_l3/tests.yaml",
        "tests/drivers/gpio/nsing_n32h7_dual/tests.yaml",
        "tests/drivers/gpio/nsing_n32h7_no_exti/tests.yaml",
        "tests/drivers/gpio/nsing_n32h7_int_min/tests.yaml",
        "tests/drivers/gpio/nsing_n32h7_cm4/tests.yaml",
        "tests/drivers/gpio/nsing_n32h7_keys/tests.yaml",
        "tests/drivers/pinctrl/nsing_n32h7/tests.yaml",
        "tests/drivers/uart/nsing/tests.yaml",
        "tests/drivers/gpio/gpio_api_1pin/tests.yaml",
        "tests/drivers/gpio/gpio_basic_api/tests.yaml",
        "tests/drivers/gpio/gpio_get_direction/tests.yaml",
        "tests/drivers/gpio/gpio_hogs/tests.yaml",
        "tests/drivers/gpio/gpio_pin_range/tests.yaml",
        "tests/drivers/gpio/gpio_reserved_ranges/tests.yaml",
        "tests/drivers/gpio/gpio_enable_disable_interrupt/tests.yaml",
        "tests/drivers/watchdog/wdt_basic_api/tests.yaml",
        "tests/drivers/build_all/gpio/tests.yaml",
        "tests/drivers/build_all/pinctrl/tests.yaml",
        "tests/drivers/build_all/clock_control/tests.yaml",
        "tests/drivers/build_all/mbox/tests.yaml",
        "tests/drivers/build_all/watchdog/tests.yaml",
        "tests/drivers/build_all/uart/tests.yaml",
        "tests/drivers/build_all/interrupt_controller/common/tests.yaml",
        "tests/unit/nsing/n32h7_gpio_exti/tests.yaml",
    ]
    for rel in yaml_files:
        data = yaml.safe_load((ZEPHYR_BASE / rel).read_text(encoding="utf-8"))
        common = data.get("common", {})
        for name, cfg in data.get("tests", {}).items():
            if "n32h7" not in name and "nsing" not in name:
                continue
            merged = {**common, **cfg}
            assert "tags" in merged, (rel, name)
            assert "timeout" in merged, (rel, name)
            if merged.get("type") != "unit":
                assert "platform_allow" in merged, (rel, name)
                if not merged.get("build_only", False):
                    assert "harness" in merged, (rel, name)


def test_hardware_evidence_artifacts():
    base = ZEPHYR_BASE
    evidence = [
        "tests/drivers/gpio/nsing_n32h7_cm4/evidence/cm4_l2_console.log",
        "tests/drivers/gpio/nsing_n32h7_dual/evidence/cm7_dual_console.log",
        "tests/drivers/gpio/nsing_n32h7_dual/evidence/cm4_dual_console.log",
        "samples/nsing/n32h7/bringup/pytest/evidence/uart_rx_burst_hw_pytest.log",
        "samples/nsing/n32h7/bringup/evidence/uart_burst_cm7_console.log",
        "samples/nsing/n32h7/bringup/evidence/uart_burst_cm4_console.log",
        "samples/nsing/n32h7/bringup/evidence/h76_product_console.log",
        "samples/nsing/n32h7/bringup/evidence/h76_iwdg_reset_console.log",
        "samples/nsing/n32h7/bringup/pytest/hw_serial_plugin.py",
        "tests/drivers/gpio/nsing_n32h7_keys/evidence/key_probe_console.log",
    ]
    for rel in evidence:
        assert (base / rel).is_file(), rel
    pytest_log = (base / evidence[3]).read_text(encoding="utf-8")
    assert "1 passed" in pytest_log
    cm4_log = (base / evidence[0]).read_text(encoding="utf-8")
    assert "TESTSUITE gpio_n32h7 succeeded" in cm4_log
    dual7 = (base / evidence[1]).read_text(encoding="utf-8")
    dual4 = (base / evidence[2]).read_text(encoding="utf-8")
    assert "TESTSUITE dual_n32h7 succeeded" in dual7
    assert "TESTSUITE dual_n32h7_cm4 succeeded" in dual4
    key_log = (base / evidence[-1]).read_text(encoding="utf-8")
    assert "KEYPROBE DONE" in key_log
    assert "RESULT: PASS" in key_log
    h76_product = (base / evidence[6]).read_text(encoding="utf-8")
    assert "GPIO LED test: PA2/PA3/PF10" in h76_product
    assert "RESULT: PASS" in h76_product
    h76_iwdg = (base / evidence[7]).read_text(encoding="utf-8")
    assert h76_iwdg.count("*** Booting Zephyr OS") >= 2
    assert "IWDG: feed stopped; reset expected" in h76_iwdg
    assert "RESULT: PASS" in h76_iwdg
