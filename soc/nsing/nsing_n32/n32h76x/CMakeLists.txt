# Copyright (c) 2026 Nations Technologies
# SPDX-License-Identifier: Apache-2.0

# N32H76x single-core Cortex-M7 shares the N32H7 IP with N32H78x.  There is
# no CM4 image and no SRAMCODE relocation on this series.

zephyr_compile_definitions(USING_TCM)
zephyr_compile_definitions(TCM_SIZE_VALUE=${CONFIG_N32H76X_TCM_SIZE})

zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR})
zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR}/../common/n32h7)
zephyr_library()
zephyr_library_sources(soc.c)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common/n32h7
                 ${CMAKE_CURRENT_BINARY_DIR}/common_n32h7)

zephyr_compile_definitions(CORE_CM7)
zephyr_linker_sources(ROM_START reset-rom-start.ld)
set(SOC_LINKER_SCRIPT
    ${ZEPHYR_BASE}/include/zephyr/arch/arm/cortex_m/scripts/linker.ld
    CACHE INTERNAL "")

# ITCM relocation: all code that runs after the boot copy is moved to ITCM.
# Anchor the filter so it does not match .kobject_data.text* sections; those
# must stay in the flash kobject text area or the pre0/final link layout
# shifts and the generated ISR table pointers become stale.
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
foreach(itcm_arch_c_file __aeabi_atexit.c elf.c fatal.c gdbstub.c
                         irq_offload.c stacktrace.c tls.c userspace.S)
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/arch/arm/core/${itcm_arch_c_file}
    FILTER "^\\.text\\."
    LOCATION ITCM)
endforeach()
foreach(itcm_file fault.c fault_s.S irq_init.c irq_manage.c irq_relay.S
                  swap_helper.S svc.S thread.c thread_abort.c cpu_idle.c
                  cache.c timing.c fpu.c debug.c arm-m-switch.c coredump.c
                  pm_s2ram.c pm_s2ram_asm.S)
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/${itcm_file}
    FILTER "^\\.text\\."
    LOCATION ITCM)
endforeach()
zephyr_code_relocate(FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/isr_wrapper.c
                     FILTER "^\\.text\\." LOCATION ITCM)
zephyr_code_relocate(FILES ${ZEPHYR_BASE}/arch/arm/core/cortex_m/exc_exit.c
                     FILTER "^\\.text\\." LOCATION ITCM)
zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/timer/cortex_m_systick.c
                     FILTER "^\\.text\\." LOCATION ITCM)
if(CONFIG_UART_N32H7)
  zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/serial/uart_n32h7.c
                       FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_USE_NSING_USART)
  zephyr_code_relocate(
    FILES ${ZEPHYR_HAL_NSING_MODULE_DIR}/n32h78x/n32h7xx_std_periph_driver/src/n32h7xx_usart.c
    FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_USE_NSING_RCC)
  # NOKEEP lets --gc-sections drop vendor M4/DCMU helpers that are not
  # referenced by the single-core N32H76x image.
  zephyr_code_relocate(
    FILES ${ZEPHYR_HAL_NSING_MODULE_DIR}/n32h78x/n32h7xx_std_periph_driver/src/n32h7xx_rcc.c
    FILTER "^\\.text\\." LOCATION ITCM NOKEEP)
endif()
if(CONFIG_CLOCK_CONTROL_N32H7)
  zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/clock_control/clock_n32h7.c
                       FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_GPIO_N32H7)
  zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/gpio/gpio_n32h7.c
                       FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_INTC_EXTI_N32H7)
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/drivers/interrupt_controller/intc_exti_n32h7.c
    FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_GPIO_INTC_N32H7)
  zephyr_code_relocate(
    FILES ${ZEPHYR_BASE}/drivers/interrupt_controller/intc_gpio_n32h7.c
    FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_PINCTRL_N32H7)
  zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/pinctrl/pinctrl_n32h7.c
                       FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_WDT_N32H7_IWDG)
  zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/watchdog/wdt_iwdg_n32h7.c
                       FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_WDT_N32H7_WWDG)
  zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/watchdog/wdt_wwdg_n32h7.c
                       FILTER "^\\.text\\." LOCATION ITCM)
endif()

if(CONFIG_SOC_FLASH_N32H7)
  zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/flash/flash_n32h7.c
                       FILTER "^\\.text\\." LOCATION ITCM)
endif()
if(CONFIG_GPIO_N32H7 OR CONFIG_INTC_EXTI_N32H7 OR CONFIG_PINCTRL_N32H7)
  zephyr_code_relocate(
    FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_gpioport.c
    FILTER "^\\.text\\." LOCATION ITCM)
  zephyr_code_relocate(
    FILES ${CMAKE_CURRENT_LIST_DIR}/../common/n32h7/n32h7_owner.c
    FILTER "^\\.text\\." LOCATION ITCM)
endif()
