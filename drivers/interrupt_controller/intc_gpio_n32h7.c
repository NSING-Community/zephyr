/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/util.h>

#include <zephyr/drivers/interrupt_controller/gpio_intc_n32h7.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>
#include <n32h7_lock.h>

#define GPIO_INTC_LINES 16U
#define NO_PORT 0xFFU
#define GPIO_INTC_EXTI_NODE DT_NODELABEL(exti)

BUILD_ASSERT(DT_PROP_LEN(GPIO_INTC_EXTI_NODE, line_ranges) == 14,
	     "EXTI line-ranges must describe seven groups");
BUILD_ASSERT(DT_NUM_IRQS(GPIO_INTC_EXTI_NODE) == 7,
	     "EXTI must provide seven interrupt groups");

struct gpio_intc_line {
	uint8_t src_port;
	n32_gpio_intc_cb_t cb;
	void *user;
};

static struct gpio_intc_line lines[GPIO_INTC_LINES] = {
	[0 ... GPIO_INTC_LINES - 1] = { .src_port = NO_PORT },
};
static uint32_t busy_mask;
static struct k_spinlock fe_lock;
static K_MUTEX_DEFINE(gpio_intc_op_mutex);

struct gpio_intc_range {
	uint8_t first;
	uint8_t count;
};

#define GPIO_INTC_RANGE(first_idx, count_idx) \
	{ DT_PROP_BY_IDX(GPIO_INTC_EXTI_NODE, line_ranges, first_idx), \
	  DT_PROP_BY_IDX(GPIO_INTC_EXTI_NODE, line_ranges, count_idx) }

static const struct gpio_intc_range gpio_intc_ranges[7] = {
	GPIO_INTC_RANGE(0, 1), GPIO_INTC_RANGE(2, 3), GPIO_INTC_RANGE(4, 5),
	GPIO_INTC_RANGE(6, 7), GPIO_INTC_RANGE(8, 9), GPIO_INTC_RANGE(10, 11),
	GPIO_INTC_RANGE(12, 13),
};

#define GPIO_INTC_CHECK_IRQ(idx, val) \
	BUILD_ASSERT(DT_IRQ_BY_IDX(GPIO_INTC_EXTI_NODE, idx, irq) == (val), \
		     "EXTI interrupt mapping mismatch")

GPIO_INTC_CHECK_IRQ(0, 5);
GPIO_INTC_CHECK_IRQ(1, 6);
GPIO_INTC_CHECK_IRQ(2, 7);
GPIO_INTC_CHECK_IRQ(3, 8);
GPIO_INTC_CHECK_IRQ(4, 9);
GPIO_INTC_CHECK_IRQ(5, 10);
GPIO_INTC_CHECK_IRQ(6, 11);

#define GPIO_INTC_CONNECT(idx) \
	IRQ_CONNECT(DT_IRQ_BY_IDX(GPIO_INTC_EXTI_NODE, idx, irq), \
		    DT_IRQ_BY_IDX(GPIO_INTC_EXTI_NODE, idx, priority), \
		    gpio_intc_isr, &gpio_intc_ranges[idx], 0)

static void gpio_intc_isr(const void *arg)
{
	const struct gpio_intc_range *range = arg;
	uint32_t pend = n32_exti_get_pending_bank0();
	uint32_t mask = 0U;

	for (uint8_t i = 0U; i < range->count; i++) {
		mask |= BIT(range->first + i);
	}
	pend &= mask;
	for (uint8_t i = 0U; i < range->count; i++) {
		const uint16_t line = (uint16_t)(range->first + i);
		n32_gpio_intc_cb_t cb = NULL;
		void *user = NULL;

		if ((pend & BIT(line)) == 0U) {
			continue;
		}
		(void)n32_exti_clear_pending(line);
		{
			k_spinlock_key_t key = k_spin_lock(&fe_lock);

			cb = lines[line].cb;
			user = lines[line].user;
			k_spin_unlock(&fe_lock, key);
		}
		if (cb != NULL) {
			cb(line, user);
		}
	}
}

static int gpio_intc_init(void)
{
	GPIO_INTC_CONNECT(0);
	GPIO_INTC_CONNECT(1);
	GPIO_INTC_CONNECT(2);
	GPIO_INTC_CONNECT(3);
	GPIO_INTC_CONNECT(4);
	GPIO_INTC_CONNECT(5);
	GPIO_INTC_CONNECT(6);
	irq_enable(5);
	irq_enable(6);
	irq_enable(7);
	irq_enable(8);
	irq_enable(9);
	irq_enable(10);
	irq_enable(11);
	return 0;
}

SYS_INIT(gpio_intc_init, PRE_KERNEL_1, CONFIG_INTC_INIT_PRIORITY);

int n32_gpio_intc_configure_line(uint16_t line, uint8_t port,
				 enum n32_exti_trigger trig,
				 bool interrupt_enable, bool event_enable,
				 n32_gpio_intc_cb_t cb, void *user)
{
	struct n32_exti_line_config cfg = {
		.trigger = trig,
		.interrupt_enable = interrupt_enable,
		.event_enable = event_enable,
	};
	struct n32h7_lock_token tok;
	k_spinlock_key_t key;
	bool added = false;
	int ret;

	if (line >= GPIO_INTC_LINES || port > 10U ||
	    (port == 10U && line > 7U) ||
	    (uint32_t)trig > N32_EXTI_TRIG_BOTH) {
		return -EINVAL;
	}
	if (!k_is_in_isr() && !k_is_pre_kernel()) {
		ret = k_mutex_lock(&gpio_intc_op_mutex, K_FOREVER);
		if (ret < 0) {
			return ret;
		}
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		if (!k_is_in_isr() && !k_is_pre_kernel()) {
			(void)k_mutex_unlock(&gpio_intc_op_mutex);
		}
		return ret;
	}
	key = k_spin_lock(&fe_lock);
	if ((busy_mask & BIT(line)) != 0U) {
		k_spin_unlock(&fe_lock, key);
		n32h7_lock_release(&tok);
		if (!k_is_in_isr() && !k_is_pre_kernel()) {
			(void)k_mutex_unlock(&gpio_intc_op_mutex);
		}
		return -EBUSY;
	}
	if (lines[line].src_port != NO_PORT && lines[line].src_port != port) {
		k_spin_unlock(&fe_lock, key);
		n32h7_lock_release(&tok);
		if (!k_is_in_isr() && !k_is_pre_kernel()) {
			(void)k_mutex_unlock(&gpio_intc_op_mutex);
		}
		return -EBUSY;
	}
	if (lines[line].cb != NULL &&
	    (lines[line].cb != cb || lines[line].user != user)) {
		k_spin_unlock(&fe_lock, key);
		n32h7_lock_release(&tok);
		if (!k_is_in_isr() && !k_is_pre_kernel()) {
			(void)k_mutex_unlock(&gpio_intc_op_mutex);
		}
		return -EBUSY;
	}
	if (lines[line].cb == NULL && cb != NULL) {
		lines[line].cb = cb;
		lines[line].user = user;
		added = true;
	}
	busy_mask |= BIT(line);
	ret = n32_exti_gpio_configure_locked(line, port, &cfg);
	if (ret == 0) {
		lines[line].src_port = port;
	} else {
		if (added) {
			lines[line].cb = NULL;
			lines[line].user = NULL;
		}
	}
	busy_mask &= ~BIT(line);
	k_spin_unlock(&fe_lock, key);
	n32h7_lock_release(&tok);
	if (!k_is_in_isr() && !k_is_pre_kernel()) {
		(void)k_mutex_unlock(&gpio_intc_op_mutex);
	}
	return ret;
}

int n32_gpio_intc_disable_line(uint16_t line, uint8_t port)
{
	struct n32h7_lock_token tok;
	k_spinlock_key_t key;
	int ret;

	if (line >= GPIO_INTC_LINES || port > 10U ||
	    (port == 10U && line > 7U)) {
		return -EINVAL;
	}
	if (!k_is_in_isr() && !k_is_pre_kernel()) {
		ret = k_mutex_lock(&gpio_intc_op_mutex, K_FOREVER);
		if (ret < 0) {
			return ret;
		}
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		if (!k_is_in_isr() && !k_is_pre_kernel()) {
			(void)k_mutex_unlock(&gpio_intc_op_mutex);
		}
		return ret;
	}
	key = k_spin_lock(&fe_lock);
	if (lines[line].src_port != port) {
		k_spin_unlock(&fe_lock, key);
		n32h7_lock_release(&tok);
		if (!k_is_in_isr() && !k_is_pre_kernel()) {
			(void)k_mutex_unlock(&gpio_intc_op_mutex);
		}
		return 0;
	}
	busy_mask |= BIT(line);
	ret = n32_exti_disable_line_locked(line);
	if (ret == 0) {
		lines[line].src_port = NO_PORT;
		lines[line].cb = NULL;
		lines[line].user = NULL;
	}
	busy_mask &= ~BIT(line);
	k_spin_unlock(&fe_lock, key);
	n32h7_lock_release(&tok);
	if (!k_is_in_isr() && !k_is_pre_kernel()) {
		(void)k_mutex_unlock(&gpio_intc_op_mutex);
	}
	return ret;
}

int n32_gpio_intc_set_interrupt_mask(uint16_t line, uint8_t port, bool enable)
{
	k_spinlock_key_t key;
	int ret;

	if (line >= GPIO_INTC_LINES || port > 10U ||
	    (port == 10U && line > 7U)) {
		return -EINVAL;
	}
	/* Hold fe_lock across the ownership check and the per-core mask update
	 * so a concurrent disable/reconfigure cannot change the owner between
	 * the check and the write.  Lock order: fe_lock -> EXTI data->lock.
	 */
	key = k_spin_lock(&fe_lock);
	if (lines[line].src_port != port) {
		k_spin_unlock(&fe_lock, key);
		return 0;
	}
	ret = n32_exti_set_interrupt_mask_locked(line, enable);
	k_spin_unlock(&fe_lock, key);
	return ret;
}

int n32_gpio_intc_get_line_src_port(uint16_t line)
{
	k_spinlock_key_t key;
	uint8_t port;

	if (line >= GPIO_INTC_LINES) {
		return -1;
	}
	key = k_spin_lock(&fe_lock);
	port = lines[line].src_port;
	k_spin_unlock(&fe_lock, key);
	return (port == NO_PORT) ? -1 : (int)port;
}

int n32_gpio_intc_set_irq_callback(uint16_t line, n32_gpio_intc_cb_t cb, void *user)
{
	k_spinlock_key_t key;

	if (line >= GPIO_INTC_LINES || cb == NULL) {
		return -EINVAL;
	}
	key = k_spin_lock(&fe_lock);
	if (lines[line].cb != NULL &&
	    (lines[line].cb != cb || lines[line].user != user)) {
		k_spin_unlock(&fe_lock, key);
		return -EBUSY;
	}
	lines[line].cb = cb;
	lines[line].user = user;
	k_spin_unlock(&fe_lock, key);
	return 0;
}

int n32_gpio_intc_remove_irq_callback(uint16_t line)
{
	k_spinlock_key_t key;

	if (line >= GPIO_INTC_LINES) {
		return -EINVAL;
	}
	key = k_spin_lock(&fe_lock);
	lines[line].cb = NULL;
	lines[line].user = NULL;
	k_spin_unlock(&fe_lock, key);
	return 0;
}

uint32_t n32_gpio_intc_get_pending(void)
{
	return n32_exti_get_pending_bank0();
}
