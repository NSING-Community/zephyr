/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

#define GPIOA_NODE DT_NODELABEL(gpioa)
#define GPIOC_NODE DT_NODELABEL(gpio_c)

static const struct device *gpioa;
static const struct device *gpioc;
static struct gpio_callback wkup_cb;
static struct gpio_callback key_cb;
static volatile uint32_t cb_wkup;
static volatile uint32_t cb_key1;
static volatile uint32_t cb_key2;
static volatile uint32_t cb_key3;

static void wkup_cb_fn(const struct device *port, struct gpio_callback *cb,
		       uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);
	cb_wkup++;
}

static void key_cb_fn(const struct device *port, struct gpio_callback *cb,
		      uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	if ((pins & BIT(0)) != 0U) {
		cb_key1++;
	}
	if ((pins & BIT(1)) != 0U) {
		cb_key2++;
	}
	if ((pins & BIT(2)) != 0U) {
		cb_key3++;
	}
}

static void poll_state(int32_t prev[4], bool force)
{
	int32_t cur[4];

	cur[0] = gpio_pin_get(gpioa, 0);
	cur[1] = gpio_pin_get(gpioc, 0);
	cur[2] = gpio_pin_get(gpioc, 1);
	cur[3] = gpio_pin_get(gpioc, 2);
	if (force || cur[0] != prev[0] || cur[1] != prev[1] ||
	    cur[2] != prev[2] || cur[3] != prev[3]) {
		printk("KEYPROBE STATE PA0=%d PC0=%d PC1=%d PC2=%d "
		       "CB=%u,%u,%u,%u\n",
		       (int)cur[0], (int)cur[1], (int)cur[2], (int)cur[3],
		       cb_wkup, cb_key1, cb_key2, cb_key3);
		prev[0] = cur[0];
		prev[1] = cur[1];
		prev[2] = cur[2];
		prev[3] = cur[3];
	}
}

static void run_phase(int32_t prev[4], uint32_t iterations)
{
	for (uint32_t i = 0U; i < iterations; i++) {
		k_msleep(100);
		poll_state(prev, false);
	}
}

int main(void)
{
	int32_t prev[4] = { -1, -1, -1, -1 };
	int32_t ret;
	int32_t pa0_int;
	int32_t pc0_int;

	gpioa = DEVICE_DT_GET(GPIOA_NODE);
	gpioc = DEVICE_DT_GET(GPIOC_NODE);
	if (!device_is_ready(gpioa) || !device_is_ready(gpioc)) {
		printk("KEYPROBE ERROR device_not_ready gpioa=%d gpioc=%d\n",
		       device_is_ready(gpioa), device_is_ready(gpioc));
		return 0;
	}

	ret = gpio_pin_configure(gpioa, 0, GPIO_INPUT | GPIO_PULL_DOWN);
	if (ret != 0) {
		printk("KEYPROBE ERROR pa0_configure=%d\n", (int)ret);
		return 0;
	}
	for (uint8_t pin = 0U; pin < 3U; pin++) {
		ret = gpio_pin_configure(gpioc, pin, GPIO_INPUT | GPIO_PULL_UP);
		if (ret != 0) {
			printk("KEYPROBE ERROR pc%u_configure=%d\n",
			       (unsigned int)pin, (int)ret);
			return 0;
		}
	}

	gpio_init_callback(&wkup_cb, wkup_cb_fn, BIT(0));
	gpio_init_callback(&key_cb, key_cb_fn, BIT(0) | BIT(1) | BIT(2));
	ret = gpio_add_callback(gpioa, &wkup_cb);
	if (ret != 0) {
		printk("KEYPROBE ERROR pa0_add_callback=%d\n", (int)ret);
		return 0;
	}
	ret = gpio_add_callback(gpioc, &key_cb);
	if (ret != 0) {
		printk("KEYPROBE ERROR pc_add_callback=%d\n", (int)ret);
		return 0;
	}

	/* PA0 and PC0 share EXTI line 0: the second claim must fail. */
	pa0_int = gpio_pin_interrupt_configure(gpioa, 0, GPIO_INT_EDGE_BOTH);
	pc0_int = gpio_pin_interrupt_configure(gpioc, 0, GPIO_INT_EDGE_BOTH);
	printk("KEYPROBE CONFLICT pa0=%d pc0=%d\n", (int)pa0_int, (int)pc0_int);
	ret = gpio_pin_interrupt_configure(gpioa, 0, GPIO_INT_MODE_DISABLED);
	if (ret != 0) {
		printk("KEYPROBE ERROR pa0_disable=%d\n", (int)ret);
		return 0;
	}

	for (uint8_t pin = 0U; pin < 3U; pin++) {
		ret = gpio_pin_interrupt_configure(gpioc, pin,
						   GPIO_INT_EDGE_BOTH);
		if (ret != 0) {
			printk("KEYPROBE ERROR pc%u_interrupt=%d\n",
			       (unsigned int)pin, (int)ret);
			return 0;
		}
	}
	printk("KEYPROBE PHASE1_READY\n");
	poll_state(prev, true);
	run_phase(prev, 100U);
	k_msleep(100);
	printk("KEYPROBE PHASE1_DONE cb1=%u cb2=%u cb3=%u\n",
	       cb_key1, cb_key2, cb_key3);

	for (uint8_t pin = 0U; pin < 3U; pin++) {
		ret = gpio_pin_interrupt_configure(gpioc, pin,
						   GPIO_INT_MODE_DISABLED);
		if (ret != 0) {
			printk("KEYPROBE ERROR pc%u_disable=%d\n",
			       (unsigned int)pin, (int)ret);
			return 0;
		}
	}
	cb_wkup = 0U;
	ret = gpio_pin_interrupt_configure(gpioa, 0, GPIO_INT_EDGE_BOTH);
	if (ret != 0) {
		printk("KEYPROBE ERROR pa0_interrupt=%d\n", (int)ret);
		return 0;
	}
	printk("KEYPROBE PHASE2_READY\n");
	poll_state(prev, true);
	run_phase(prev, 100U);
	k_msleep(100);
	printk("KEYPROBE PHASE2_DONE cb0=%u\n", cb_wkup);
	printk("KEYPROBE DONE\n");

	for (;;) {
		k_msleep(1000);
	}
}
