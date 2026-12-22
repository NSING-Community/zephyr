/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_GPIOPORT_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_GPIOPORT_H_

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/dt-bindings/pinctrl/n32h7-pinctrl.h>
#include <soc.h>
#include <pinctrl_soc.h>
#include <n32h7_lock.h>
#include <n32h7_gpioport_pure.h>

#define N32H7_PM_REF_WAIT_MS  100U
#define N32H7_REF_MAX_WAITERS 64U
#define N32H7_GPIO_AFIO_INIT_PRIORITY CONFIG_N32H7_GPIO_AFIO_INIT_PRIORITY

struct n32h7_gpio_pm_ctx {
	uint32_t pmode;
	uint32_t potype;
	uint32_t pupd;
	uint32_t afl;
	uint32_t afh;
	uint32_t ds;
	uint16_t sr;
	uint16_t pod;
	uint16_t saved_pins;
	bool valid;
};

static inline uint16_t n32h7_gpioport_read_pid(GPIO_Module *gpio)
{
	return sys_read16((mm_reg_t)(uintptr_t)&gpio->PID);
}

static inline uint16_t n32h7_gpioport_read_pod(GPIO_Module *gpio)
{
	return sys_read16((mm_reg_t)(uintptr_t)&gpio->POD);
}

static inline void n32h7_gpioport_write_pod(GPIO_Module *gpio, uint16_t value)
{
	sys_write16(value, (mm_reg_t)(uintptr_t)&gpio->POD);
}

static inline void n32h7_gpioport_write_pbsc(GPIO_Module *gpio, uint16_t pins)
{
	sys_write16(pins, (mm_reg_t)(uintptr_t)&gpio->PBSC);
}

static inline void n32h7_gpioport_write_pbc(GPIO_Module *gpio, uint16_t pins)
{
	sys_write16(pins, (mm_reg_t)(uintptr_t)&gpio->PBC);
}

static inline uint16_t n32h7_gpioport_read_sr(GPIO_Module *gpio)
{
	return sys_read16((mm_reg_t)(uintptr_t)&gpio->SR);
}

static inline void n32h7_gpioport_write_sr(GPIO_Module *gpio, uint16_t value)
{
	sys_write16(value, (mm_reg_t)(uintptr_t)&gpio->SR);
}

GPIO_Module *n32h7_gpioport_get_base(uint8_t port);
int n32h7_gpioport_get_index(const GPIO_Module *base);
uint32_t n32h7_gpioport_clock_id(uint8_t port);
uint32_t n32h7_gpioport_lp_clock_id(uint8_t port);
const struct device *n32h7_gpioport_device(uint8_t port);

int n32h7_gpioport_init(void);
int n32h7_gpioport_afio_clock_enable(void);
int n32h7_gpioport_validate_pin(uint8_t port, uint8_t pin,
				const pinctrl_soc_pin_t *conf);
int n32h7_gpioport_configure_pin(GPIO_Module *gpio, gpio_pin_t pin,
				 pinctrl_soc_pin_t conf, bool apply_out_level);

int n32h7_gpioport_set_masked(GPIO_Module *gpio, uint16_t mask, uint16_t value);
int n32h7_gpioport_set_bits(GPIO_Module *gpio, uint16_t pins);
int n32h7_gpioport_clear_bits(GPIO_Module *gpio, uint16_t pins);
int n32h7_gpioport_toggle_bits(GPIO_Module *gpio, uint16_t pins);

struct n32h7_port_lock {
	struct n32h7_lock_token global;
	k_spinlock_key_t key;
	uint8_t port;
};

int n32h7_gpioport_lock(uint8_t port, struct n32h7_port_lock *tok);
int n32h7_gpioport_lock_auto(uint8_t port, struct n32h7_port_lock *tok);
int n32h7_gpioport_unlock(uint8_t port, struct n32h7_port_lock *tok);

int n32h7_gpioport_pm_get(uint8_t port);
int n32h7_gpioport_pm_put(uint8_t port);
int n32h7_gpioport_pm_hold(uint8_t port);
int n32h7_gpioport_pm_unhold(uint8_t port);
int n32h7_gpioport_lp_get(uint8_t port);
int n32h7_gpioport_lp_put(uint8_t port);

const struct n32h7_anaen_desc *n32h7_gpioport_anaen(uint8_t port, uint8_t pin);
volatile uint32_t *n32h7_gpioport_anaen_reg(uint32_t reg_index);
int n32h7_gpioport_hs_index(uint8_t port, uint8_t pin);
int n32h7_gpioport_ds_encode(enum n32h7_pad_type pad, uint16_t drive_ua,
			     uint8_t *ds, bool *dsn, bool *dsp);
enum n32h7_pad_type n32h7_gpioport_pad_type(uint8_t port, uint8_t pin);

int n32h7_gpioport_save(GPIO_Module *gpio, struct n32h7_gpio_pm_ctx *ctx);
int n32h7_gpioport_restore(GPIO_Module *gpio, const struct n32h7_gpio_pm_ctx *ctx);

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_GPIOPORT_H_ */
