/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>

#include <n32h7_hal.h>
#include <n32h7_owner.h>
#include <n32h7_exti_bank.h>

#if IS_ENABLED(CONFIG_N32H7_DUALCORE)

#include <n32h7_shared.h>

#define OWNER_CORE  (IS_ENABLED(CONFIG_SOC_N32H787_CM4) ? 1U : 0U)
#define OWNER_PEER  (1U - OWNER_CORE)

static bool shared_ready(void)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	/* The shared control block is mapped non-cacheable; DMB ordering is
	 * sufficient and no per-query cache invalidation is needed.
	 */
	return s->magic == N32H7_SHARED_MAGIC &&
	       s->version == N32H7_SHARED_VERSION;
}

static bool peer_valid_locked(void)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (!shared_ready()) {
		return false;
	}
	if (s->exti_owner_valid[OWNER_PEER][0] != N32H7_EXTI_OWNER_VALID_MAGIC ||
	    s->exti_owner_valid[OWNER_PEER][1] != s->reset_generation) {
		return false;
	}
	if (s->cm7_state != N32H7_CM7_STATE_READY) {
		return false;
	}
#if !IS_ENABLED(CONFIG_SOC_N32H787_CM4)
	if (s->cm4_state != N32H7_CM4_STATE_RUNNING) {
		return false;
	}
#endif
	__DMB();
	return true;
}

static bool peer_pin_valid_locked(void)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (!shared_ready()) {
		return false;
	}
	if (s->gpio_pin_owner_valid[OWNER_PEER][0] != N32H7_GPIO_OWNER_VALID_MAGIC ||
	    s->gpio_pin_owner_valid[OWNER_PEER][1] != s->reset_generation) {
		return false;
	}
	if (s->cm7_state != N32H7_CM7_STATE_READY) {
		return false;
	}
#if !IS_ENABLED(CONFIG_SOC_N32H787_CM4)
	if (s->cm4_state != N32H7_CM4_STATE_RUNNING) {
		return false;
	}
#endif
	__DMB();
	return true;
}

bool n32h7_owner_exti_self_owns_locked(uint16_t line)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (line >= N32H7_EXTI_OWNER_LINES || !shared_ready()) {
		return false;
	}
	return (s->exti_owner[OWNER_CORE][line / 32U] & BIT(line % 32U)) != 0U;
}

bool n32h7_owner_exti_peer_owns_locked(uint16_t line)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (line >= N32H7_EXTI_OWNER_LINES || !peer_valid_locked()) {
		return false;
	}
	return (s->exti_owner[OWNER_PEER][line / 32U] & BIT(line % 32U)) != 0U;
}

static int owner_cfg_reg_bit(uint16_t line)
{
	if (line < 16U) {
		return (int)line;
	}
	switch (line) {
	case 16: return 16; case 17: return 17; case 18: return 18;
	case 19: return 19; case 20: return 20; case 21: return 21;
	case 22: return 22; case 23: return 23; case 49: return 42;
	case 52: return 43; case 62: return 48; case 63: return 49;
	case 64: return 44; case 65: return 45; case 66: return 37;
	case 67: return 38; case 68: return 39; case 69: return 40;
	case 70: return 31; case 71: return 32; case 72: return 33;
	case 73: return 34; case 74: return 35; case 75: return 36;
	case 81: return 24; case 82: return 25; case 86: return 41;
	case 87: return 28; case 88: return 51; case 89: return 50;
	default: return -1;
	}
}

static bool owner_trigger_matches_hw(uint16_t line, enum n32_exti_trigger trig)
{
	int reg_bit = owner_cfg_reg_bit(line);
	uint32_t bank, bit;
	bool rt, ft;
	bool want_rt = (trig == N32_EXTI_TRIG_RISING ||
			trig == N32_EXTI_TRIG_BOTH);
	bool want_ft = (trig == N32_EXTI_TRIG_FALLING ||
			trig == N32_EXTI_TRIG_BOTH);

	if (reg_bit < 0) {
		return false;
	}
	bank = (uint32_t)reg_bit / 32U;
	bit = (uint32_t)reg_bit % 32U;
	rt = (EXTI->RT_CFG[bank] & BIT(bit)) != 0U;
	ft = (EXTI->FT_CFG[bank] & BIT(bit)) != 0U;
	return rt == want_rt && ft == want_ft;
}

int n32h7_owner_exti_peer_conflict_locked(uint16_t line, uint8_t port,
					   enum n32_exti_trigger trig)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();
	uint32_t cfg;

	if (!n32h7_owner_exti_peer_owns_locked(line)) {
		return 0;
	}
	cfg = s->exti_owner_cfg[OWNER_PEER][line];
	if (line < 16U) {
		uint8_t pport = (uint8_t)(cfg & 0xFFU);
		uint8_t ptrig = (uint8_t)((cfg >> 8) & 0xFFU);
		uint8_t pcode = (uint8_t)((cfg >> 16) & 0xFFU);
		uint8_t code = (uint8_t)(line * 11U + port);
		uint32_t word = AFIO->EXTI_CFG[line / 4U];
		uint8_t hw_code = (uint8_t)((word >> ((line % 4U) * 8U)) & 0xFFU);

		if (pport != port || ptrig != (uint8_t)trig ||
		    pcode != code || hw_code != code) {
			return -EBUSY;
		}
		if (!owner_trigger_matches_hw(line, trig) ||
		    !owner_trigger_matches_hw(line, (enum n32_exti_trigger)ptrig)) {
			return -EBUSY;
		}
		return 0;
	}
	if ((uint8_t)((cfg >> 8) & 0xFFU) != (uint8_t)trig) {
		return -EBUSY;
	}
	if (!owner_trigger_matches_hw(line, trig)) {
		return -EBUSY;
	}
	return 0;
}

void n32h7_owner_exti_set_self_locked(uint16_t line, uint8_t port,
				      enum n32_exti_trigger trig)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();
	uint32_t cfg;

	if (line >= N32H7_EXTI_OWNER_LINES || !shared_ready()) {
		return;
	}
	s->exti_owner[OWNER_CORE][line / 32U] |= BIT(line % 32U);
	if (line < 16U) {
		cfg = (uint32_t)port | ((uint32_t)trig << 8) |
		      ((uint32_t)(line * 11U + port) << 16);
	} else {
		cfg = N32H7_OWNER_PORT_NONE | ((uint32_t)trig << 8);
	}
	s->exti_owner_cfg[OWNER_CORE][line] = cfg;
	__asm__ volatile("dmb sy" ::: "memory");
	s->exti_owner_valid[OWNER_CORE][1] = s->reset_generation;
	s->exti_owner_valid[OWNER_CORE][0] = N32H7_EXTI_OWNER_VALID_MAGIC;
	__asm__ volatile("dmb sy" ::: "memory");
}

void n32h7_owner_exti_clear_self_locked(uint16_t line)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (line >= N32H7_EXTI_OWNER_LINES || !shared_ready()) {
		return;
	}
	s->exti_owner[OWNER_CORE][line / 32U] &= ~BIT(line % 32U);
	s->exti_owner_cfg[OWNER_CORE][line] = 0U;
	__asm__ volatile("dmb sy" ::: "memory");
}

static bool gpio_pin_valid(uint8_t port, uint8_t pin)
{
	return port < N32H7_GPIO_PORT_COUNT &&
	       pin < ((port == 10U) ? 8U : 16U);
}

bool n32h7_owner_gpio_pin_self_owns_locked(uint8_t port, uint8_t pin)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (!gpio_pin_valid(port, pin) || !shared_ready()) {
		return false;
	}
	return (s->gpio_pin_owner[OWNER_CORE][port] & BIT(pin)) != 0U;
}

bool n32h7_owner_gpio_pin_peer_owns_locked(uint8_t port, uint8_t pin)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (!gpio_pin_valid(port, pin) || !peer_pin_valid_locked()) {
		return false;
	}
	return (s->gpio_pin_owner[OWNER_PEER][port] & BIT(pin)) != 0U;
}

int n32h7_owner_gpio_pin_peer_conflict_locked(uint8_t port, uint8_t pin)
{
	return n32h7_owner_gpio_pin_peer_owns_locked(port, pin) ? -EBUSY : 0;
}

void n32h7_owner_gpio_pin_set_self_locked(uint8_t port, uint8_t pin)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (!gpio_pin_valid(port, pin) || !shared_ready()) {
		return;
	}
	s->gpio_pin_owner[OWNER_CORE][port] |= BIT(pin);
	__asm__ volatile("dmb sy" ::: "memory");
	s->gpio_pin_owner_valid[OWNER_CORE][1] = s->reset_generation;
	s->gpio_pin_owner_valid[OWNER_CORE][0] = N32H7_GPIO_OWNER_VALID_MAGIC;
	__asm__ volatile("dmb sy" ::: "memory");
}

void n32h7_owner_gpio_pin_clear_self_locked(uint8_t port, uint8_t pin)
{
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();

	if (!gpio_pin_valid(port, pin) || !shared_ready()) {
		return;
	}
	s->gpio_pin_owner[OWNER_CORE][port] &= ~BIT(pin);
	__asm__ volatile("dmb sy" ::: "memory");
}

#endif /* CONFIG_N32H7_DUALCORE */
