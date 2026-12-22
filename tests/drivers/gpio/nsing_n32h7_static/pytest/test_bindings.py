# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Validate N32H7 bindings and negative devicetree cases with edtlib."""

import os
import sys
import tempfile
from pathlib import Path

import pytest
import yaml

ZEPHYR_BASE = Path(os.environ.get("ZEPHYR_BASE", Path(__file__).resolve().parents[5]))
sys.path.insert(0, str(ZEPHYR_BASE / "scripts" / "dts" / "python-devicetree" / "src"))

from devicetree import dtlib, edtlib  # noqa: E402

BINDINGS = {
    "exti": (
        "interrupt-controller/nsing,n32h7-exti.yaml",
        ("reg", "clocks", "interrupts", "interrupt-names", "num-lines", "line-ranges"),
    ),
    "gpio": ("gpio/nsing,n32h7-gpio.yaml", ("reg", "clocks", "ngpios")),
    "pinctrl": ("pinctrl/nsing,n32h7-pinctrl.yaml", ("reg", "clocks")),
    "rcc": ("clock/nsing,n32h7-rcc.yaml", ("reg", "clock-frequency", "#clock-cells")),
    "dcmu": ("mbox/nsing,n32h7-dcmu.yaml", ("interrupts",)),
    "iwdg": ("watchdog/nsing,n32h7-iwdg.yaml", ("reg", "clocks")),
    "wwdg": ("watchdog/nsing,n32h7-wwdg.yaml", ("reg", "clocks", "interrupts")),
}

VALID_DTS = """/dts-v1/;
/ {
    #address-cells = <1>;
    #size-cells = <1>;
    interrupt-parent = <&nvic>;

    nvic: interrupt-controller@e000e100 {
        compatible = "arm,v7m-nvic";
        reg = <0xe000e100 0xc00>;
        arm,num-irq-priority-bits = <4>;
        interrupt-controller;
        #interrupt-cells = <2>;
    };

    rcc: rcc@40021000 {
        compatible = "nsing,n32h7-rcc";
        reg = <0x40021000 0x1000>;
        #clock-cells = <1>;
        clock-frequency = <64000000>;
    };

    gpio_a: gpio@58032800 {
        compatible = "nsing,n32h7-gpio";
        reg = <0x58032800 0x400>;
        clocks = <&rcc 0>;
        ngpios = <16>;
        gpio-controller;
        #gpio-cells = <2>;
    };

    exti: interrupt-controller@58000800 {
        compatible = "nsing,n32h7-exti";
        reg = <0x58000800 0x400>;
        clocks = <&rcc 1>;
        interrupt-controller;
        #interrupt-cells = <2>;
        interrupts = <5 1>, <6 1>, <7 1>, <8 1>, <9 1>, <10 1>, <11 1>;
        interrupt-names = "exti0", "exti1", "exti2", "exti3", "exti4",
                          "exti9_5", "exti15_10";
        num-lines = <91>;
        num-gpio-lines = <16>;
        line-ranges = <0 1>, <1 1>, <2 1>, <3 1>, <4 1>, <5 5>, <10 6>;
        nsing,exti-filter-bypass;
    };

    pinctrl: pin-controller@40000000 {
        compatible = "nsing,n32h7-pinctrl";
        reg = <0x40000000 0x400>;
        clocks = <&rcc 2>;
        uart_pins: uart-pins {
            pinmux = <0x00000102>;
            drive-strength = <4>;
            bias-pull-up;
        };
    };

    dcmu: mailbox@40001000 {
        compatible = "nsing,n32h7-dcmu";
        reg = <0x40001000 0x100>;
        interrupts = <20 1>;
        nsing,lock-channel = <3>;
        #mbox-cells = <1>;
    };

    iwdg: watchdog@40002000 {
        compatible = "nsing,n32h7-iwdg";
        reg = <0x40002000 0x100>;
        clocks = <&rcc 3>;
    };

    wwdg: watchdog@40003000 {
        compatible = "nsing,n32h7-wwdg";
        reg = <0x40003000 0x100>;
        clocks = <&rcc 4>;
        interrupts = <21 1>;
    };
};
"""


def _parse(dts_text):
    with tempfile.TemporaryDirectory() as tmp:
        dts = Path(tmp) / "test.dts"
        dts.write_text(dts_text, encoding="utf-8")
        return edtlib.EDT(
            str(dts), [str(ZEPHYR_BASE / "dts" / "bindings")], workspace_dir=str(ZEPHYR_BASE)
        )


@pytest.mark.parametrize("name", sorted(BINDINGS))
def test_binding_metadata(name):
    rel, required = BINDINGS[name]
    data = yaml.safe_load((ZEPHYR_BASE / "dts" / "bindings" / rel).read_text())
    assert data.get("title"), f"{rel}: missing title"
    assert data.get("description"), f"{rel}: missing description"
    assert data.get("examples"), f"{rel}: missing examples"
    assert data["compatible"] == f"nsing,n32h7-{name}"
    props = data.get("properties", {})
    for prop in required:
        assert prop in props, f"{rel}: missing property {prop}"
        assert props[prop].get("required"), f"{rel}: {prop} must be required"
    for prop, spec in props.items():
        assert spec.get("description"), f"{rel}: {prop} lacks description"


def test_valid_dts_covers_all_bindings():
    edt = _parse(VALID_DTS)
    compats = {n.compats[0] for n in edt.nodes if n.compats}
    assert compats >= {f"nsing,n32h7-{name}" for name in BINDINGS}
    gpio = edt.get_node("/gpio@58032800")
    assert gpio.props["ngpios"].val == 16
    exti = edt.get_node("/interrupt-controller@58000800")
    assert exti.props["num-lines"].val == 91
    pinctrl = edt.get_node("/pin-controller@40000000/uart-pins")
    assert pinctrl.props["drive-strength"].val == 4


@pytest.mark.parametrize(
    "label,old,new",
    [
        ("missing_gpio_ngpios", "        ngpios = <16>;\n", ""),
        ("wrong_gpio_ngpios_type", "        ngpios = <16>;\n", '        ngpios = "16";\n'),
        (
            "missing_exti_line_ranges",
            "        line-ranges = <0 1>, <1 1>, <2 1>, <3 1>, <4 1>, <5 5>, <10 6>;\n",
            "",
        ),
        (
            "bad_pinctrl_drive_strength",
            "            drive-strength = <4>;\n",
            "            drive-strength = <3>;\n",
        ),
        ("missing_pinctrl_pinmux", "            pinmux = <0x00000102>;\n", ""),
        (
            "missing_pinctrl_reg",
            "        reg = <0x40000000 0x400>;\n",
            "",
        ),
        (
            "missing_pinctrl_clocks",
            "        clocks = <&rcc 2>;\n",
            "",
        ),
        (
            "bad_exti_filter_bypass_type",
            "        nsing,exti-filter-bypass;\n",
            '        nsing,exti-filter-bypass = "yes";\n',
        ),
        (
            "unknown_pinctrl_child_property",
            "            bias-pull-up;\n",
            "            bias-pull-up;\n            bogus-prop;\n",
        ),
        (
            "bad_dcmu_lock_channel",
            "        nsing,lock-channel = <3>;\n",
            "        nsing,lock-channel = <4>;\n",
        ),
        ("missing_wwdg_interrupts", "        interrupts = <21 1>;\n", ""),
    ],
)
def test_invalid_dts_rejected(label, old, new):
    assert old in VALID_DTS, label
    with pytest.raises((dtlib.DTError, edtlib.EDTError)):
        _parse(VALID_DTS.replace(old, new, 1))
