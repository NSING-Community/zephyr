.. SPDX-License-Identifier: Apache-2.0
.. Copyright (c) 2026 Nations Technologies

N32H7 dual-core hardware test runner
====================================

``run_dual_test.py`` builds the CM7+CM4 sysbuild image, merges both HEX files
and flashes them through the CM7 J-Link access port.  It captures both the
CM7 USART1 and CM4 USART3 consoles and requires both ztest suites to pass::

    python tests/drivers/gpio/nsing_n32h7_dual/run_dual_test.py \\
        --build --cm7-serial /dev/ttyACM0 --cm4-serial /dev/ttyUSB0 \\
        --jlink-speed 1000 --timeout 360

``run_reset_inject.py`` drives the control board (``CYCLE``/``NRST``) and a
CM7 debugger hot reset while CM4 is running, checking post-reset boot, shared
reset generation, heartbeat and absence of faults.

Hardware validation evidence (N32H787XIB7 STB, 2026-12-22)
-----------------------------------------------------------

* Dual-core 120 s mixed-load stress: CM7 34/34 PASS, CM4 29/29 PASS.
* CM7 stress: ops=5939, try_ok=4603, try_busy=19398, mbox_busy=0, try_err=0,
  err_ops=0, to=0, proto=0, txwt=0, stack=640/1512; heartbeat stalls=0.
* CM4 stress: ops=3110, try_ok=6253, try_busy=17775, mbox_busy=0, try_err=0,
  err_ops=0, to=0, proto=0, txwt=0, stack=136/1472; heartbeat stalls=0.
* Protocol fault coverage includes duplicate REQ/RELEASE, stale/late GRANT,
  BUSY ``rx_busy`` increment, TXQ backpressure, bidirectional GPIF3 W1C,
  peer-reset owner/valid row cleanup and manager-suspended/timeout paths.
* Control-board reset injection: CYCLE 3000 + NRST + CM7 core hot reset PASS
  with clean post-reset boot, matching shared generation and CM4 heartbeat.


Repository evidence
-------------------

* ``evidence/cm7_dual_console.log`` and ``evidence/cm4_dual_console.log`` —
  latest 180 s dual-core stress console logs (CM7 34/34, CM4 29/29).
