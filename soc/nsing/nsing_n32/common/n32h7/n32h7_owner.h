/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief Shared N32H78x EXTI/GPIO peer ownership helpers (internal SoC API).
 *
 * @cond INTERNAL_HIDDEN
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_OWNER_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_OWNER_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/sys/util.h>
#include <n32h7_hal.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>

#define N32H7_OWNER_PORT_NONE 0xFFU

#if IS_ENABLED(CONFIG_N32H7_DUALCORE)
int  n32h7_owner_exti_peer_conflict_locked(uint16_t line, uint8_t port,
					   enum n32_exti_trigger trig);
bool n32h7_owner_exti_peer_owns_locked(uint16_t line);
void n32h7_owner_exti_set_self_locked(uint16_t line, uint8_t port,
				      enum n32_exti_trigger trig);
void n32h7_owner_exti_clear_self_locked(uint16_t line);
bool n32h7_owner_exti_self_owns_locked(uint16_t line);

int  n32h7_owner_gpio_pin_peer_conflict_locked(uint8_t port, uint8_t pin);
bool n32h7_owner_gpio_pin_peer_owns_locked(uint8_t port, uint8_t pin);
bool n32h7_owner_gpio_pin_self_owns_locked(uint8_t port, uint8_t pin);
void n32h7_owner_gpio_pin_set_self_locked(uint8_t port, uint8_t pin);
void n32h7_owner_gpio_pin_clear_self_locked(uint8_t port, uint8_t pin);
#else
static inline int n32h7_owner_exti_peer_conflict_locked(uint16_t line,
		uint8_t port, enum n32_exti_trigger trig)
{
	(void)line; (void)port; (void)trig;
	return 0;
}
static inline bool n32h7_owner_exti_peer_owns_locked(uint16_t line)
{
	(void)line;
	return false;
}
static inline void n32h7_owner_exti_set_self_locked(uint16_t line,
		uint8_t port, enum n32_exti_trigger trig)
{
	(void)line; (void)port; (void)trig;
}
static inline void n32h7_owner_exti_clear_self_locked(uint16_t line)
{
	(void)line;
}
static inline bool n32h7_owner_exti_self_owns_locked(uint16_t line)
{
	(void)line;
	return false;
}
static inline int n32h7_owner_gpio_pin_peer_conflict_locked(uint8_t port,
		uint8_t pin)
{
	(void)port; (void)pin;
	return 0;
}
static inline bool n32h7_owner_gpio_pin_peer_owns_locked(uint8_t port,
		uint8_t pin)
{
	(void)port; (void)pin;
	return false;
}
static inline bool n32h7_owner_gpio_pin_self_owns_locked(uint8_t port,
		uint8_t pin)
{
	(void)port; (void)pin;
	return true;
}
static inline void n32h7_owner_gpio_pin_set_self_locked(uint8_t port,
		uint8_t pin)
{
	(void)port; (void)pin;
}
static inline void n32h7_owner_gpio_pin_clear_self_locked(uint8_t port,
		uint8_t pin)
{
	(void)port; (void)pin;
}
#endif

/** @endcond */

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_OWNER_H_ */
