.. SPDX-License-Identifier: Apache-2.0
.. Copyright (c) 2026 Nations Technologies

N32H7 GPIO/EXTI pure-logic unit tests
=====================================

These native host unit tests exercise the hardware-independent tables and
validation logic shared by the N32H76x and N32H78x GPIO/pinctrl/EXTI drivers:

* ANAEN descriptor table (43 analog-capable pins, including the four ``_C``
  pins PA0/PA1/PC2/PC3);
* HS pin table (73 pins with stable indices);
* pad classification (73 HS, 42 5 V, 53 3.3 V = 168 pins);
* drive-strength encoding for 3.3 V, 5 V and HS pads, including the HS
  ``DSN``/``DSP`` combinations and invalid values;
* pin configuration validation (range, reserved bits, mode/pull/flag
  combinations, HS and ANAEN flags, DISCONNECTED constraints);
* the 91-entry EXTI line table (46 configurable, 14 direct, 31 reserved);
* DCMU lock message packing, TXQ push/pop/overflow/sequence removal,
  sequence-number wrap/skip rules, token magic/context validation and
  session/generation handshake state machine (``n32h7_lock_pure.h``).

Emulator/native-sim evaluation: the N32H7 GPIO/EXTI/pinctrl drivers access
SoC registers, AFIO electrical tables and dual-core ownership/shared memory;
Zephyr has no register-accurate emulator model for the ``nsing,n32h7-gpio``,
``nsing,n32h7-exti`` or ``nsing,n32h7-pinctrl`` compatibles.  A
``zephyr,gpio-emul``-based test would only exercise the generic GPIO API shell,
not the N32H7 driver implementation, so it is intentionally excluded; the pure
logic below is tested natively and driver register/ISR/PM paths are covered by
the on-target ztest suites.

The pure logic lives in ``soc/nsing/nsing_n32/common/n32h7/`` headers
(``n32h7_gpioport_pure.h``, ``n32h7_exti_table_pure.h`` and
``n32h7_lock_pure.h``) so the same code
is compiled into the drivers and these tests.

Run::

    west twister -p unit_testing -T tests/unit/nsing/n32h7_gpio_exti

Coverage baseline::

    python tests/unit/nsing/n32h7_gpio_exti/run_coverage.py

The coverage run enables ``CONFIG_COVERAGE=y``, requires at least 95 %
line coverage of the pure headers, and verifies that the generated Twister
``coverage.json`` contains all three pure headers.  That JSON is the same
input consumed by ``scripts/ci/coverage/coverage_analysis.py`` and the Zephyr
``.github/workflows/codecov.yaml`` ``unit_testing`` job; the scenarios
``unit.nsing.n32h7_gpio_exti`` and
``unit.nsing.n32h7_gpio_exti.coverage`` are mapped to the
``Nations N32H7 Platforms`` component in ``MAINTAINERS.yml``.  Hardware
register access, lock ordering, ISR paths, PM and board wiring are excluded
from this native coverage baseline and are covered by the on-target ztest
suites in ``tests/drivers/gpio/nsing_n32h7*`` and
``tests/drivers/pinctrl/nsing_n32h7``.

To reproduce Zephyr's component coverage report locally (requires the
compliance Python requirements including ``ijson`` and ``xlsxwriter``)::

    python scripts/ci/coverage/coverage_analysis.py \
        -t /tmp/tw-unit-n32h7-cov/testplan.json \
        -m MAINTAINERS.yml \
        -c /tmp/tw-unit-n32h7-cov/coverage.json \
        -o /tmp/n32h7-cov-report -f all

The resulting report contains the ``unit`` component with
``n32h7_exti_table_pure.h`` (100 %), ``n32h7_gpioport_pure.h`` (99.33 %) and
``n32h7_lock_pure.h`` (100 %), matching the local gcov baseline above.
