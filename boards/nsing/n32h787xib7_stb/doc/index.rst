.. SPDX-License-Identifier: Apache-2.0
.. Copyright (c) 2026 Nations Technologies

.. _n32h787xib7_stb:

NATIONS N32H787XIB7-STB
#######################

Overview
********

The N32H787XIB7-STB board is a dual-core evaluation platform for the
Nations N32H787 Cortex-M7/M4 MCU. The ``n32h787xib7_stb/n32h787/cm7``
build target provides support for the Cortex-M7 core; the
``n32h787xib7_stb/n32h787/cm4`` build target provides support for the
Cortex-M4 core of the same SoC.

Hardware
********

* N32H787 dual-core MCU
* Cortex-M7 and Cortex-M4 cores
* On-chip flash and SRAM
* SWD/J-Link debug interface
* USB-to-serial interface connected to USART1
* User GPIO/LED header

For more information about the N32H78x SoC and evaluation board, refer to
the N32H7xx SDK and the N32H7xx User Manual supplied with the board.

Supported Features
==================

The Zephyr ``n32h787xib7_stb`` board configuration supports the following
hardware features:

+-----------+------------+-------------------------------------+
| Interface | Controller | Driver/Component                    |
+===========+============+=====================================+
| NVIC      | on-chip    | nested vector interrupt controller  |
+-----------+------------+-------------------------------------+
| UART      | USART1     | serial port-polling                 |
+-----------+------------+-------------------------------------+
| PINCTRL   | on-chip    | N32H7 AFIO/GPIO pin control         |
+-----------+------------+-------------------------------------+
| GPIO      | GPIOA–K    | N32H7 GPIO driver                   |
+-----------+------------+-------------------------------------+
| EXTI      | EXTI       | N32H7 EXTI/GPIO interrupt front-end |
+-----------+------------+-------------------------------------+
| CLOCK     | RCC        | reset and clock control             |
+-----------+------------+-------------------------------------+
| FLASH     | on-chip    | flash memory                        |
+-----------+------------+-------------------------------------+
| SRAM      | on-chip    | SRAM memory region                  |
+-----------+------------+-------------------------------------+
| WATCHDOG  | IWDG1      | independent watchdog                |
+-----------+------------+-------------------------------------+
| WATCHDOG  | WWDG1      | window watchdog                     |
+-----------+------------+-------------------------------------+

The Cortex-M4 cluster provides the corresponding USART3, GPIOA, IWDG2 and
WWDG2 nodes. Other H78x peripherals remain disabled until their Zephyr
drivers and board pin mappings are implemented.

The default configurations can be found in:

* ``boards/nsing/n32h787xib7_stb/n32h787xib7_stb_n32h787_cm7_defconfig``
* ``boards/nsing/n32h787xib7_stb/n32h787xib7_stb_n32h787_cm4_defconfig``

Default Zephyr Peripheral Mapping
----------------------------------

* USART1 TX/RX: PA9/PA10 (CM7 console, CH340 USB-to-serial connector)
* USART3 TX/RX: PD8/PD9 (CM4 console, second external USB-TTL adapter)
* USART4 TX/RX: PC6/PC7 (UART test port, external cross-over wiring)
* USART5 TX/RX: PE3/PE2 (UART test peer, external cross-over wiring)

The on-board CH340 connector is wired to the CM7 USART1 pins. The CM4
console uses USART3 on PD8/PD9 and needs the second external adapter. The
UART driver tests use USART4 and USART5: connect PC6 (USART4 TX) to PE2
(USART5 RX), PE3 (USART5 TX) to PC7 (USART4 RX), and connect GND. USART2 on
PD5/PD6 and the board keys/LEDs (PA0, PC0-PC2, PA2-PA4) are left untouched.

The board DTS explicitly selects the UART pinctrl state and baud rate:

.. code-block:: devicetree

   &usart1 {
       pinctrl-0 = <&usart1_tx &usart1_rx>;
       pinctrl-names = "default";
       current-speed = <115200>;
       status = "okay";
   };

System Clock
------------

The validated reset clock is the internal HSI at 64 MHz. The H78X SoC DTS
therefore declares ``clock-frequency = <64000000>`` for the RCC provider.

Instruction Memory
------------------

The Cortex-M7 build target uses the vendor "download to Flash, copy to ITCM"
model.  Code is linked with its load address in the ``0x15000000`` xSPI Flash
window and its virtual address in the instruction TCM at ``0x00000000``.
The reset vector, the ``SystemInit()`` hook and the boot copy path execute
from Flash; the kernel, the application, the drivers and the C library code
built as part of the image are copied to ITCM during boot and then execute
from there, which keeps instruction fetches off the xSPI bus.

The runtime vector table is linked in ITCM after the relocated text and
copied there during boot by the generic Cortex-M vector-table relocation
(:kconfig:option:`CONFIG_SRAM_VECTOR_TABLE` with
:kconfig:option:`CONFIG_ARM_VECTOR_TABLE_ITCM`); VTOR is then programmed to
the ITCM copy.  The reset vector in Flash is only used until that copy
completes.

Zephyr's vector table has ``16 + CONFIG_NUM_IRQS`` entries (250 here, indices
0-249).  Entry 15 already holds the kernel SysTick ISR, so the vendor SDK's
extra ``SysTick_Handler`` slot at index 250 and its
``pDestVect[15] = pSrcVect[250]`` fixup do not apply to this table; copying
from index 250 would read past the end of the Zephyr table.

How much of the 1 MiB TCM SRAM is ITCM is a property of the part, not of the
image: the split is held in OTP and reported through the OTP controller.
:dtcompatible:`zephyr,memory-region` ``ITCM`` in the SoC DTSI describes the
split the image is linked for, and :kconfig:option:`CONFIG_N32H78X_TCM_SIZE`
is the value handed to the vendor ``SystemInit()``, so an image does not
inherit the split left behind by whatever ran on the part before.  The two
must agree: the SoC stops during boot if the active split provides less ITCM
than the image is linked for.  The relocated files are listed in
``soc/nsing/nsing_n32/n32h78x/CMakeLists.txt``.

C library code supplied pre-compiled by the toolchain cannot be relocated and
continues to execute from Flash.

The Cortex-M4 build target is not affected: it keeps relocating its text into
AHB SRAM.

Flashing
========

.. code-block:: console

   west build -b n32h787xib7_stb/n32h787/cm7 samples/hello_world
   west flash --runner jlink

The CM7 runner uses J-Link SWD with the ``N32H787XI_M7`` device name.
The CM4 image is built separately:

.. code-block:: console

   west build -b n32h787xib7_stb/n32h787/cm4 samples/hello_world

The Cortex-M7 image is linked at ``0x15000000`` and the Cortex-M4 image at
``0x15080000``; each image has a 512 KiB flash window.  Flash the Cortex-M7
image normally, then program the
Cortex-M4 image through the Cortex-M7 access port with J-Link Commander:

.. code-block:: console

   JLinkExe -device N32H787XI_M7 -if SWD -speed 100
   J-Link> r
   J-Link> loadbin build-cm4/zephyr/zephyr.bin 0x15080000
   J-Link> r
   J-Link> g

Do not select the Cortex-M4 J-Link device (``N32H787XI_M4``) while the
Cortex-M4 is held in reset: the probe cannot power up its debug port in that
state.  Once a Cortex-M7 image has released the Cortex-M4, the runner can
program and start a Cortex-M4 image.  Do not mass erase the device when
updating Cortex-M4 alone, because an erase of the Cortex-M7 flash region also
removes the Cortex-M4 image.

After any system reset the Cortex-M4 is held in reset again.  The
Cortex-M7 image must release it with the SDK-compatible sequence::

   RCC_EnableCM4(0x15080000);

The Cortex-M7 console on USART1 is only needed for the Cortex-M7 image's
own output; observe the Cortex-M4 image on USART3 (PD8/PD9) instead.

Testing
-------

Tests can run on hardware through Twister's device testing.  Describe the
board and the serial adapter attached to the console of the core under test
in a hardware map:

.. code-block:: yaml

   - platform: n32h787xib7_stb/n32h787/cm4
     id: "59700618"
     product: J-Link
     runner: jlink
     connected: true
     serial: /dev/ttyUSB0

Then run:

.. code-block:: console

   west twister --device-testing --hardware-map n32h787.yaml \
     -p n32h787xib7_stb/n32h787/cm4 \
     -T tests/drivers/uart/nsing -T samples/nsing/n32h7/bringup \
     --west-flash="--device=N32H787XI_M7,--start"

The Cortex-M4 console is USART3 on PD8/PD9, so ``serial`` names the adapter
connected to those pins.  Twister programs the Cortex-M4 image with the
board's J-Link runner, which needs a Cortex-M7 image in flash that releases
the Cortex-M4, for example the bring-up sample built with
``cm7_product.conf``.  Flash that image first; a test that drives USART3, USART4 or
USART5 from the Cortex-M4 needs the quiet companion described below.

The Cortex-M4 image is linked in its independent ``0x15080000`` xSPI window.
The carrier board runner cannot start it while the Cortex-M4 is held in
reset, so program the image through the Cortex-M7 access port and start it
with the Cortex-M7 by overriding the runner device:

.. code-block:: console

   west twister --device-testing --hardware-map n32h787.yaml \
     -p n32h787xib7_stb/n32h787/cm4 \
     -T tests/drivers/uart/nsing \
     --west-flash="--device=N32H787XI_M7,--start"

``tests/drivers/uart/nsing`` keeps the console on USART1 (PA9/PA10) and drives
USART4 (PC6/PC7) and USART5 (PE3/PE2) through external cross-over wiring:
connect PC6 to PE2 and PE3 to PC7, with a common ground. The suite skips the
loopback cases when the wiring is not installed.

The CM7 companion must not drive USART3, USART4 or USART5 while a CM4 test
uses them.  If a companion image also enables a console on shared pins, build
it with ``cm7_quiet.conf``, which keeps the Cortex-M7 console and its RX echo
interrupt disabled:

.. code-block:: console

   west build -b n32h787xib7_stb/n32h787/cm7 samples/nsing/n32h7/bringup \
     -d build-cm7-quiet \
     -- -DEXTRA_CONF_FILE="uart.conf;cm7_product.conf;cm7_quiet.conf"
   west flash -d build-cm7-quiet

The standalone ``pytest/test_uart_rx_burst.py`` sends bursts of 9 to 200
bytes to the console and checks that every byte is echoed, covering the
receive FIFO overflow seen when the Cortex-M4 executes from xSPI flash.

Debugging
=========

Use the J-Link runner or connect directly with:

.. code-block:: console

   JLinkExe -device N32H787XI_M7 -if SWD -speed 100


N32H7 GPIO and EXTI
===================

The N32H787XIB7-STB board enables the shared N32H7 GPIO, EXTI, pinctrl and
clock drivers on both cores.  The same driver sources compile for the
single-core N32H76x series and the dual-core N32H78x series.

Dual-core boot and global lock
------------------------------

The Cortex-M4 has no standalone boot mode.  It is started and released by the
Cortex-M7 image after the Cortex-M7 clock, AFIO, GPIO/EXTI initialization and
the DCMU channel 3 global lock manager are ready:

* DCMU channel 3 is reserved for ``n32h7_lock_acquire()`` and related
  APIs (single global logical lock, ``lock_id = 0``).  Application mailbox
  channels are limited to 0–2 and ``mbox_max_channels_get()`` returns 3.
* ``nsing,lock-channel = <3>`` is set in the board DTS for both images.
* The shared control block v3 is located at ``0x3001f000`` (non-cacheable)
  and stores per-core EXTI/GPIO ownership and diagnostics.
* SEMA4 is never enabled or accessed (hardware IP issue).
* PLOCK is not exposed, matching the STM32 Zephyr pinctrl/GPIO approach.

The Cortex-M7 must run before releasing the Cortex-M4.  Pair the two images
through sysbuild; see the ``samples/nsing/n32h7/dual_core`` sample and the
``drivers.gpio.nsing_n32h7_dual`` test.

GPIO electrical modes
---------------------

* ANAEN is set only for analog mode pins that have an analog peripheral
  channel; non-analog and ``GPIO_DISCONNECTED`` clear both base and ``_C``
  bits.
* HS PAD modes support ``nsing,hs-mode``, ``nsing,hs-vref-disable`` and
  ``nsing,hs-mode-disable`` with safe DSN/DSP/DS transition ordering.
* Drive strength is encoded per 3.3V, 5V and HS pad tables; unsupported
  values return ``-EINVAL``.
* AFIO electrical registers are not included in GPIO save/restore; they stay
  enabled and are expected to be retained across low-power states.

Testing
-------

The board is supported by the official GPIO suites (``gpio_basic_api``,
``gpio_api_1pin``, ``gpio_get_direction``, ``gpio_hogs``,
``gpio_pin_range``, ``gpio_reserved_ranges``) and the N32H7-specific suites
under ``tests/drivers/gpio/nsing_n32h7``, ``nsing_n32h7_l3``,
``nsing_n32h7_dual``, ``nsing_n32h7_static`` and
``tests/drivers/pinctrl/nsing_n32h7``.

GPIO loopback wiring for ``nsing_n32h7_l3`` and ``gpio_basic_api`` uses one
jumper pair per port (``gpio_basic_api`` uses PB0/PB1)::

   PA5-PA6   PB0-PB1   PC4-PC5   PD10-PD11  PE0-PE1
   PF0-PF1   PG0-PG1   PH2-PH3   PI0-PI1    PJ0-PJ1   PK0-PK1

The dual-core hardware runner builds, merges, flashes and captures both
consoles::

   python3 tests/drivers/gpio/nsing_n32h7_dual/run_dual_test.py \
     --build --cm7-serial /dev/ttyACM0 --cm4-serial /dev/ttyUSB0

The static invariants are available as a Twister pytest scenario::

   west twister -T tests/drivers/gpio/nsing_n32h7_static \
     -p native_sim/native/64 -p n32h76x_stb/n32h76x \
     -p n32h787xib7_stb/n32h787/cm7 -p n32h787xib7_stb/n32h787/cm4

Limitations and error semantics
-------------------------------

The N32H7 GPIO, pinctrl and EXTI drivers share a single global lock on
N32H78x and use per-port short locks on both series.  Callers can observe
the following documented error and concurrency semantics:

* A GPIO/EXTI operation attempted from ISR context while the global lock is
  held returns ``-EBUSY``; the ISR path never blocks on the global lock.
  Thread context waits are bounded and return ``-ETIMEDOUT`` on contention
  timeout, ``-EDEADLK`` for recursive acquisition from the same thread,
  ``-ENODEV`` when the lock manager is unavailable or suspended, and ``-EIO``
  for peer-reset/session failures.  The port guard returns ``-EIO`` when a
  runtime-PM transition cannot be completed.
* EXTI pending bits are single-latch W1C flags: a line must be unmasked to
  set PEND, a single write-1-to-clear operation clears only the selected
  line, and PM suspend/resume does not fabricate pending state.  Software
  interrupts follow the same latch semantics.
* Level-triggered GPIO interrupts and open-source output modes are not
  supported and return ``-ENOTSUP``.  ``GPIO_DISCONNECTED`` requires analog
  mode with no pull, drive or HS/ANAEN flags.
* GPIOK implements pins 0-7 only; pins 8-15 return ``-EINVAL``.  The same
  ``-EINVAL`` applies to out-of-range ports/pins, reserved pinmux bits,
  invalid drive-strength values and unsupported combinations such as
  ``nsing,analog-channel-c`` on a pin without a ``_C`` channel.
* ``pinctrl_configure_pins()`` validates the complete pin group before
  writing any register.  A runtime failure during the apply pass (PM/clock,
  lock or peer-owner failure) returns an error and releases the PM holds of
  earlier pins, but earlier pins remain configured; callers must treat the
  group as partially applied and reconfigure it.
* A pin or EXTI line already owned by the peer core returns ``-EBUSY``.
  Peer reset clears the peer owner tables and revokes stale ownership;
  applications must reconfigure after the peer re-handshakes.
* PM/STOP entry requires all runtime-PM references and pending lock state to
  be quiesced; ``n32h7_lock_quiesce()`` returns ``-EBUSY`` while a peer owns
  or waits for the lock.  The AFIO electrical registers are retained across
  low-power states and are intentionally excluded from GPIO save/restore.
* The shared control block and DCMU channel 3 are reserved for the global
  lock; application mailbox channels are 0-2.  SEMA4 and PLOCK are not used.
