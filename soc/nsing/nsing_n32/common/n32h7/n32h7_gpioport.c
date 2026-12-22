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

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/pm/device.h>
#include <zephyr/pm/device_runtime.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/util.h>

#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_lock.h>
#include <n32h7_owner.h>
#include <n32h7_gpioport.h>

struct n32h7_gpioport_desc {
	GPIO_Module *base;
	uint32_t clock_id;
	uint32_t lp_clock_id;
	uint8_t pins;
};

static const struct n32h7_gpioport_desc ports[N32H7_GPIO_PORT_COUNT] = {
	{ GPIOA, N32H7_CLOCK_GPIOA, N32H7_CLOCK_GPIOA_LP, 16U },
	{ GPIOB, N32H7_CLOCK_GPIOB, N32H7_CLOCK_GPIOB_LP, 16U },
	{ GPIOC, N32H7_CLOCK_GPIOC, N32H7_CLOCK_GPIOC_LP, 16U },
	{ GPIOD, N32H7_CLOCK_GPIOD, N32H7_CLOCK_GPIOD_LP, 16U },
	{ GPIOE, N32H7_CLOCK_GPIOE, N32H7_CLOCK_GPIOE_LP, 16U },
	{ GPIOF, N32H7_CLOCK_GPIOF, N32H7_CLOCK_GPIOF_LP, 16U },
	{ GPIOG, N32H7_CLOCK_GPIOG, N32H7_CLOCK_GPIOG_LP, 16U },
	{ GPIOH, N32H7_CLOCK_GPIOH, N32H7_CLOCK_GPIOH_LP, 16U },
	{ GPIOI, N32H7_CLOCK_GPIOI, N32H7_CLOCK_GPIOI_LP, 16U },
	{ GPIOJ, N32H7_CLOCK_GPIOJ, N32H7_CLOCK_GPIOJ_LP, 16U },
	{ GPIOK, N32H7_CLOCK_GPIOK, N32H7_CLOCK_GPIOK_LP, 8U },
};

static struct k_spinlock port_locks[N32H7_GPIO_PORT_COUNT];
static struct k_spinlock afio_lock;

enum n32h7_ref_phase {
	N32H7_REF_OFF = 0,
	N32H7_REF_PENDING_ON,
	N32H7_REF_ON,
	N32H7_REF_PENDING_OFF,
};

struct n32h7_ref {
	struct k_spinlock lock;
	struct k_sem done;
	uint16_t count;
	uint8_t phase;
	uint8_t waiters;
};

static struct n32h7_ref lp_refs[N32H7_GPIO_PORT_COUNT];
static struct n32h7_ref pm_hold_refs[N32H7_GPIO_PORT_COUNT];

static struct k_spinlock afio_state_lock;
static struct k_sem afio_done;
static uint8_t afio_phase;
static uint8_t afio_waiters;

GPIO_Module *n32h7_gpioport_get_base(uint8_t port)
{
	return (port < N32H7_GPIO_PORT_COUNT) ? ports[port].base : NULL;
}

int n32h7_gpioport_get_index(const GPIO_Module *base)
{
	for (uint8_t i = 0U; i < N32H7_GPIO_PORT_COUNT; i++) {
		if (ports[i].base == base) {
			return (int)i;
		}
	}
	return -1;
}

uint32_t n32h7_gpioport_clock_id(uint8_t port)
{
	return (port < N32H7_GPIO_PORT_COUNT) ? ports[port].clock_id : 0U;
}

uint32_t n32h7_gpioport_lp_clock_id(uint8_t port)
{
	return (port < N32H7_GPIO_PORT_COUNT) ? ports[port].lp_clock_id : 0U;
}

static const struct device *const gpio_devs[N32H7_GPIO_PORT_COUNT] = {
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpioa), okay)
	[0] = DEVICE_DT_GET(DT_NODELABEL(gpioa)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_b), okay)
	[1] = DEVICE_DT_GET(DT_NODELABEL(gpio_b)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_c), okay)
	[2] = DEVICE_DT_GET(DT_NODELABEL(gpio_c)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_d), okay)
	[3] = DEVICE_DT_GET(DT_NODELABEL(gpio_d)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_e), okay)
	[4] = DEVICE_DT_GET(DT_NODELABEL(gpio_e)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_f), okay)
	[5] = DEVICE_DT_GET(DT_NODELABEL(gpio_f)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_g), okay)
	[6] = DEVICE_DT_GET(DT_NODELABEL(gpio_g)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_h), okay)
	[7] = DEVICE_DT_GET(DT_NODELABEL(gpio_h)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_i), okay)
	[8] = DEVICE_DT_GET(DT_NODELABEL(gpio_i)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_j), okay)
	[9] = DEVICE_DT_GET(DT_NODELABEL(gpio_j)),
#endif
#if DT_NODE_HAS_STATUS(DT_NODELABEL(gpio_k), okay)
	[10] = DEVICE_DT_GET(DT_NODELABEL(gpio_k)),
#endif
};

const struct device *n32h7_gpioport_device(uint8_t port)
{
	return (port < N32H7_GPIO_PORT_COUNT) ? gpio_devs[port] : NULL;
}

/* ------------------------------------------------------------------ */
/* Clock/reference helpers                                             */
/* ------------------------------------------------------------------ */

static int n32h7_port_pm_on(uint8_t port)
{
	const struct device *rcc = DEVICE_DT_GET(DT_NODELABEL(rcc));
	const struct device *dev = n32h7_gpioport_device(port);

	if (dev != NULL && device_is_ready(dev)) {
		return pm_device_runtime_get(dev);
	}
	if (!device_is_ready(rcc)) {
		return -ENODEV;
	}
	return clock_control_on(rcc,
		(clock_control_subsys_t)(uintptr_t)ports[port].clock_id);
}

static int n32h7_port_pm_off(uint8_t port)
{
	const struct device *rcc = DEVICE_DT_GET(DT_NODELABEL(rcc));
	const struct device *dev = n32h7_gpioport_device(port);

	if (dev != NULL && device_is_ready(dev)) {
		return pm_device_runtime_put(dev);
	}
	if (!device_is_ready(rcc)) {
		return -ENODEV;
	}
	return clock_control_off(rcc,
		(clock_control_subsys_t)(uintptr_t)ports[port].clock_id);
}

static int n32h7_port_lp_on(uint8_t port)
{
	const struct device *rcc = DEVICE_DT_GET(DT_NODELABEL(rcc));

	if (!device_is_ready(rcc)) {
		return -ENODEV;
	}
	return clock_control_on(rcc,
		(clock_control_subsys_t)(uintptr_t)ports[port].lp_clock_id);
}

static int n32h7_port_lp_off(uint8_t port)
{
	const struct device *rcc = DEVICE_DT_GET(DT_NODELABEL(rcc));

	if (!device_is_ready(rcc)) {
		return -ENODEV;
	}
	return clock_control_off(rcc,
		(clock_control_subsys_t)(uintptr_t)ports[port].lp_clock_id);
}

static int n32h7_ref_get(uint8_t port, struct n32h7_ref *r,
			 int (*ops_on)(uint8_t port))
{
	for (;;) {
		k_spinlock_key_t key = k_spin_lock(&r->lock);
		uint8_t phase = r->phase;

		if (phase == N32H7_REF_ON) {
			if (r->count == UINT16_MAX) {
				k_spin_unlock(&r->lock, key);
				return -EOVERFLOW;
			}
			r->count++;
			k_spin_unlock(&r->lock, key);
			return 0;
		}
		if (phase == N32H7_REF_OFF) {
			int ret;

			r->phase = N32H7_REF_PENDING_ON;
			k_spin_unlock(&r->lock, key);
			ret = ops_on(port);
			key = k_spin_lock(&r->lock);
			if (ret == 0) {
				r->count = 1U;
				r->phase = N32H7_REF_ON;
			} else {
				r->phase = N32H7_REF_OFF;
			}
			{
				uint8_t n = r->waiters;

				r->waiters = 0U;
				k_spin_unlock(&r->lock, key);
				for (uint8_t i = 0U; i < n; i++) {
					k_sem_give(&r->done);
				}
			}
			return ret;
		}
		if (k_is_pre_kernel() || k_is_in_isr() ||
		    r->waiters >= N32H7_REF_MAX_WAITERS) {
			k_spin_unlock(&r->lock, key);
			return -EBUSY;
		}
		r->waiters++;
		k_spin_unlock(&r->lock, key);
		if (k_sem_take(&r->done, K_MSEC(N32H7_PM_REF_WAIT_MS)) < 0) {
			key = k_spin_lock(&r->lock);
			if (r->waiters > 0U) {
				r->waiters--;
			}
			k_spin_unlock(&r->lock, key);
			return -ETIMEDOUT;
		}
	}
}

static int n32h7_ref_put(uint8_t port, struct n32h7_ref *r,
			 int (*ops_off)(uint8_t port))
{
	for (;;) {
		k_spinlock_key_t key = k_spin_lock(&r->lock);
		uint8_t phase = r->phase;

		if (phase == N32H7_REF_OFF) {
			k_spin_unlock(&r->lock, key);
			return -EIO;
		}
		if (phase == N32H7_REF_ON) {
			if (r->count > 1U) {
				r->count--;
				k_spin_unlock(&r->lock, key);
				return 0;
			}
			r->phase = N32H7_REF_PENDING_OFF;
			k_spin_unlock(&r->lock, key);
			{
				int ret = ops_off(port);

				key = k_spin_lock(&r->lock);
				if (ret == 0) {
					r->count = 0U;
					r->phase = N32H7_REF_OFF;
				} else {
					r->count = 1U;
					r->phase = N32H7_REF_ON;
				}
				{
					uint8_t n = r->waiters;

					r->waiters = 0U;
					k_spin_unlock(&r->lock, key);
					for (uint8_t i = 0U; i < n; i++) {
						k_sem_give(&r->done);
					}
				}
				return ret;
			}
		}
		if (k_is_pre_kernel() || k_is_in_isr() ||
		    r->waiters >= N32H7_REF_MAX_WAITERS) {
			k_spin_unlock(&r->lock, key);
			return -EBUSY;
		}
		r->waiters++;
		k_spin_unlock(&r->lock, key);
		if (k_sem_take(&r->done, K_MSEC(N32H7_PM_REF_WAIT_MS)) < 0) {
			key = k_spin_lock(&r->lock);
			if (r->waiters > 0U) {
				r->waiters--;
			}
			k_spin_unlock(&r->lock, key);
			return -ETIMEDOUT;
		}
	}
}

int n32h7_gpioport_pm_get(uint8_t port)
{
	if (port >= N32H7_GPIO_PORT_COUNT) {
		return -EINVAL;
	}
	return n32h7_port_pm_on(port);
}

int n32h7_gpioport_pm_put(uint8_t port)
{
	if (port >= N32H7_GPIO_PORT_COUNT) {
		return -EINVAL;
	}
	return n32h7_port_pm_off(port);
}

int n32h7_gpioport_pm_hold(uint8_t port)
{
	if (port >= N32H7_GPIO_PORT_COUNT) {
		return -EINVAL;
	}
	return n32h7_ref_get(port, &pm_hold_refs[port], n32h7_port_pm_on);
}

int n32h7_gpioport_pm_unhold(uint8_t port)
{
	if (port >= N32H7_GPIO_PORT_COUNT) {
		return -EINVAL;
	}
	return n32h7_ref_put(port, &pm_hold_refs[port], n32h7_port_pm_off);
}

int n32h7_gpioport_lp_get(uint8_t port)
{
	if (port >= N32H7_GPIO_PORT_COUNT) {
		return -EINVAL;
	}
	return n32h7_ref_get(port, &lp_refs[port], n32h7_port_lp_on);
}

int n32h7_gpioport_lp_put(uint8_t port)
{
	if (port >= N32H7_GPIO_PORT_COUNT) {
		return -EINVAL;
	}
	return n32h7_ref_put(port, &lp_refs[port], n32h7_port_lp_off);
}

int n32h7_gpioport_afio_clock_enable(void)
{
	const struct device *rcc = DEVICE_DT_GET(DT_NODELABEL(rcc));
	int ret;

	for (;;) {
		k_spinlock_key_t key = k_spin_lock(&afio_state_lock);

		if (afio_phase == 2U) {
			k_spin_unlock(&afio_state_lock, key);
			return 0;
		}
		if (afio_phase == 0U) {
			afio_phase = 1U;
			k_spin_unlock(&afio_state_lock, key);
			break;
		}
		if (k_is_pre_kernel() || k_is_in_isr() ||
		    afio_waiters >= N32H7_REF_MAX_WAITERS) {
			k_spin_unlock(&afio_state_lock, key);
			return -EBUSY;
		}
		afio_waiters++;
		k_spin_unlock(&afio_state_lock, key);
		if (k_sem_take(&afio_done, K_MSEC(N32H7_PM_REF_WAIT_MS)) < 0) {
			key = k_spin_lock(&afio_state_lock);
			if (afio_waiters > 0U) {
				afio_waiters--;
			}
			k_spin_unlock(&afio_state_lock, key);
			return -ETIMEDOUT;
		}
	}
	if (!device_is_ready(rcc)) {
		ret = -ENODEV;
		goto fail;
	}
	ret = clock_control_on(rcc,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_AFIO);
	if (ret < 0) {
		goto fail;
	}
	ret = clock_control_on(rcc,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_AFIO_LP);
	if (ret < 0) {
		goto fail;
	}
	{
		k_spinlock_key_t key = k_spin_lock(&afio_state_lock);
		uint8_t n = afio_waiters;

		afio_waiters = 0U;
		afio_phase = 2U;
		k_spin_unlock(&afio_state_lock, key);
		for (uint8_t i = 0U; i < n; i++) {
			k_sem_give(&afio_done);
		}
	}
	return 0;
fail:
	{
		k_spinlock_key_t key = k_spin_lock(&afio_state_lock);
		uint8_t n = afio_waiters;

		afio_waiters = 0U;
		afio_phase = 0U;
		k_spin_unlock(&afio_state_lock, key);
		for (uint8_t i = 0U; i < n; i++) {
			k_sem_give(&afio_done);
		}
	}
	return ret;
}

int n32h7_gpioport_init(void)
{
	for (uint8_t i = 0U; i < N32H7_GPIO_PORT_COUNT; i++) {
		k_sem_init(&lp_refs[i].done, 0, N32H7_REF_MAX_WAITERS);
		k_sem_init(&pm_hold_refs[i].done, 0, N32H7_REF_MAX_WAITERS);
		lp_refs[i].phase = N32H7_REF_OFF;
		pm_hold_refs[i].phase = N32H7_REF_OFF;
		lp_refs[i].count = 0U;
		pm_hold_refs[i].count = 0U;
	}
	k_sem_init(&afio_done, 0, N32H7_REF_MAX_WAITERS);
	afio_phase = 0U;
	afio_waiters = 0U;
	return n32h7_gpioport_afio_clock_enable();
}

#if defined(CONFIG_GPIO_INIT_PRIORITY)
BUILD_ASSERT(CONFIG_CLOCK_CONTROL_INIT_PRIORITY < CONFIG_GPIO_INIT_PRIORITY,
	     "RCC clock driver must be ready before GPIO init");
BUILD_ASSERT(N32H7_GPIO_AFIO_INIT_PRIORITY < CONFIG_GPIO_INIT_PRIORITY,
	     "AFIO permanent gate must be ready before GPIO init");
BUILD_ASSERT(CONFIG_GPIO_INIT_PRIORITY < CONFIG_APPLICATION_INIT_PRIORITY,
	     "GPIO drivers must be ready before application init");
#endif
#if defined(CONFIG_INTC_INIT_PRIORITY)
BUILD_ASSERT(CONFIG_CLOCK_CONTROL_INIT_PRIORITY < CONFIG_INTC_INIT_PRIORITY,
	     "RCC clock driver must be ready before EXTI controller init");
BUILD_ASSERT(N32H7_GPIO_AFIO_INIT_PRIORITY < CONFIG_INTC_INIT_PRIORITY,
	     "AFIO permanent gate must be ready before EXTI controller init");
BUILD_ASSERT(CONFIG_INTC_INIT_PRIORITY < CONFIG_APPLICATION_INIT_PRIORITY,
	     "EXTI controller must be ready before application init");
#endif
#if defined(CONFIG_SOC_N32H787_CM4) || IS_ENABLED(CONFIG_N32H78X_START_M4)
BUILD_ASSERT(IS_ENABLED(CONFIG_N32H7_LOCK),
	     "N32H78x CM4/START_M4 build requires CONFIG_N32H7_LOCK");
#endif
BUILD_ASSERT(N32H7_GPIO_AFIO_INIT_PRIORITY ==
	     CONFIG_CLOCK_CONTROL_INIT_PRIORITY + 1,
	     "AFIO gate priority must follow clock driver");
SYS_INIT(n32h7_gpioport_init, PRE_KERNEL_1, N32H7_GPIO_AFIO_INIT_PRIORITY);

/* ------------------------------------------------------------------ */
/* Locking                                                             */
/* ------------------------------------------------------------------ */

int n32h7_gpioport_lock(uint8_t port, struct n32h7_port_lock *tok)
{
	int ret;

	if (port >= N32H7_GPIO_PORT_COUNT || tok == NULL) {
		return -EINVAL;
	}
	ret = n32h7_lock_acquire(&tok->global);
	if (ret < 0) {
		return ret;
	}
	tok->port = port;
	tok->key = k_spin_lock(&port_locks[port]);
	return 0;
}

int n32h7_gpioport_lock_auto(uint8_t port, struct n32h7_port_lock *tok)
{
	int ret;

	if (port >= N32H7_GPIO_PORT_COUNT || tok == NULL) {
		return -EINVAL;
	}
	ret = n32h7_lock_acquire_auto(&tok->global);
	if (ret < 0) {
		return ret;
	}
	tok->port = port;
	tok->key = k_spin_lock(&port_locks[port]);
	return 0;
}

int n32h7_gpioport_unlock(uint8_t port, struct n32h7_port_lock *tok)
{
	if (port >= N32H7_GPIO_PORT_COUNT || tok == NULL || tok->port != port) {
		return -EINVAL;
	}
	tok->port = N32H7_GPIO_PORT_COUNT;
	k_spin_unlock(&port_locks[port], tok->key);
	n32h7_lock_release(&tok->global);
	return 0;
}

/* ------------------------------------------------------------------ */
/* ANAEN / HS / DS tables (pure logic in n32h7_gpioport_pure.h)        */
/* ------------------------------------------------------------------ */

const struct n32h7_anaen_desc *n32h7_gpioport_anaen(uint8_t port, uint8_t pin)
{
	return n32h7_gpioport_anaen_pure(port, pin);
}

volatile uint32_t *n32h7_gpioport_anaen_reg(uint32_t reg_index)
{
	switch (reg_index) {
	case 0U: return &AFIO->ANAEN_CFG0;
	case 1U: return &AFIO->ANAEN_CFG1;
	case 2U: return &AFIO->ANAEN_CFG2;
	case 3U: return &AFIO->ANAEN_CFG3;
	case 4U: return &AFIO->ANAEN_CFG4;
	case 5U: return &AFIO->ANAEN_CFG5;
	case 6U: return &AFIO->ANAEN_CFG6;
	default: return NULL;
	}
}

int n32h7_gpioport_hs_index(uint8_t port, uint8_t pin)
{
	return n32h7_gpioport_hs_index_pure(port, pin);
}

enum n32h7_pad_type n32h7_gpioport_pad_type(uint8_t port, uint8_t pin)
{
	return n32h7_gpioport_pad_type_pure(port, pin);
}

int n32h7_gpioport_ds_encode(enum n32h7_pad_type pad, uint16_t drive_ua,
			     uint8_t *ds, bool *dsn, bool *dsp)
{
	return n32h7_gpioport_ds_encode_pure(pad, drive_ua, ds, dsn, dsp);
}

static int anaen_apply_locked(uint8_t port, uint8_t pin, bool enable,
			      bool c_channel)
{
	const struct n32h7_anaen_desc *d = n32h7_gpioport_anaen(port, pin);
	volatile uint32_t *reg;
	uint32_t mask;
	k_spinlock_key_t key;

	if (d == NULL) {
		return 0;
	}
	reg = n32h7_gpioport_anaen_reg(d->reg_plus1 - 1U);
	if (reg == NULL) {
		return -EINVAL;
	}
	mask = BIT(d->bit);
	if (d->cbit_plus1 != 0U) {
		mask |= BIT(d->cbit_plus1 - 1U);
	}
	key = k_spin_lock(&afio_lock);
	*reg &= ~mask;
	if (enable) {
		*reg |= BIT(d->bit);
		if (c_channel && d->cbit_plus1 != 0U) {
			*reg |= BIT(d->cbit_plus1 - 1U);
		}
	}
	k_spin_unlock(&afio_lock, key);
	return 0;
}

static int write_ds_locked(GPIO_Module *gpio, uint8_t port, uint8_t pin,
			   enum n32h7_pad_type pad, uint16_t drive_ua)
{
	const uint32_t shift = (uint32_t)pin * 2U;
	uint8_t ds = 0U;
	bool dsn = false;
	bool dsp = false;
	int ret;

	ret = n32h7_gpioport_ds_encode(pad, drive_ua, &ds, &dsn, &dsp);
	if (ret < 0) {
		return ret;
	}
	if (pad != N32H7_PAD_HS) {
		gpio->DS = (gpio->DS & ~(0x3U << shift)) | ((uint32_t)ds << shift);
		return 0;
	}
	{
		const int idx = n32h7_gpioport_hs_index(port, pin);
		uint32_t bit;
		uint32_t reg;
		k_spinlock_key_t key;

		if (idx < 0) {
			return -EINVAL;
		}
		bit = BIT((uint32_t)idx % 32U);
		reg = (uint32_t)idx / 32U;
		key = k_spin_lock(&afio_lock);
		AFIO->HS_DSN_CFG[reg] &= ~bit;
		AFIO->HS_DSP_CFG[reg] &= ~bit;
		gpio->DS = (gpio->DS & ~(0x3U << shift));
		if (dsn && dsp) {
			AFIO->HS_DSN_CFG[reg] |= bit;
			AFIO->HS_DSP_CFG[reg] |= bit;
		}
		gpio->DS = (gpio->DS & ~(0x3U << shift)) | ((uint32_t)ds << shift);
		k_spin_unlock(&afio_lock, key);
	}
	return 0;
}

static void write_sr_pin_locked(GPIO_Module *gpio, uint8_t pin, uint8_t slew)
{
	uint16_t v = n32h7_gpioport_read_sr(gpio);

	if (slew == N32H7_SLEW_SLOW) {
		v |= BIT(pin);
	} else {
		v &= (uint16_t)~BIT(pin);
	}
	n32h7_gpioport_write_sr(gpio, v);
}

/* Update POD bits under the caller-held global+port lock.  Default DS4 uses
 * hardware PBSC/PBC single-bit writes; the Q-D1 fallback uses a masked
 * 16-bit POD read-modify-write (all POD writers are then locked).
 */
static void write_pod_bits_locked(GPIO_Module *gpio, uint16_t set_mask,
				  uint16_t clear_mask)
{
#if defined(CONFIG_N32H7_GPIO_POD_DIRECT_WRITE)
	uint16_t pod = n32h7_gpioport_read_pod(gpio);

	pod = (uint16_t)((pod & ~clear_mask) | set_mask);
	n32h7_gpioport_write_pod(gpio, pod);
#else
	if (clear_mask != 0U) {
		n32h7_gpioport_write_pbc(gpio, clear_mask);
	}
	if (set_mask != 0U) {
		n32h7_gpioport_write_pbsc(gpio, set_mask);
	}
#endif
}

static int hs_apply_locked(uint8_t port, uint8_t pin, bool enable, bool vref)
{
	const int idx = n32h7_gpioport_hs_index(port, pin);
	uint32_t hbit;
	uint32_t vbit;
	uint32_t vreg;
	k_spinlock_key_t key;

	if (idx < 0) {
		return -EINVAL;
	}
	hbit = BIT((uint32_t)pin + 16U * ((port + 1U) & 1U));
	vbit = BIT((uint32_t)idx % 32U);
	vreg = (uint32_t)idx / 32U;
	key = k_spin_lock(&afio_lock);
	if (enable) {
		AFIO->HSMODE_CFG[port / 2U] |= hbit;
		if (vref) {
			AFIO->HSMODE_VREF_EN[vreg] |= vbit;
		} else {
			AFIO->HSMODE_VREF_EN[vreg] &= ~vbit;
		}
	} else {
		AFIO->HSMODE_CFG[port / 2U] &= ~hbit;
		AFIO->HSMODE_VREF_EN[vreg] &= ~vbit;
	}
	k_spin_unlock(&afio_lock, key);
	return 0;
}

struct n32h7_afio_pin_bak {
	bool has_anaen;
	uint32_t anaen_mask;
	uint32_t anaen_bits;
	bool hs;
	uint32_t dsn_mask;
	uint32_t dsn_bits;
	uint32_t dsp_mask;
	uint32_t dsp_bits;
	uint32_t hsmode_mask;
	uint32_t hsmode_bits;
	uint32_t vref_mask;
	uint32_t vref_bits;
};

/* Snapshot the per-pin AFIO electrical fields before configure_pin() writes
 * them, so the rollback path can restore the previous pin configuration
 * without touching other pins sharing the same AFIO registers.
 */
static void afio_pin_snapshot(uint8_t port, uint8_t pin,
			      struct n32h7_afio_pin_bak *bak)
{
	const struct n32h7_anaen_desc *d = n32h7_gpioport_anaen(port, pin);
	int idx = n32h7_gpioport_hs_index(port, pin);
	k_spinlock_key_t key;

	memset(bak, 0, sizeof(*bak));
	if (d != NULL) {
		volatile uint32_t *reg = n32h7_gpioport_anaen_reg(d->reg_plus1 - 1U);

		if (reg != NULL) {
			uint32_t mask = BIT(d->bit);

			if (d->cbit_plus1 != 0U) {
				mask |= BIT(d->cbit_plus1 - 1U);
			}
			key = k_spin_lock(&afio_lock);
			bak->has_anaen = true;
			bak->anaen_mask = mask;
			bak->anaen_bits = *reg & mask;
			k_spin_unlock(&afio_lock, key);
		}
	}
	if (idx >= 0) {
		uint32_t hbit = BIT((uint32_t)pin + 16U * ((port + 1U) & 1U));
		uint32_t vbit = BIT((uint32_t)idx % 32U);
		uint32_t vreg = (uint32_t)idx / 32U;

		key = k_spin_lock(&afio_lock);
		bak->hs = true;
		bak->dsn_mask = vbit;
		bak->dsn_bits = AFIO->HS_DSN_CFG[vreg] & vbit;
		bak->dsp_mask = vbit;
		bak->dsp_bits = AFIO->HS_DSP_CFG[vreg] & vbit;
		bak->hsmode_mask = hbit;
		bak->hsmode_bits = AFIO->HSMODE_CFG[port / 2U] & hbit;
		bak->vref_mask = vbit;
		bak->vref_bits = AFIO->HSMODE_VREF_EN[vreg] & vbit;
		k_spin_unlock(&afio_lock, key);
	}
}

static void afio_pin_restore(uint8_t port, uint8_t pin,
			     const struct n32h7_afio_pin_bak *bak)
{
	if (bak->has_anaen) {
		const struct n32h7_anaen_desc *d = n32h7_gpioport_anaen(port, pin);
		volatile uint32_t *reg = (d != NULL) ?
			n32h7_gpioport_anaen_reg(d->reg_plus1 - 1U) : NULL;

		if (reg != NULL) {
			k_spinlock_key_t key = k_spin_lock(&afio_lock);

			*reg = (*reg & ~bak->anaen_mask) | bak->anaen_bits;
			k_spin_unlock(&afio_lock, key);
		}
	}
	if (bak->hs) {
		int idx = n32h7_gpioport_hs_index(port, pin);

		if (idx >= 0) {
			uint32_t vreg = (uint32_t)idx / 32U;
			k_spinlock_key_t key = k_spin_lock(&afio_lock);

			AFIO->HS_DSN_CFG[vreg] = (AFIO->HS_DSN_CFG[vreg] &
						  ~bak->dsn_mask) | bak->dsn_bits;
			AFIO->HS_DSP_CFG[vreg] = (AFIO->HS_DSP_CFG[vreg] &
						  ~bak->dsp_mask) | bak->dsp_bits;
			AFIO->HSMODE_CFG[port / 2U] =
				(AFIO->HSMODE_CFG[port / 2U] &
				 ~bak->hsmode_mask) | bak->hsmode_bits;
			AFIO->HSMODE_VREF_EN[vreg] =
				(AFIO->HSMODE_VREF_EN[vreg] &
				 ~bak->vref_mask) | bak->vref_bits;
			k_spin_unlock(&afio_lock, key);
		}
	}
}

int n32h7_gpioport_validate_pin(uint8_t port, uint8_t pin,
				const pinctrl_soc_pin_t *conf)
{
	return n32h7_gpioport_validate_pin_pure(port, pin, conf->pinmux,
						conf->drive_ua, conf->flags,
						conf->slew);
}

int n32h7_gpioport_configure_pin(GPIO_Module *gpio, gpio_pin_t pin,
				 pinctrl_soc_pin_t conf, bool apply_out_level)
{
	const int port = n32h7_gpioport_get_index(gpio);
	const uint32_t v = conf.pinmux;
	const uint32_t mode = (v & N32H7_CFG_MODE_Msk) >> 2;
	const uint32_t pull = v & N32H7_CFG_PULL_Msk;
	const uint32_t af = (v & N32H7_CFG_AF_Msk) >> 4;
	const bool od = (v & N32H7_PIN_OPEN_DRAIN) != 0U;
	const bool out_valid = (v & N32H7_PIN_OUTPUT_VALID) != 0U;
	const bool out_high = (v & N32H7_PIN_OUTPUT_HIGH) != 0U;
	const bool af_en = (v & N32H7_PIN_AF_EN) != 0U;
	const bool disconnect = (conf.flags & N32H7_PIN_F_DISCONNECTED) != 0U;
	const bool out_like = (mode == N32H7_GPIO_MODE_OUTPUT) ||
			      (mode == N32H7_GPIO_MODE_AF);
	enum n32h7_pad_type pad;
	struct n32h7_lock_token tok;
	struct n32h7_port_lock lock;
	struct n32h7_afio_pin_bak afio_bak;
	uint32_t bak_pmode, bak_potype, bak_pupd, bak_afl, bak_afh, bak_ds;
	uint16_t bak_sr, bak_pod;
	bool need_afio;
	int ret;

	if (port < 0 || pin >= ports[port].pins) {
		return -EINVAL;
	}
	ret = n32h7_gpioport_validate_pin((uint8_t)port, pin, &conf);
	if (ret < 0) {
		return ret;
	}
	if (((v >> 16) & 0xFFU) != (uint32_t)port ||
	    ((v >> 8) & 0xFFU) != (uint32_t)pin) {
		return -EINVAL;
	}
	pad = n32h7_gpioport_pad_type((uint8_t)port, pin);
	need_afio = (n32h7_gpioport_anaen((uint8_t)port, pin) != NULL) ||
		    ((conf.flags & (N32H7_PIN_F_HS_MODE |
				    N32H7_PIN_F_HS_VREF_DIS |
				    N32H7_PIN_F_HS_MODE_DIS)) != 0U) ||
		    (conf.drive_ua != 0U && pad == N32H7_PAD_HS);
	if (need_afio) {
		ret = n32h7_gpioport_afio_clock_enable();
		if (ret < 0) {
			return ret;
		}
	}
	ret = n32h7_lock_acquire(&tok);
	if (ret < 0) {
		return ret;
	}
	ret = n32h7_owner_gpio_pin_peer_conflict_locked((uint8_t)port, pin);
	if (ret < 0) {
		n32h7_lock_release(&tok);
		return ret;
	}
	lock.port = (uint8_t)port;
	lock.key = k_spin_lock(&port_locks[port]);
	afio_pin_snapshot((uint8_t)port, pin, &afio_bak);
	bak_pmode = gpio->PMODE;
	bak_potype = gpio->POTYPE;
	bak_pupd = gpio->PUPD;
	bak_afl = gpio->AFL;
	bak_afh = gpio->AFH;
	bak_ds = gpio->DS;
	bak_sr = n32h7_gpioport_read_sr(gpio);
	bak_pod = n32h7_gpioport_read_pod(gpio);

	if (apply_out_level && out_like && out_valid) {
		const uint16_t bit = (uint16_t)BIT(pin);

		if (out_high) {
			write_pod_bits_locked(gpio, bit, 0U);
		} else {
			write_pod_bits_locked(gpio, 0U, bit);
		}
		if (((n32h7_gpioport_read_pod(gpio) & bit) != 0U) != out_high) {
			ret = -EIO;
			goto rollback;
		}
	}
	if (af_en && (mode == N32H7_GPIO_MODE_AF ||
		      mode == N32H7_GPIO_MODE_INPUT)) {
		const uint32_t shift = (uint32_t)(pin & 7U) * 4U;
		volatile uint32_t *afr = (pin < 8U) ? &gpio->AFL : &gpio->AFH;

		*afr = (*afr & ~(0xFU << shift)) | (af << shift);
	}
	if (out_like) {
		if (od) {
			gpio->POTYPE |= BIT(pin);
		} else {
			gpio->POTYPE &= ~BIT(pin);
		}
	}
	if (conf.drive_ua != 0U) {
		ret = write_ds_locked(gpio, (uint8_t)port, pin, pad, conf.drive_ua);
		if (ret < 0) {
			goto rollback;
		}
	}
	if (conf.slew != N32H7_SLEW_KEEP) {
		write_sr_pin_locked(gpio, pin, conf.slew);
	}
	if ((conf.flags & N32H7_PIN_F_HS_MODE) != 0U) {
		ret = hs_apply_locked((uint8_t)port, pin, true,
			(conf.flags & N32H7_PIN_F_HS_VREF_DIS) == 0U);
		if (ret < 0) {
			goto rollback;
		}
	} else if ((conf.flags & N32H7_PIN_F_HS_MODE_DIS) != 0U) {
		ret = hs_apply_locked((uint8_t)port, pin, false, false);
		if (ret < 0) {
			goto rollback;
		}
	}
	gpio->PUPD = (gpio->PUPD & ~(0x3U << ((uint32_t)pin * 2U))) |
		     (pull << ((uint32_t)pin * 2U));
	if (n32h7_gpioport_anaen((uint8_t)port, pin) != NULL) {
		const bool analog = (mode == N32H7_GPIO_MODE_ANALOG);
		const bool enable = analog &&
			(conf.flags & N32H7_PIN_F_ANALOG_CH) != 0U &&
			(conf.flags & N32H7_PIN_F_ANALOG_CH_DIS) == 0U;
		const bool c_channel = enable &&
			(conf.flags & N32H7_PIN_F_ANALOG_CH_C) != 0U;

		ret = anaen_apply_locked((uint8_t)port, pin, enable, c_channel);
		if (ret < 0) {
			goto rollback;
		}
	}
	gpio->PMODE = (gpio->PMODE & ~(0x3U << ((uint32_t)pin * 2U))) |
		      (mode << ((uint32_t)pin * 2U));
	if (disconnect) {
		n32h7_owner_gpio_pin_clear_self_locked((uint8_t)port, pin);
	} else {
		n32h7_owner_gpio_pin_set_self_locked((uint8_t)port, pin);
	}
	ret = 0;
	goto out;

rollback:
	gpio->POTYPE = bak_potype;
	gpio->PUPD = bak_pupd;
	gpio->AFL = bak_afl;
	gpio->AFH = bak_afh;
	gpio->DS = bak_ds;
	n32h7_gpioport_write_sr(gpio, bak_sr);
	{
		const uint16_t bit = (uint16_t)BIT(pin);
		const bool bak_high = (bak_pod & bit) != 0U;

		if (((n32h7_gpioport_read_pod(gpio) & bit) != 0U) != bak_high) {
			if (bak_high) {
				write_pod_bits_locked(gpio, bit, 0U);
			} else {
				write_pod_bits_locked(gpio, 0U, bit);
			}
		}
	}
	gpio->PMODE = bak_pmode;
	afio_pin_restore((uint8_t)port, pin, &afio_bak);
out:
	k_spin_unlock(&port_locks[port], lock.key);
	n32h7_lock_release(&tok);
	return ret;
}

/* ------------------------------------------------------------------ */
/* Port data operations                                                */
/* ------------------------------------------------------------------ */

static int port_mask(uint8_t port, uint16_t *mask)
{
	if (port >= N32H7_GPIO_PORT_COUNT) {
		return -EINVAL;
	}
	*mask = (ports[port].pins >= 16U) ? 0xFFFFU :
		(uint16_t)(BIT(ports[port].pins) - 1U);
	return 0;
}

int n32h7_gpioport_set_masked(GPIO_Module *gpio, uint16_t mask, uint16_t value)
{
	const int port = n32h7_gpioport_get_index(gpio);
	struct n32h7_port_lock lock;
	uint16_t pmask;
	int ret;

	if (port < 0) {
		return -EINVAL;
	}
	if (port_mask((uint8_t)port, &pmask) < 0) {
		return -EINVAL;
	}
	mask &= pmask;
	if (mask == 0U) {
		return 0;
	}
	ret = n32h7_gpioport_lock_auto((uint8_t)port, &lock);
	if (ret < 0) {
		return ret;
	}
	write_pod_bits_locked(gpio, (uint16_t)(value & mask),
			      (uint16_t)(~value & mask));
	return n32h7_gpioport_unlock((uint8_t)port, &lock);
}

int n32h7_gpioport_set_bits(GPIO_Module *gpio, uint16_t pins)
{
	const int port = n32h7_gpioport_get_index(gpio);
	uint16_t pmask;

	if (pins == 0U) {
		return 0;
	}
	if (port < 0 || port_mask((uint8_t)port, &pmask) < 0) {
		return -EINVAL;
	}
	pins &= pmask;
	if (pins == 0U) {
		return 0;
	}
#if defined(CONFIG_N32H7_GPIO_POD_DIRECT_WRITE)
	{
		struct n32h7_port_lock lock;
		int ret = n32h7_gpioport_lock_auto((uint8_t)port, &lock);

		if (ret < 0) {
			return ret;
		}
		write_pod_bits_locked(gpio, pins, 0U);
		return n32h7_gpioport_unlock((uint8_t)port, &lock);
	}
#else
	n32h7_gpioport_write_pbsc(gpio, pins);
	return 0;
#endif
}

int n32h7_gpioport_clear_bits(GPIO_Module *gpio, uint16_t pins)
{
	const int port = n32h7_gpioport_get_index(gpio);
	uint16_t pmask;

	if (pins == 0U) {
		return 0;
	}
	if (port < 0 || port_mask((uint8_t)port, &pmask) < 0) {
		return -EINVAL;
	}
	pins &= pmask;
	if (pins == 0U) {
		return 0;
	}
#if defined(CONFIG_N32H7_GPIO_POD_DIRECT_WRITE)
	{
		struct n32h7_port_lock lock;
		int ret = n32h7_gpioport_lock_auto((uint8_t)port, &lock);

		if (ret < 0) {
			return ret;
		}
		write_pod_bits_locked(gpio, 0U, pins);
		return n32h7_gpioport_unlock((uint8_t)port, &lock);
	}
#else
	n32h7_gpioport_write_pbc(gpio, pins);
	return 0;
#endif
}

int n32h7_gpioport_toggle_bits(GPIO_Module *gpio, uint16_t pins)
{
	const int port = n32h7_gpioport_get_index(gpio);
	struct n32h7_port_lock lock;
	uint16_t pmask;
	uint16_t cur;
	uint16_t set;
	uint16_t clear;
	int ret;

	if (port < 0 || port_mask((uint8_t)port, &pmask) < 0) {
		return -EINVAL;
	}
	pins &= pmask;
	if (pins == 0U) {
		return 0;
	}
	ret = n32h7_gpioport_lock_auto((uint8_t)port, &lock);
	if (ret < 0) {
		return ret;
	}
	cur = n32h7_gpioport_read_pod(gpio);
	set = (uint16_t)(~cur & pins);
	clear = (uint16_t)(cur & pins);
	write_pod_bits_locked(gpio, set, clear);
	return n32h7_gpioport_unlock((uint8_t)port, &lock);
}

/* ------------------------------------------------------------------ */
/* PM save/restore (owner-aware, POD via PBSC/PBC)                     */
/* ------------------------------------------------------------------ */

static uint32_t expand2_mask(uint16_t pins)
{
	uint32_t m = 0U;

	for (uint8_t pin = 0U; pin < N32H7_GPIO_PINS_MAX; pin++) {
		if ((pins & BIT(pin)) != 0U) {
			m |= 0x3U << ((uint32_t)pin * 2U);
		}
	}
	return m;
}

static uint32_t af_mask(uint16_t pins, bool high)
{
	uint32_t m = 0U;
	uint8_t start = high ? 8U : 0U;
	uint8_t end = high ? 16U : 8U;

	for (uint8_t pin = start; pin < end; pin++) {
		if ((pins & BIT(pin)) != 0U) {
			m |= 0xFU << ((uint32_t)(pin - start) * 4U);
		}
	}
	return m;
}

int n32h7_gpioport_save(GPIO_Module *gpio, struct n32h7_gpio_pm_ctx *ctx)
{
	const int port = n32h7_gpioport_get_index(gpio);
	struct n32h7_port_lock lock;
	uint16_t owned = 0U;
	int ret;

	if (ctx == NULL || port < 0) {
		return -EINVAL;
	}
	ctx->valid = false;
	ctx->saved_pins = 0U;
	ret = n32h7_gpioport_lock((uint8_t)port, &lock);
	if (ret < 0) {
		return ret;
	}
	for (uint8_t pin = 0U; pin < ports[port].pins; pin++) {
		if (n32h7_owner_gpio_pin_self_owns_locked((uint8_t)port, pin)) {
			owned |= (uint16_t)BIT(pin);
		}
	}
	ctx->pmode = gpio->PMODE;
	ctx->potype = gpio->POTYPE;
	ctx->pupd = gpio->PUPD;
	ctx->afl = gpio->AFL;
	ctx->afh = gpio->AFH;
	ctx->ds = gpio->DS;
	ctx->sr = n32h7_gpioport_read_sr(gpio);
	ctx->pod = n32h7_gpioport_read_pod(gpio);
	ctx->saved_pins = owned;
	ctx->valid = true;
	ret = n32h7_gpioport_unlock((uint8_t)port, &lock);
	if (ret < 0) {
		ctx->valid = false;
	}
	return ret;
}

int n32h7_gpioport_restore(GPIO_Module *gpio, const struct n32h7_gpio_pm_ctx *ctx)
{
	const int port = n32h7_gpioport_get_index(gpio);
	struct n32h7_port_lock lock;
	uint16_t eff = 0U;
	uint32_t m1, m2, m_af_l, m_af_h;
	uint32_t cur, val;
	int ret;

	if (port < 0 || ctx == NULL || !ctx->valid) {
		return -EINVAL;
	}
	ret = n32h7_gpioport_lock((uint8_t)port, &lock);
	if (ret < 0) {
		return ret;
	}
	for (uint8_t pin = 0U; pin < ports[port].pins; pin++) {
		const uint16_t bit = (uint16_t)BIT(pin);

		if ((ctx->saved_pins & bit) == 0U) {
			continue;
		}
		if (n32h7_owner_gpio_pin_peer_owns_locked((uint8_t)port, pin)) {
			continue;
		}
		if (!n32h7_owner_gpio_pin_self_owns_locked((uint8_t)port, pin)) {
			continue;
		}
		eff |= bit;
	}
	if (eff == 0U) {
		return n32h7_gpioport_unlock((uint8_t)port, &lock);
	}
	m1 = eff;
	m2 = expand2_mask(eff);
	m_af_l = af_mask(eff, false);
	m_af_h = af_mask(eff, true);

#define MERGE32(reg, field_mask, saved_val) do {					\
		cur = (reg);								\
		val = (cur & ~(field_mask)) | ((saved_val) & (field_mask));	\
		if (val != cur) {							\
			(reg) = val;							\
		}									\
	} while (0)

	MERGE32(gpio->POTYPE, m1, ctx->potype);
	MERGE32(gpio->PUPD, m2, ctx->pupd);
	MERGE32(gpio->AFL, m_af_l, ctx->afl);
	MERGE32(gpio->AFH, m_af_h, ctx->afh);
	MERGE32(gpio->DS, m2, ctx->ds);
	cur = n32h7_gpioport_read_sr(gpio);
	val = (uint32_t)((cur & (uint16_t)~eff) | (ctx->sr & eff));
	if (val != cur) {
		n32h7_gpioport_write_sr(gpio, (uint16_t)val);
	}
	for (uint8_t pin = 0U; pin < ports[port].pins; pin++) {
		const uint16_t bit = (uint16_t)BIT(pin);
		const bool want_high = (ctx->pod & bit) != 0U;

		if ((eff & bit) == 0U) {
			continue;
		}
		if (((n32h7_gpioport_read_pod(gpio) & bit) != 0U) == want_high) {
			continue;
		}
		if (want_high) {
			write_pod_bits_locked(gpio, bit, 0U);
		} else {
			write_pod_bits_locked(gpio, 0U, bit);
		}
		if (((n32h7_gpioport_read_pod(gpio) & bit) != 0U) != want_high) {
			ret = -EIO;
			goto out;
		}
	}
	MERGE32(gpio->PMODE, m2, ctx->pmode);
#undef MERGE32
	ret = 0;
out:
	{
		int unlock_ret = n32h7_gpioport_unlock((uint8_t)port, &lock);

		if (ret == 0 && unlock_ret < 0) {
			ret = unlock_ret;
		}
	}
	return ret;
}
