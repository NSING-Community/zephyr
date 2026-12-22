/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 *
 * N32H78x system PM hooks.  N32H76x does not compile this file.
 */

#include <zephyr/kernel.h>
#include <zephyr/pm/pm.h>
#include <zephyr/sys/printk.h>
#include <errno.h>

#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_lock.h>
#include <n32h7_lock_dcmu.h>

#if defined(CORE_CM4)
#define N32H78X_PWR_CTRL1_PDS    PWR_M4CTRL1_PDS
#define N32H78X_PWR_CTRL2_STOP2  PWR_M4CTRL2_STOP2EN
#define N32H78X_PWR_CTRL1_WKUPF  PWR_M4CTRL1_CWKUPF
#else
#define N32H78X_PWR_CTRL1_PDS    PWR_M7CTRL1_PDS
#define N32H78X_PWR_CTRL2_STOP2  PWR_M7CTRL2_STOP2EN
#define N32H78X_PWR_CTRL1_WKUPF  PWR_M7CTRL1_CWKUPF
#endif

static bool n32h78x_is_stop_state(enum pm_state state)
{
	/* Zephyr's PM_STATE_SUSPEND_TO_IDLE maps to the N32H7 STOP0/STOP2
	 * states (substate_id 0 = STOP0, 1 = STOP2); PM_STATE_STANDBY maps to
	 * the N32H7 STANDBY state.
	 */
	return state == PM_STATE_SUSPEND_TO_IDLE || state == PM_STATE_STANDBY;
}

static void n32h78x_pwr_clock_on(void)
{
	if ((RCC->AHB5EN2 & RCC_AHB5EN2_PWREN) == 0U) {
		RCC->AHB5EN2 |= RCC_AHB5EN2_PWREN;
		__asm__ volatile("dsb sy" ::: "memory");
	}
}

static void n32h78x_pwr_ctrl_regs(volatile uint32_t **ctrl1,
				  volatile uint32_t **ctrl2)
{
#if defined(CORE_CM4)
	*ctrl1 = &PWR->M4CTRL1;
	*ctrl2 = &PWR->M4CTRL2;
#else
	*ctrl1 = &PWR->M7CTRL1;
	*ctrl2 = &PWR->M7CTRL2;
#endif
}

/* The DCMU manual requires EPF to be clear before executing a low-power
 * instruction.  Poll with a bounded budget; the caller skips STOP on timeout.
 */
static int n32h78x_dcmu_epf_wait(void)
{
#if defined(CONFIG_N32H7_DCMU_LOCK)
	for (uint32_t i = 0U; i < 1000U; i++) {
		if ((DCMU->STS & DCMU_STS_EPF) == 0U) {
			return 0;
		}
		k_busy_wait(1U);
	}
	return -EBUSY;
#else
	return 0;
#endif
}

static void n32h78x_enter_stop(bool stop2)
{
	volatile uint32_t *ctrl1;
	volatile uint32_t *ctrl2;
	uint32_t scr;

	n32h78x_pwr_clock_on();
	n32h78x_pwr_ctrl_regs(&ctrl1, &ctrl2);

	*ctrl1 &= ~N32H78X_PWR_CTRL1_PDS;
	if (stop2) {
		*ctrl2 |= N32H78X_PWR_CTRL2_STOP2;
	} else {
		*ctrl2 &= ~N32H78X_PWR_CTRL2_STOP2;
	}

	scr = SCB->SCR;
	SCB->SCR = scr | SCB_SCR_SLEEPDEEP_Msk;
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("isb" ::: "memory");
	__asm__ volatile("wfi" ::: "memory");
	SCB->SCR = scr;
}

static void n32h78x_enter_standby(void)
{
	volatile uint32_t *ctrl1;
	volatile uint32_t *ctrl2;
	uint32_t scr;

	n32h78x_pwr_clock_on();
	n32h78x_pwr_ctrl_regs(&ctrl1, &ctrl2);

	/* Clear pending pin wakeup flags, select STANDBY (PDS=1) and leave
	 * STOP2 disabled.  A real STANDBY wakeup resets the system; restore
	 * the registers if WFI returns without a reset.
	 */
	*ctrl1 |= N32H78X_PWR_CTRL1_WKUPF;
	*ctrl2 &= ~N32H78X_PWR_CTRL2_STOP2;
	*ctrl1 |= N32H78X_PWR_CTRL1_PDS;

	scr = SCB->SCR;
	SCB->SCR = scr | SCB_SCR_SLEEPDEEP_Msk;
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("isb" ::: "memory");
	__asm__ volatile("wfi" ::: "memory");
	SCB->SCR = scr;
	*ctrl1 &= ~N32H78X_PWR_CTRL1_PDS;
}

void pm_state_set(enum pm_state state, uint8_t substate_id)
{
	bool stop2;

	if (!n32h78x_is_stop_state(state)) {
		return;
	}

#if defined(CONFIG_N32H7_DCMU_LOCK_QUIESCE)
	if (n32h7_lock_quiesce() < 0) {
		/* Abort low-power entry: skip WFI/STOP.  The PM framework still
		 * runs exit_post_ops and resumes devices.
		 */
		return;
	}
#endif

	if (n32h78x_dcmu_epf_wait() < 0) {
		return;
	}

#if defined(CONFIG_N32H7_DCMU_LOCK) && !defined(CONFIG_SOC_N32H787_CM4)
	n32h7_lock_dcmu_set_mgr_suspended(true);
#endif

	if (state == PM_STATE_STANDBY) {
		n32h78x_enter_standby();
	} else {
		stop2 = (substate_id == 1U);
		n32h78x_enter_stop(stop2);
	}
}

void pm_state_exit_post_ops(enum pm_state state, uint8_t substate_id)
{
	ARG_UNUSED(substate_id);

#if defined(CONFIG_N32H7_DCMU_LOCK) && !defined(CONFIG_SOC_N32H787_CM4)
	if (n32h78x_is_stop_state(state)) {
		n32h7_lock_dcmu_set_mgr_suspended(false);
	}
#endif
}
