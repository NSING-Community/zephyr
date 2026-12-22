/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief N32H78x DCMU channel 3 lock ISR hooks (internal SoC API).
 *
 * @cond INTERNAL_HIDDEN
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_DCMU_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_DCMU_H_

#include <stdbool.h>
#include <stdint.h>

#if defined(CONFIG_N32H7_DCMU_LOCK)
void n32h7_lock_dcmu_rx_isr(uint32_t msg);
void n32h7_lock_dcmu_tx_isr(void);
void n32h7_lock_dcmu_start_manager(void);
#else
static inline void n32h7_lock_dcmu_rx_isr(uint32_t msg) { (void)msg; }
static inline void n32h7_lock_dcmu_tx_isr(void) { }
static inline void n32h7_lock_dcmu_start_manager(void) { }
#endif

/** @endcond */

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_DCMU_H_ */
