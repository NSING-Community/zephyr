/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_EXTI_BANK_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_EXTI_BANK_H_

#include <stdint.h>
#include <soc.h>

static inline volatile uint32_t *n32h7_exti_imask(uint8_t bank)
{
#ifdef CORE_CM4
	return &EXTI->M4IMASK[bank];
#else
	return &EXTI->M7IMASK[bank];
#endif
}

static inline volatile uint32_t *n32h7_exti_emask(uint8_t bank)
{
#ifdef CORE_CM4
	return &EXTI->M4EMASK[bank];
#else
	return &EXTI->M7EMASK[bank];
#endif
}

static inline volatile uint32_t *n32h7_exti_pend(uint8_t bank)
{
#ifdef CORE_CM4
	return &EXTI->M4PEND[bank];
#else
	return &EXTI->M7PEND[bank];
#endif
}

static inline volatile uint32_t *n32h7_exti_imask_drc(uint8_t bank)
{
#ifdef CORE_CM4
	return &EXTI->M4IMASK_DRC[bank];
#else
	return &EXTI->M7IMASK_DRC[bank];
#endif
}

static inline volatile uint32_t *n32h7_exti_emask_drc(uint8_t bank)
{
#ifdef CORE_CM4
	return &EXTI->M4EMASK_DRC[bank];
#else
	return &EXTI->M7EMASK_DRC[bank];
#endif
}

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_EXTI_BANK_H_ */
