.. SPDX-License-Identifier: Apache-2.0
.. Copyright (c) 2026 Nations Technologies

N32H7 GPIO/EXTI test suites
===========================

This directory contains the L2 register-level suite.  Related suites:

* ``tests/drivers/gpio/nsing_n32h7_l3`` — per-port loopback edge tests.
  N32H78x boards use all 11 port pairs (PA5↔PA6, PB0↔PB1, PC4↔PC5,
  PD10↔PD11, PE0↔PE1, PF0↔PF1, PG0↔PG1, PH2↔PH3, PI0↔PI1, PJ0↔PJ1,
  PK0↔PK1); N32H765IIB7_STB V1.1 exposes ports A-H only and uses
  PA5↔PA6, PB0↔PB1, PC4↔PC5, PD12↔PD13, PE2↔PE3, PF1↔PF2, PG0↔PG1,
  PH4↔PH5 (``GPIO-T09E/13E/16``, ``EXTI-T01E/03E/04E/14``).
* ``tests/drivers/gpio/nsing_n32h7_dual`` — N32H78x CM7+CM4 sysbuild tests
  for the DCMU channel 3 global lock, shared control v3 owner tables,
  mailbox channel coexistence and dual-core GPIO/EXTI/CLK/PM/BOOT
  (``LCK-T02..T25``, ``GPIO-D*``, ``EXTI-D*``, ``CLK-D*``, ``PM-D*``,
  ``BOOT-D*``).
* ``tests/drivers/gpio/nsing_n32h7_no_exti`` — ``BOOT-T04`` minimal DT
  without an EXTI node.
* ``tests/drivers/pinctrl/nsing_n32h7`` — pinctrl decode, ANAEN/HS/DS,
  validation, PAD/HS tables and DT group validation (``PIN-T01..T17``).
* The official ``gpio_basic_api``, ``gpio_api_1pin``, ``gpio_get_direction``,
  ``gpio_hogs``, ``gpio_pin_range`` and ``gpio_reserved_ranges`` suites have
  N32H7 board overlays under their ``boards/`` directories (``O1..O6``).

Test mapping
------------

* L2 suite (``nsing_n32h7``):

  * ``GPIO-T01..T08, T10..T15, T18..T20, T22``: ``test_gpio_t01_output_initial_and_pod``,
    ``test_gpio_t02_t03_input_pull_disconnect``,
    ``test_gpio_t04_t06_t07_t08_api_errors``, ``test_gpio_t04_t05_port_data_and_initial_value``,
    ``test_gpio_t07_t08_get_config_and_reserved_pupd``,
    ``test_gpio_t09_swie_and_mask``, ``test_gpio_t10_t11_range_and_reserved``,
    ``test_gpio_t12_callbacks_add_remove``,
    ``test_gpio_t13_t14_t15_t16_interrupt_modes``,
    ``test_gpio_int_mode_matrix``,
    ``test_gpio_t18_concurrent_configure``,
    ``test_gpio_t19_t20_pm_and_clock_refs``, ``test_gpio_t04_t06_t07_t08_api_errors``.
  * ``GPIO-T05/T25``: ``test_isr_lock_busy_pbsc`` verifies PBSC/PBC ISR
    success and the ``pod_direct`` ``-EBUSY`` fallback; ``pod_direct``
    scenario exercises the software
    fallback build (``CONFIG_N32H7_GPIO_POD_DIRECT_WRITE=y``) plus
    ``test_gpio_t04_t05_port_data_and_initial_value``; hardware Q-D1
    (PBSC/PBC glitch and reset-state behavior) remains a board experiment.
  * ``GPIO-T21``: official ``gpio_hogs`` scenario and overlay; init priority
    default is 41.
  * ``EXTI-T01..T08, T11..T13, T15, T17, T18``:
    ``test_exti_gpio_and_non_gpio``, ``test_exti_t01_t02_t03_t04_t17_line_ops``,
    ``test_exti_t05_t06_t07_sources_and_drc``,
    ``test_exti_t08_t11_t13_t15_tssel_filter_event``,
    ``test_exti_t05_t06_t07_t13_t17_t18``,
    ``test_exti_filter_bypass_and_pm_resume_idempotent``,
    ``test_exti_info_table``, ``src/exti_table_test.c`` (``EXTI-T12``).
  * ``EXTI-T15`` filter bypass: default scenario plus ``filter_bypass``
    scenario using ``boards/exti_bypass.overlay``.
  * ``PM-T01..T05``, ``CLK-T01/T02/T04``, ``BOOT-T05``, ``BUS-T01``:
    ``test_clock_and_pm_save_restore``,
    ``test_pm_t01_t03_save_restore_and_lpen``,
    ``test_pm_t05_exti_resume_idempotent``,
    ``test_pm_t02_exti_t16_stop_register_retention``,
    ``test_clk_t04_t05_boot_and_concurrent_gates``,
    ``test_bus_t01_16bit_access``.
  * ``LCK-T01`` / ``STATIC-D01``: ``cm7_local`` scenario (CM7-only, no
    MBOX/DCMU/LOCK), ``cm7_local_backend`` scenario (local irq_lock backend)
    and ``nsing_n32h7_dual/check_static.sh`` (optional fourth ELF argument
    validates the local-backend image).
  * ``BOOT-T04``: ``nsing_n32h7_no_exti`` suite (GPIOA/B/K operation without
  an EXTI node and ``-ENOSYS`` for every interrupt API).
* ``CONFIG_GPIO_ENABLE_DISABLE_INTERRUPT=n`` runtime behavior:
  ``nsing_n32h7_int_min`` suite (normal edge configure/callback/disable,
  reconfigure, ``-ENOTSUP`` for level interrupts and raw disable mode) on
  CM7 and CM4.

* L3 suite (``nsing_n32h7_l3``): ``GPIO-T09E/13E/16``, ``EXTI-T01E/03E/04E/14``, and
  ``test_loopback_all_port_pairs`` (GPIOA–GPIOK, one jumper pair per port).

* Dual suite (``nsing_n32h7_dual``): selected ``LCK-T`` scenarios,
  ``GPIO-D01..D06``, ``EXTI-D01..D09``, ``CLK-D01..D03``,
  ``PM-D01..D03``, ``BOOT-D01..D04`` and the dual ``PIN-T19/T20`` checks,
  including ``test_exti_d09_pend_dual``, ``test_lck_t12_peer_reset_held_100``
  and the ``test_lck_t20_long_stress``/``test_lck_t21_latency`` runs.

* Pinctrl suite (``tests/drivers/pinctrl/nsing_n32h7``):
  ``PIN-T01..T17`` including full ANAEN (all four ``(base, _C)`` register
  states) and HS/DS runtime scans with critical-pin restore checks
  (``test_anaen_c_four_states_all``, ``test_z_anaen_full_map``,
  ``test_z_hs_ds_full_runtime``); ``PIN-T18``
  is verified by the full three-target build matrix and ``-t devicetree``;
  ``PIN-T19/T20`` dual checks live in the dual suite.
* Static invariants: ``tests/drivers/gpio/nsing_n32h7_static`` is a Twister
  pytest scenario that builds the 20 required applications (H76, CM7/CM4 L2
  variants, L3, pinctrl, no_exti and dual sysbuild) and runs
  ``nsing_n32h7_dual/check_static.sh`` on every ARM ELF; a negative self-test
  verifies that missing symbols fail the check.  The static suite builds a
  minimal ``native_sim/native/64`` pytest application and requires the N32H7
  applications as dependencies, so Twister runs it without the former
  ``build: false`` platform-mismatch warning.
* Dual-core hardware run: ``nsing_n32h7_dual/run_dual_test.py`` builds,
  merges and flashes both images through the CM7 J-Link AP and validates both
  CM7 (USART1) and CM4 (USART3) ztest consoles.
* CM4 hardware run: ``nsing_n32h7_cm4/run_cm4_test.py`` builds the quiet CM7
  companion plus a CM4 test image, merges/flashes them, and validates the
  CM4 USART3 console.  ``tests.yaml`` also declares CM4 scenarios so Twister
  can build and run them with a hardware map.
* Reset injection: ``nsing_n32h7_dual/run_reset_inject.py`` drives the control
  board (``CYCLE``/``NRST``) and a CM7 debugger hot reset while CM4 is
  running, checking post-reset CM7/CM4 boot, shared generation and
  re-handshake without faults.
* Control-board keys: ``tests/drivers/gpio/nsing_n32h7_keys/run_key_probe.py``
  drives ``KEY1/KEY2/KEY3`` and ``WKUP`` through the control board and checks
  the PA0/PC0 EXTI line-0 conflict and EXTI callback counts.
* Unit tests: ``tests/unit/nsing/n32h7_gpio_exti`` covers the pure ANAEN/HS/DS
  tables, pin validation and EXTI line table on ``unit_testing``; the
  ``run_coverage.py`` helper enforces the 95% pure-header line-coverage
  baseline.  ``test_bindings.py`` under ``nsing_n32h7_static`` validates the
  binding metadata and rejects negative devicetree cases with edtlib.
* Bring-up samples: ``samples/nsing/n32h7/bringup/run_hardware_tests.py``
  reproduces the product, DCMU, IWDG-reset, UART RX burst and dual_core
  sample hardware checks; its build-only configurations (including
  ``cm7_dual.conf``, ``cm4_dual.conf``, ``cm7_quiet.conf`` and
  ``cm7_recovery.conf``) are declared in ``samples/nsing/n32h7/bringup/tests.yaml``.
  ``nsing_n32h7_static/pytest/test_hw_runners.py`` validates the hardware
  runner CLIs, the bring-up UART pytest source/constants and the coverage
  pipeline declarations.

Additional L2 test mapping
--------------------------

The following tests supplement the matrix above and run on CM7 and CM4:

* ``test_flags_and_registers``, ``test_port_ops``, ``test_get_config_and_direction``,
  ``test_invalid_flags_and_range``, ``test_negative_api_errors``: API flag,
  port-data, direction, NULL/range/unsupported-flag and error-path contracts.
* ``test_exti_all_lines_runtime``, ``test_exti_callbacks``,
  ``test_exti_t19_concurrent_lines``, ``test_exti_table_full``,
  ``test_exti_trigger_matrix_and_negative``, ``test_exti_tssel_and_info``:
  full 91-line runtime scan, callback/PEND behavior, concurrent lines,
  trigger matrix and invalid-parameter rejection.
* ``test_gpio_pm_action``, ``test_pm_pend_not_restored``,
  ``test_gpio_int_unconfigured_modes``, ``test_gpio_int_mode_matrix``,
  ``test_pmode_switch_register_states``: PM action state machine and register
  restore, PEND latch semantics, unconfigured/disable-only/enable-only
  interrupt modes, and PMODE/POTYPE/PUPD transition field isolation.
* ``test_boot_hogs``: GPIO hogs init priority and initial levels (requires
  ``hogs`` overlay).
* ``test_lock_api``, ``test_isr_lock_busy_pbsc``: lock API and PBSC/PBC
  ISR/fallback behavior.
* ``test_pinctrl_gpioport``: pinctrl/gpioport hand-off and validation.
* ``test_gpio_t12_callbacks_add_remove`` / ``test_exti_callbacks``: callback
  add/remove and execution after driver lock release.

Hardware notes: L2/L3/pinctrl/generic suites use the per-port loopback pairs
listed above; CM4 runs require the quiet CM7 companion because the CM4 has no
standalone boot path.  The CM4 L2 board configuration disables verbose ztest
assertion strings to keep the relocated application text inside the 64 KiB
AHB SRAM MPU window.

Hardware-dependent experiments Q1–Q13, A1–A7, Q-L1–Q-L8 and Q-D1–Q-D6 remain
board bring-up experiments.  The STOP smoke test in the L2 suite executes the
STOP0/STOP2 entry sequence with a pending vector and verifies register
retention; full wake latency and pulse measurements require board fixtures.
