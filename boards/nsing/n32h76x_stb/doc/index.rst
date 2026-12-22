.. SPDX-License-Identifier: Apache-2.0
.. Copyright (c) 2026 Nations Technologies


.. _n32h76x_stb:

NATIONS N32H76X-STB (placeholder)
#################################

Overview
********

The N32H76x is the single-core Cortex-M7 series sharing the N32H7 GPIO,
EXTI, AFIO and RCC IP with the dual-core N32H78x series.  This placeholder
board target is used to build and validate the shared N32H7 driver sources
without any DCMU, mailbox or shared control block dependency.  Replace the
board name, memory map and pin mapping with the actual N32H76x hardware when
it becomes available.

Hardware
********

* N32H76x single-core Cortex-M7 MCU
* On-chip flash and SRAM
* SWD/J-Link debug interface (SEGGER device name ``N32H765II``)
* USART1 console on PA9/PA10
* Test wiring convention for N32H765IIB7_STB V1.1: LED1=PF10, LED2=PA2,
  LED3=PA3, KEY1/2/3=PC0/PC1/PC2, WKUP=PA0, loopback pairs PA5/PA6,
  PB0/PB1, PC4/PC5, PD12/PD13, PE2/PE3, PF1/PF2, PG0/PG1, PH4/PH5, and
  USART3 PD8/PD9 crossed with USART4 PC6/PC7 (ports I/J/K are not exposed)

Supported Features
==================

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

The single-core build has no ``mbox``, DCMU, ``n32h7_lock`` or shared control
block symbols; the global lock API expands to inline no-ops and only local
short locks are used.

Building and Testing
====================

.. code-block:: console

   west build -b n32h76x_stb/n32h76x samples/nsing/n32h7/bringup \
     -- -DEXTRA_CONF_FILE=h76_product.conf
   west build -b n32h76x_stb/n32h76x tests/drivers/gpio/nsing_n32h7
   west build -b n32h76x_stb/n32h76x tests/drivers/pinctrl/nsing_n32h7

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
