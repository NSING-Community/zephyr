/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * SoC infrastructure without a struct device or MMU mapping window: the
 * Cortex-M address space is identity-mapped, so peripheral register blocks
 * are accessed through the HAL/DT physical addresses directly.  There is no
 * device_map() operation and no static MMU region entry is required.
 */

#include <zephyr/init.h>
#include <zephyr/devicetree.h>
#include <zephyr/linker/sections.h>
#include <zephyr/arch/arm/misc.h>
#include <soc.h>
#include <n32h7_hal.h>

extern uint32_t SystemCoreClock;

Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h76x_boot_stage;

BUILD_ASSERT(!IS_ENABLED(CONFIG_N32H7_LOCK),
	     "N32H76x single-core must not enable CONFIG_N32H7_LOCK");
BUILD_ASSERT(!IS_ENABLED(CONFIG_N32H7_DCMU_LOCK),
	     "N32H76x single-core must not enable CONFIG_N32H7_DCMU_LOCK");
BUILD_ASSERT(!IS_ENABLED(CONFIG_MBOX_N32H7_DCMU),
	     "N32H76x single-core must not enable DCMU mailbox");
BUILD_ASSERT(!IS_ENABLED(CONFIG_MBOX) || !IS_ENABLED(CONFIG_DT_HAS_NSING_N32H7_DCMU_ENABLED),
	     "N32H76x dtsi must not contain a DCMU node");


#ifdef CONFIG_SOC_RESET_HOOK
void soc_reset_hook(void)
{
#if defined(CONFIG_ARM_MPU)
	/* A debugger-initiated hot reset may leave the MPU enabled.  Disable it
	 * before the vendor SystemInit() calls the boot ROM, whose unaligned
	 * accesses are only permitted when that memory is Normal (not Device).
	 */
	ARM_MPU_Disable();
	__DSB();
	__ISB();
#endif
	n32h76x_boot_stage = 0x4E363201U;
	SystemInit();
	SystemCoreClock = 64000000U;
	n32h76x_boot_stage = 0x4E363202U;
}
#endif

void soc_early_init_hook(void)
{
	/* Single-core N32H76x: only M7 AFIOEN + EXTIEN; no DCMU/SEMA4/shared. */
	n32h7_clock_early_gates();
	n32h76x_boot_stage = 0x4E363203U;
}

#ifdef CONFIG_N32H76X_DISABLE_WFI
bool z_arm_on_enter_cpu_idle(void)
{
	return false;
}
#endif
