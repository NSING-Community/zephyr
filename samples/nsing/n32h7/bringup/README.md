<!--
Copyright (c) 2026 Nations Technologies
SPDX-License-Identifier: Apache-2.0
-->

# N32H7 hardware-validation and dual-core product-baseline sample

This sample is the board-level validation image for the N32H787 CM7 port. It
is intentionally separate from product applications. It exercises the porting
baseline: boot/VTOR, RCC status reporting, USART console, GPIOA outputs
(N32H78x: PA2/PA3/PA4; N32H765IIB7_STB V1.1: PF10/PA2/PA3), watchdog
integration, and the dual-core boot gate.

The common build uses two configuration fragments:

```text
prj.conf;uart.conf
```

This enables the console, GPIO test and IWDG feed path. Window watchdog
coverage lives in `tests/drivers/watchdog/wdt_basic_api`; the sample only
keeps the IWDG reset test as an opt-in fragment:

* `iwdg_reset_test.conf` — stops feeding after six cycles and verifies the
  `RCC_CTRLSTS_IWDG1RSTF` reset flag.

For an IWDG reset test, always keep a recovery image (for example
`cm7_recovery.conf`) available for recovery. A successful test prints a new
Zephyr boot banner and `RCC_CTRLSTS` with bit 5 (`IWDG1RSTF`) set.

The sample application is not intended to be merged into a production image;
use the product fragments as a reference and keep the driver/Devicetree
changes in the board port.

# N32H76X single-core product validation

The N32H76x single-core image uses the same GPIO/EXTI/AFIO/RCC IP as the
N32H78x but has no CM4, DCMU or shared-memory lock.  Build it with
`h76_product.conf`:

```sh
west build -b n32h76x_stb/n32h76x samples/nsing/n32h7/bringup \
  -d build-n32h7-h76-product -- -DEXTRA_CONF_FILE=h76_product.conf
```

On N32H765IIB7_STB V1.1 LED1 is PF10 and LED2/LED3 are PA2/PA3; the image
prints `N32H7 CM7 bring-up: GPIOA=ready console=ready`,
`GPIO config: PA2=0 PA3=0 PF10=0`, `GPIO LED test: PA2/PA3/PF10`, and
`console: RX interrupt echo enabled`.  USART1 PA9/PA10 is the console; a
character sent to it is echoed back through the interrupt-driven RX path.
The captured target log is in `evidence/h76_product_console.log`.

The reproducible hardware runner covers both N32H76x single-core scenarios
(`h76_product` and `h76_iwdg_reset`):

```sh
python samples/nsing/n32h7/bringup/run_hardware_tests.py \
  --scenarios h76_product,h76_iwdg_reset --build \
  --h76-serial /dev/ttyUSB0 --h76-jlink-device N32H765II \
  --build-dir /tmp/n32h7-bringup-hw
```

`--scenarios all_h76` selects both H76 scenarios; `--scenarios all` keeps the
existing N32H78x scenario set.  The H76 runner defaults are
`--h76-serial /dev/ttyUSB0` (CH340 USART1 console) and
`--h76-jlink-device N32H765II`; each scenario builds with
`-DEXTRA_CONF_FILE=h76_product.conf` (or
`h76_product.conf;iwdg_reset_test.conf` for the IWDG reset scenario), flashes
through J-Link, captures the console, and writes `cm7_console.log` under the
scenario build directory.  The checked-in logs are
`evidence/h76_product_console.log` (boot, PA2/PA3/PF10 config, USART1 RX
interrupt echo) and `evidence/h76_iwdg_reset_console.log` (two boot banners
after IWDG1 reset, no fault).

# N32H78X dual-core product validation

The `cm7_product.conf` and `cm4_product.conf` fragments are the conservative
product baseline.  They keep the validated CM7-first boot gate and initialize
DCMU, but do not enable the diagnostic DCMU exchange or install a second CM4
mailbox consumer on channel 0.

Build both clusters in one sysbuild invocation:

```sh
west build -b n32h787xib7_stb/n32h787/cm7 samples/nsing/n32h7/bringup \
  --sysbuild -d build-n32h7-product \
  -- '-Dbringup_EXTRA_CONF_FILE=uart.conf;cm7_product.conf'
```

The Cortex-M7 image is the main image; `sysbuild.cmake` adds the Cortex-M4
image from the same application source with `cm4_product.conf`. The CM4 image
is build-only and is not part of the default flash sequence.

The two images can also be built separately:

```sh
west build -b n32h787xib7_stb/n32h787/cm7 samples/nsing/n32h7/bringup \
  -d build-n32h7-cm7-product -- '-DEXTRA_CONF_FILE=uart.conf;cm7_product.conf'
west build -b n32h787xib7_stb/n32h787/cm4 samples/nsing/n32h7/bringup \
  -d build-n32h7-cm4-product -- -DEXTRA_CONF_FILE=cm4_product.conf
```

Do not flash or attach through the CM4 J-Link device script: its system-reset
register accesses and RAMCode prepare sequence are not reliable while the
dual-core image is running. Merge the two HEX files and program both xSPI
partitions through the CM7 AP instead. The validated flow is: build both
images, merge `build-n32h7-product/bringup/zephyr/zephyr.hex` and
`build-n32h7-product/n32h7_cm4/zephyr/zephyr.hex` with
`scripts/build/mergehex.py`, power-cycle the board, and load the merged image
through the CM7 AP.

Acceptance criteria are:

* CM7 reports `N32H7 CM7 bring-up` and `shared reset` without a fault;
* CM4 reaches `CM4_STATE_RUNNING` and its shared heartbeat increases; and
* the CM7 console remains alive while the CM4 heartbeat continues increasing.

The USB serial connector on the reference board is CM7 USART1. The CM4
console is USART3 on PD8 (TX) and PD9 (RX), so it needs an external adapter
wired to those pins; the CM4 image prints there only when such an adapter is
connected. Output, the boot banner and interrupt-driven RX on USART3 have been
validated on the target that way. `tests/drivers/uart/nsing` uses the free
USART4 (PC6/PC7) and USART5 (PE3/PE2) pins as its cross-over pair.

For device testing a CM4 image that drives shared pins, build the CM7
companion with `cm7_quiet.conf` in addition to `cm7_product.conf`. Both
clusters share the GPIO and pin control registers, so the companion must not
initialize or drive those pins while the CM4 uses them:

```sh
west build -b n32h787xib7_stb/n32h787/cm7 samples/nsing/n32h7/bringup \
  -d build-cm7-quiet -- '-DEXTRA_CONF_FILE=uart.conf;cm7_product.conf;cm7_quiet.conf'
west flash -d build-cm7-quiet
```

## Reset scope verified against the Nations SDK

The local Nations N32H7xx SDK and 60730 Class-B dual-core startup code expose
`RCC_EnableCM4()`/`RCC->M4RSTREL` for CM4 release, but do not provide a
CM4-only reset/deassert API. The Class-B watchdog self-test explicitly models
the CM4 IWDG2 test as a **system reset**, and WWDG2 cannot reset the CM4 core
alone either; both watchdogs reset the whole SoC. `CM4SFTRST`, `IWDG2RST` and
`WWDG2RST` are retained as reset-cause flags. Therefore the current Zephyr port treats CM4
reset recovery as system-level recovery.  The CM7 reset hook holds CM4 in
reset (`M4RSTREL_EN` cleared) until `n32h78x_start_m4()` releases a validated
paired image; no private CM4-only reset sequence is invented.


## Hardware UART RX burst pytest

The UART burst pytest can be run directly on a real board after flashing the
product image (CM7 `uart.conf;cm7_product.conf`, CM4 `cm4_product.conf`):

```sh
PYTHONPATH=scripts/pylib/pytest-twister-harness/src:samples/nsing/n32h7/bringup/pytest \
ZEPHYR_BASE=$PWD pytest -q -p hw_serial_plugin \
  samples/nsing/n32h7/bringup/pytest/test_uart_rx_burst.py
```

The `hw_serial_plugin.py` fixture resets the board through the control board
and drives the CM4 USART3 console.  Latest captured pytest output is in
`pytest/evidence/uart_rx_burst_hw_pytest.log`; CM7/CM4 console logs from the
equivalent `run_hardware_tests.py --scenarios uart_burst` run are in
`evidence/uart_burst_cm{7,4}_console.log`.
