# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0
"""Pytest plugin providing a real-serial `dut` fixture for the UART burst test.

Run with the product bring-up image already flashed and the control board on
/dev/ttyACM1::

    PYTHONPATH=scripts/pylib/pytest-twister-harness/src:samples/nsing/n32h7/bringup/pytest \
    ZEPHYR_BASE=$PWD pytest -q -p hw_serial_plugin \
        samples/nsing/n32h7/bringup/pytest/test_uart_rx_burst.py
"""

import os
import re
import time

import pytest


class SerialDut:
    def __init__(self, port, baud=115200):
        import serial

        self.ser = serial.Serial(port, baud, timeout=0.05)
        self.buffer = bytearray()

    def _append(self, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            chunk = self.ser.read(4096)
            if chunk:
                self.buffer.extend(chunk)
                return True
            time.sleep(0.01)
        return False

    def readlines_until(self, regex, timeout=20.0):
        pattern = re.compile(regex)
        deadline = time.time() + timeout
        while time.time() < deadline:
            self._append(0.2)
            text = self.buffer.decode("utf-8", errors="replace")
            if pattern.search(text):
                return text.splitlines()
        raise AssertionError(f"timeout waiting for {regex!r}; got {self.buffer[-400:]!r}")

    def clear_buffer(self):
        self.ser.reset_input_buffer()
        self.buffer.clear()

    def write(self, data):
        self.ser.write(data)
        self.ser.flush()

    def readline(self, timeout=5.0):
        deadline = time.time() + timeout
        line = bytearray()
        while time.time() < deadline:
            chunk = self.ser.read(1)
            if not chunk:
                continue
            if chunk == b"\n":
                return line.decode("utf-8", errors="replace").rstrip("\r")
            line.extend(chunk)
        return line.decode("utf-8", errors="replace").rstrip("\r")

    def close(self):
        self.ser.close()


@pytest.fixture()
def dut():
    import serial

    port = os.environ.get("N32H7_CM4_SERIAL", "/dev/ttyUSB0")
    ctl_port = os.environ.get("N32H7_CTL_SERIAL", "/dev/ttyACM1")
    device = SerialDut(port)
    try:
        if os.path.exists(ctl_port):
            ctl = serial.Serial(ctl_port, 115200, timeout=0.5)
            try:
                ctl.write(b"NRST 0\n")
                time.sleep(0.3)
                ctl.write(b"NRST 1\n")
                time.sleep(0.3)
            finally:
                ctl.close()
        yield device
    finally:
        device.close()
