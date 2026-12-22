# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Nations Technologies

# The TCM split is a property of the part, not of the image: without a
# programmed value the SoC keeps whatever OTP reports and ITCM can stay
# disabled entirely.  Feed the vendor SystemInit() the split this image is
# linked for instead of inheriting it from whatever ran before.
zephyr_compile_definitions(USING_TCM)
zephyr_compile_definitions(TCM_SIZE_VALUE=${CONFIG_N32H78X_TCM_SIZE})

# soc.c stays in its own library and therefore in Flash: soc_reset_hook() is
# called from the reset vector, before the ITCM copy has run.  Keeping it out
# of the 'zephyr' library keeps it out of the whole-image relocation below.
zephyr_library()
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common/n32h7
                 ${CMAKE_CURRENT_BINARY_DIR}/common_n32h7)
zephyr_library_sources(soc.c power.c)
# Relocation filters are anchored to .text.* so they never match
# .kobject_data.text*; that section belongs to the flash kobject text area,
# and moving it shifts the pre0/final link layout and invalidates the
# generated ISR table pointers under CONFIG_USERSPACE.
if(CONFIG_SOC_N32H787_CM4)
  # The Cortex-M4 fetches from the xSPI window at roughly 1,100-2,000 cycles
  # per instruction, so code running from there while interrupts are masked
  # stalls the 8-byte USART RX FIFO long enough to overflow it.  The vendor SDK
  # runs the whole CM4 application from AHB SRAM; do the same for the kernel,
  # the application and the interrupt paths below, and copy them at boot with
  # the code relocation mechanism.  Relocate text only: data, BSS and stacks
  # stay in the RAM region, and reset-rom-start.ld reserves the matching RX
  # MPU window for the relocated text.
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/drivers/timer/cortex_m_systick.c
    FILTER "^\\.text\\."
    LOCATION SRAMCODE)

  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/isr_wrapper.c
    FILTER "^\\.text\\."
    LOCATION SRAMCODE)

  # Exception exit runs on every interrupt return, between the interrupt
  # handler and the next USART RX interrupt.
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/exc_exit.c
    FILTER "^\\.text\\."
    LOCATION SRAMCODE)

  # The kernel runs the timeout and interrupt-exit paths; application code
  # runs the UART callbacks in interrupt context.
  zephyr_code_relocate(LIBRARY kernel LOCATION SRAMCODE FILTER "^\\.text\\.")
  zephyr_code_relocate(LIBRARY app LOCATION SRAMCODE FILTER "^\\.text\\.")

  if(CONFIG_UART_N32H7)
    # The USART driver and the standard peripheral library functions it calls
    # are the RX hot path.
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/serial/uart_n32h7.c
      FILTER "^\\.text\\."
      LOCATION SRAMCODE)
    zephyr_code_relocate(
      FILES ${ZEPHYR_HAL_NSING_MODULE_DIR}/n32h78x/n32h7xx_std_periph_driver/src/n32h7xx_usart.c
      FILTER "^\\.text\\."
      LOCATION SRAMCODE)
  endif()

  if(CONFIG_SOC_FLASH_N32H7)
    # The SIP flash driver must not execute from the flash it is erasing.
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/flash/flash_n32h7.c
      FILTER "^\\.text\\."
      LOCATION SRAMCODE)
  endif()

  # Shared N32H7 lock/GPIO/EXTI/pinctrl hot paths and PM hooks must run from
  # AHB SRAM on CM4 (xSPI instruction fetch is too slow for ISR/lock paths).
  if(CONFIG_GPIO_N32H7 OR CONFIG_INTC_EXTI_N32H7 OR CONFIG_PINCTRL_N32H7)
    zephyr_code_relocate(
      FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_gpioport.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
    zephyr_code_relocate(
      FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_owner.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
  zephyr_code_relocate(
    FILES ${CMAKE_CURRENT_LIST_DIR}/power.c
    FILTER "^\\.text\\." LOCATION SRAMCODE)
  if(CONFIG_CLOCK_CONTROL_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/clock_control/clock_n32h7.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
  if(CONFIG_GPIO_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/gpio/gpio_n32h7.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
  if(CONFIG_INTC_EXTI_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/interrupt_controller/intc_exti_n32h7.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
  if(CONFIG_GPIO_INTC_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/interrupt_controller/intc_gpio_n32h7.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
  if(CONFIG_MBOX_N32H7_DCMU)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/mbox/mbox_n32h7_dcmu.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
  if(CONFIG_PINCTRL_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/pinctrl/pinctrl_n32h7.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
  if(CONFIG_N32H7_LOCK)
    zephyr_code_relocate(
      FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_lock.c
      FILTER "^\\.text\\." LOCATION SRAMCODE)
  endif()
else()
  # CM7 runs its code from ITCM: text is linked with its VMA in ITCM
  # (0x00000000) and its LMA in the xSPI Flash window, and copied to ITCM at
  # boot by the code relocation mechanism.  This mirrors the vendor "download
  # to Flash, copy to ITCM" model and keeps instruction fetches off the slow
  # xSPI bus.  Relocate text only; data, BSS and stacks stay in the RAM
  # region, and reset-rom-start.ld reserves the matching RX MPU window.  The
  # reset vector, the SystemInit hook and the boot copy path stay in Flash
  # because they must run before the ITCM copy.

  # Whole-image relocation: every library that only runs after the boot copy
  # has completed is moved to ITCM.  The library targets are not created yet
  # when this directory is configured, so they cannot be probed with
  # if(TARGET); guard the optional ones with the Kconfig symbol that creates
  # them instead.
  # NOKEEP keeps --gc-sections effective for the relocated libraries; without
  # it every section of a relocated library would be kept and an unused heap,
  # logging or printf path would be linked into the image.
  zephyr_code_relocate(LIBRARY kernel LOCATION ITCM FILTER "^\\.text\\." NOKEEP)
  zephyr_code_relocate(LIBRARY app LOCATION ITCM FILTER "^\\.text\\." NOKEEP)
  zephyr_code_relocate(LIBRARY zephyr LOCATION ITCM FILTER "^\\.text\\." NOKEEP)
  zephyr_code_relocate(LIBRARY lib__libc__common LOCATION ITCM
                       FILTER "^\\.text\\." NOKEEP)
  if(CONFIG_PICOLIBC)
    zephyr_code_relocate(LIBRARY lib__libc__picolibc LOCATION ITCM
                         FILTER "^\\.text\\." NOKEEP)
  endif()
  if(CONFIG_ARM_MPU)
    zephyr_code_relocate(LIBRARY arch__arm__core__mpu LOCATION ITCM
                         FILTER "^\\.text\\." NOKEEP)
  endif()
  if(CONFIG_CONSOLE)
    zephyr_code_relocate(LIBRARY drivers__console LOCATION ITCM
                         FILTER "^\\.text\\." NOKEEP)
  endif()
  if(CONFIG_PINCTRL)
    zephyr_code_relocate(LIBRARY drivers__pinctrl LOCATION ITCM
                         FILTER "^\\.text\\." NOKEEP)
  endif()

  # Remaining arch/arm/core files.  nmi.c and nmi_on_reset.S stay in Flash: an
  # NMI can arrive before the ITCM copy has run.
  foreach(itcm_arch_c_file __aeabi_atexit.c elf.c fatal.c gdbstub.c
                           irq_offload.c stacktrace.c tls.c userspace.S)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/arch/arm/core/${itcm_arch_c_file}
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endforeach()

  # Cortex-M kernel runtime.  reset.S (reset vector), prep_c.c (z_prep_c calls
  # arch_data_copy), scb.c (z_arm_init_arch_hw_at_boot runs from reset.S) and
  # vector_table.S stay in Flash because they execute before the copy.
  foreach(itcm_file fault.c fault_s.S irq_init.c irq_manage.c irq_relay.S
                    swap_helper.S svc.S thread.c thread_abort.c cpu_idle.c
                    cache.c timing.c fpu.c debug.c arm-m-switch.c coredump.c
                    pm_s2ram.c pm_s2ram_asm.S)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/${itcm_file}
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endforeach()

  # Interrupt entry and exit run on every exception.
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/isr_wrapper.c
    FILTER "^\\.text\\."
    LOCATION ITCM)
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/exc_exit.c
    FILTER "^\\.text\\."
    LOCATION ITCM)

  # System tick timer.
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/drivers/timer/cortex_m_systick.c
    FILTER "^\\.text\\."
    LOCATION ITCM)

  # N32H7 peripheral drivers.  Only USART and RCC have standard-peripheral
  # -library translation units that this SoC builds; the clock, GPIO, mailbox
  # and watchdog drivers program their registers directly.
  if(CONFIG_UART_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/serial/uart_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()
  if(CONFIG_USE_NSING_USART)
    zephyr_code_relocate(
      FILES ${ZEPHYR_HAL_NSING_MODULE_DIR}/n32h78x/n32h7xx_std_periph_driver/src/n32h7xx_usart.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()
  if(CONFIG_USE_NSING_RCC)
    zephyr_code_relocate(
      FILES ${ZEPHYR_HAL_NSING_MODULE_DIR}/n32h78x/n32h7xx_std_periph_driver/src/n32h7xx_rcc.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  if(CONFIG_CLOCK_CONTROL_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/clock_control/clock_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  zephyr_code_relocate(
    FILES ${CMAKE_CURRENT_LIST_DIR}/power.c
    FILTER "^\\.text\\."
    LOCATION ITCM)
  if(CONFIG_GPIO_N32H7 OR CONFIG_INTC_EXTI_N32H7 OR CONFIG_PINCTRL_N32H7)
    zephyr_code_relocate(
      FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_gpioport.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
    zephyr_code_relocate(
      FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_owner.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()
  if(CONFIG_N32H7_LOCK)
    zephyr_code_relocate(
      FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_lock.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()
  if(CONFIG_INTC_EXTI_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/interrupt_controller/intc_exti_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()
  if(CONFIG_GPIO_INTC_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/interrupt_controller/intc_gpio_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  if(CONFIG_GPIO_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/gpio/gpio_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  if(CONFIG_MBOX_N32H7_DCMU)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/mbox/mbox_n32h7_dcmu.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  if(CONFIG_WDT_N32H7_IWDG)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/watchdog/wdt_iwdg_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  if(CONFIG_WDT_N32H7_WWDG)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/watchdog/wdt_wwdg_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  if(CONFIG_PINCTRL_N32H7)
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/pinctrl/pinctrl_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()

  if(CONFIG_SOC_FLASH_N32H7)
    # The SIP flash driver must not execute from the flash it is erasing.
    zephyr_code_relocate(
      FILES ${ZEPHYR_BASE}/drivers/flash/flash_n32h7.c
      FILTER "^\\.text\\."
      LOCATION ITCM)
  endif()
endif()
zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR})
zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR}/../common/n32h7)
if(CONFIG_SOC_N32H787_CM4)
  zephyr_compile_definitions(CORE_CM4)
  # The vendor CM4 CMSIS names SCB->SHP; Zephyr's Cortex-M code uses SHPR.
  zephyr_compile_definitions(SHPR=SHP)
else()
  zephyr_compile_definitions(CORE_CM7)
endif()
zephyr_linker_sources(ROM_START reset-rom-start.ld)
set(SOC_LINKER_SCRIPT
    ${ZEPHYR_BASE}/include/zephyr/arch/arm/cortex_m/scripts/linker.ld
    CACHE INTERNAL "")
