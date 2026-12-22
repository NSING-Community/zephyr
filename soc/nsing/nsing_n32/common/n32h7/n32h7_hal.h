/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_HAL_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_HAL_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/sys/util.h>
#include <zephyr/dt-bindings/clock/n32h7_clock.h>
#include <soc.h>

/* Current-core clock aliases.  N32H76x and N32H78x share the same
 * peripheral IP and the same vendor standard peripheral library.
 */
#ifdef CORE_CM4
#define N32H7_CLOCK_GPIOA     N32H7_M4_CLOCK_GPIOA
#define N32H7_CLOCK_GPIOB     N32H7_M4_CLOCK_GPIOB
#define N32H7_CLOCK_GPIOC     N32H7_M4_CLOCK_GPIOC
#define N32H7_CLOCK_GPIOD     N32H7_M4_CLOCK_GPIOD
#define N32H7_CLOCK_GPIOE     N32H7_M4_CLOCK_GPIOE
#define N32H7_CLOCK_GPIOF     N32H7_M4_CLOCK_GPIOF
#define N32H7_CLOCK_GPIOG     N32H7_M4_CLOCK_GPIOG
#define N32H7_CLOCK_GPIOH     N32H7_M4_CLOCK_GPIOH
#define N32H7_CLOCK_GPIOI     N32H7_M4_CLOCK_GPIOI
#define N32H7_CLOCK_GPIOJ     N32H7_M4_CLOCK_GPIOJ
#define N32H7_CLOCK_GPIOK     N32H7_M4_CLOCK_GPIOK
#define N32H7_CLOCK_AFIO      N32H7_M4_CLOCK_AFIO
#define N32H7_CLOCK_GPIOA_LP  N32H7_M4_CLOCK_GPIOA_LP
#define N32H7_CLOCK_GPIOB_LP  N32H7_M4_CLOCK_GPIOB_LP
#define N32H7_CLOCK_GPIOC_LP  N32H7_M4_CLOCK_GPIOC_LP
#define N32H7_CLOCK_GPIOD_LP  N32H7_M4_CLOCK_GPIOD_LP
#define N32H7_CLOCK_GPIOE_LP  N32H7_M4_CLOCK_GPIOE_LP
#define N32H7_CLOCK_GPIOF_LP  N32H7_M4_CLOCK_GPIOF_LP
#define N32H7_CLOCK_GPIOG_LP  N32H7_M4_CLOCK_GPIOG_LP
#define N32H7_CLOCK_GPIOH_LP  N32H7_M4_CLOCK_GPIOH_LP
#define N32H7_CLOCK_GPIOI_LP  N32H7_M4_CLOCK_GPIOI_LP
#define N32H7_CLOCK_GPIOJ_LP  N32H7_M4_CLOCK_GPIOJ_LP
#define N32H7_CLOCK_GPIOK_LP  N32H7_M4_CLOCK_GPIOK_LP
#define N32H7_CLOCK_AFIO_LP   N32H7_M4_CLOCK_AFIO_LP
#else
#define N32H7_CLOCK_GPIOA     N32H7_M7_CLOCK_GPIOA
#define N32H7_CLOCK_GPIOB     N32H7_M7_CLOCK_GPIOB
#define N32H7_CLOCK_GPIOC     N32H7_M7_CLOCK_GPIOC
#define N32H7_CLOCK_GPIOD     N32H7_M7_CLOCK_GPIOD
#define N32H7_CLOCK_GPIOE     N32H7_M7_CLOCK_GPIOE
#define N32H7_CLOCK_GPIOF     N32H7_M7_CLOCK_GPIOF
#define N32H7_CLOCK_GPIOG     N32H7_M7_CLOCK_GPIOG
#define N32H7_CLOCK_GPIOH     N32H7_M7_CLOCK_GPIOH
#define N32H7_CLOCK_GPIOI     N32H7_M7_CLOCK_GPIOI
#define N32H7_CLOCK_GPIOJ     N32H7_M7_CLOCK_GPIOJ
#define N32H7_CLOCK_GPIOK     N32H7_M7_CLOCK_GPIOK
#define N32H7_CLOCK_AFIO      N32H7_M7_CLOCK_AFIO
#define N32H7_CLOCK_GPIOA_LP  N32H7_M7_CLOCK_GPIOA_LP
#define N32H7_CLOCK_GPIOB_LP  N32H7_M7_CLOCK_GPIOB_LP
#define N32H7_CLOCK_GPIOC_LP  N32H7_M7_CLOCK_GPIOC_LP
#define N32H7_CLOCK_GPIOD_LP  N32H7_M7_CLOCK_GPIOD_LP
#define N32H7_CLOCK_GPIOE_LP  N32H7_M7_CLOCK_GPIOE_LP
#define N32H7_CLOCK_GPIOF_LP  N32H7_M7_CLOCK_GPIOF_LP
#define N32H7_CLOCK_GPIOG_LP  N32H7_M7_CLOCK_GPIOG_LP
#define N32H7_CLOCK_GPIOH_LP  N32H7_M7_CLOCK_GPIOH_LP
#define N32H7_CLOCK_GPIOI_LP  N32H7_M7_CLOCK_GPIOI_LP
#define N32H7_CLOCK_GPIOJ_LP  N32H7_M7_CLOCK_GPIOJ_LP
#define N32H7_CLOCK_GPIOK_LP  N32H7_M7_CLOCK_GPIOK_LP
#define N32H7_CLOCK_AFIO_LP   N32H7_M7_CLOCK_AFIO_LP
#endif

/* DCMU helpers (N32H78x dual-core paths only; N32H76x never calls them). */
#define N32H7_DCMU_MSG_CM7_ALIVE 0x00000001U
#define N32H7_DCMU_MSG_CM7_READY 0x00000002U
#define N32H7_DCMU_MSG_CM4_READY 0x00000010U
#define N32H7_DCMU_MSG_CM4_HEARTBEAT 0x00000020U

static inline void n32h7_dcmu_enable(void)
{
#ifdef CORE_CM4
	RCC->CFG4 |= RCC_CFG4_DCMUM4CLKEN;
#else
	RCC->CFG4 |= RCC_CFG4_DCMUM7CLKEN;
#endif
}

static inline void n32h7_dcmu_reset(void)
{
	RCC->CFG4 |= RCC_CFG4_DCMURST;
	RCC->CFG4 &= ~RCC_CFG4_DCMURST;
	__asm__ volatile("dsb" ::: "memory");
}

static inline bool n32h7_dcmu_tx_ready(uint8_t index)
{
	return (DCMU->STS & (1U << (23U - index))) != 0U;
}

static inline void n32h7_dcmu_send(uint8_t index, uint32_t message)
{
	if (n32h7_dcmu_tx_ready(index)) {
		DCMU->TXMSG[index] = message;
	}
}

static inline bool n32h7_dcmu_rx_ready(uint8_t index)
{
	return (DCMU->STS & (1U << (27U - index))) != 0U;
}

static inline uint32_t n32h7_dcmu_receive(uint8_t index)
{
	return DCMU->RCVMSG[index];
}

#define N32H7_CM4_BOOTSEL_REG 0x511050ACUL

static inline void n32h7_cm4_release(uint32_t boot_addr)
{
	*(volatile uint32_t *)N32H7_CM4_BOOTSEL_REG = boot_addr;
	RCC->M4RSTREL |= RCC_M4RSTREL_EN;
	__asm__ volatile("dsb" ::: "memory");
	__asm__ volatile("isb" ::: "memory");
}

static inline void n32h7_clock_early_gates(void)
{
#if defined(CORE_CM4)
	if ((RCC->AHB5EN2 & BIT(2)) == 0U) {
		RCC->AHB5EN2 |= BIT(2);
	}
	if ((RCC->APB5EN2 & BIT(15)) == 0U) {
		RCC->APB5EN2 |= BIT(15);
	}
#elif IS_ENABLED(CONFIG_N32H7_DUALCORE)
	RCC->AHB5EN2 |= BIT(3) | BIT(2);
	RCC->APB5EN2 |= BIT(15);
#else
	RCC->AHB5EN2 |= BIT(3);
	RCC->APB5EN2 |= BIT(15);
#endif
}

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_HAL_H_ */
