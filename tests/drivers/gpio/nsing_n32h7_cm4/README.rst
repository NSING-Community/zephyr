.. SPDX-License-Identifier: Apache-2.0
.. Copyright (c) 2026 Nations Technologies

N32H7 Cortex-M4 hardware test runner
====================================

The Cortex-M4 has no standalone boot path on N32H78x.  ``run_cm4_test.py``
builds a quiet CM7 companion (releases CM4 and provides the DCMU channel-3
global-lock manager), builds the CM4 test image, merges both HEX files and
programs the merged image through the CM7 J-Link access port.  It captures
the CM4 USART3 console and requires the ztest suite to report success.

Example::

    python tests/drivers/gpio/nsing_n32h7_cm4/run_cm4_test.py \\
        --build --cm4-serial /dev/ttyUSB0 --jlink-speed 1000 --timeout 180

CM4 parity scenarios are declared in the individual suite ``tests.yaml``
files: L2 (default, ``filter_bypass``, ``pod_direct``, ``asserts``,
``hogs``), L3, pinctrl, UART, ``no_exti`` and the six generic GPIO suites.
The quiet companion configuration is in ``companion/prj.conf``.

Hardware validation evidence (N32H787XIB7 STB, 2026-12-22)
-----------------------------------------------------------

* CM4 L2 default: 43 PASS / 1 SKIP / 44 (``test_boot_hogs`` is skipped when
  GPIO hogs are not enabled).
* CM4 L3: 13/13 PASS; CM4 pinctrl: 19/19 PASS.
* CM4 ``no_exti``: 1/1 PASS; CM4 ``nsing_n32h7_int_min``: 1/1 PASS.
* CM4 UART: 8 PASS / 1 SKIP (RTS/CTS not wired).
* CM4 generic GPIO suites (``gpio_api_1pin``, ``gpio_basic_api``,
  ``gpio_get_direction``, ``gpio_hogs``, ``gpio_pin_range``,
  ``gpio_reserved_ranges``): all PASS.


Repository evidence
-------------------

* ``evidence/cm4_l2_console.log`` — CM4 L2 default ztest console log.
