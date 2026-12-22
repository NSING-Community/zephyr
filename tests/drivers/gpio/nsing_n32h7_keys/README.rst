.. SPDX-License-Identifier: Apache-2.0
.. Copyright (c) 2026 Nations Technologies

N32H7 control-board key/WKUP probe
==================================

This hardware probe validates the control-board connections for KEY1/KEY2/KEY3
(PC0/PC1/PC2, active low) and WKUP (PA0, active high), including the shared
EXTI line 0 conflict between PA0 and PC0.  It runs on both the N32H787XIB7
STB and the N32H765IIB7_STB V1.1.

Build and run on N32H787XIB7 STB (CM7)::

    python tests/drivers/gpio/nsing_n32h7_keys/run_key_probe.py --build

Build and run on N32H765IIB7_STB V1.1::

    python tests/drivers/gpio/nsing_n32h7_keys/run_key_probe.py \
      --build --board n32h76x_stb/n32h76x \
      --build-dir /tmp/h76-key-probe \
      --serial /dev/ttyUSB0 --ctl-serial /dev/ttyACM0 \
      --jlink-device N32H765II

On N32H78x the runner drives the control board on ``/dev/ttyACM1``
(``ON``, ``KEYALL 0``, ``KEY1/2/3 1|0``, ``WKUP 1|0``) and captures the DUT
console on ``/dev/ttyACM0``; on N32H76x the DUT console is the CH340
``/dev/ttyUSB0`` and the control board is ``/dev/ttyACM0``.  It checks the
PA0/PC0 ``-EBUSY`` conflict and expects two EXTI callbacks per key
press/release pair.  Evidence logs are in ``evidence/key_probe_console.log``
(N32H78x) and ``evidence/key_probe_console_h76.log`` (N32H76x).
NRST/CYCLE and CM7 hot-reset automation lives in
``tests/drivers/gpio/nsing_n32h7_dual/run_reset_inject.py``.
