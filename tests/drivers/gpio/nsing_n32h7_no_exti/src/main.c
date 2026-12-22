/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/ztest.h>

#define GPIOA_DEV DEVICE_DT_GET(DT_NODELABEL(gpioa))
#define GPIOB_DEV DEVICE_DT_GET(DT_NODELABEL(gpio_b))
#define GPIOK_DEV DEVICE_DT_GET(DT_NODELABEL(gpio_k))

ZTEST_SUITE(gpio_n32h7_no_exti, NULL, NULL, NULL, NULL, NULL);

static void dummy_cb(const struct device *port, struct gpio_callback *cb,
		     uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);
}

/** @brief BOOT-T04: minimal DT without an EXTI node. */
ZTEST(gpio_n32h7_no_exti, test_gpio_without_exti_node)
{
	gpio_flags_t flags;
	gpio_port_value_t val;
	struct gpio_callback cb;

	zassert_true(device_is_ready(GPIOA_DEV));
	zassert_true(device_is_ready(GPIOB_DEV));
	zassert_true(device_is_ready(GPIOK_DEV));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 0, &flags));
	zassert_true((flags & GPIO_OUTPUT) != 0U);
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal((val >> 0) & 1U, 1U);
	zassert_ok(gpio_port_set_masked_raw(GPIOA_DEV, BIT(0), BIT(0)));
	zassert_ok(gpio_port_set_bits_raw(GPIOA_DEV, BIT(1)));
	zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(1)));
	zassert_ok(gpio_port_toggle_bits(GPIOA_DEV, BIT(0)));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 1, &flags));
	zassert_true((flags & GPIO_INPUT) != 0U);
	zassert_equal(gpio_pin_configure(GPIOA_DEV, 16, GPIO_INPUT), -EINVAL);

	/* Every interrupt-related API must report -ENOSYS when EXTI is absent. */
	zassert_equal(gpio_pin_interrupt_configure(GPIOA_DEV, 0,
			GPIO_INT_EDGE_RISING), -ENOSYS);
	zassert_equal(gpio_pin_interrupt_configure(GPIOA_DEV, 1,
			GPIO_INT_EDGE_BOTH), -ENOSYS);
	gpio_init_callback(&cb, dummy_cb, BIT(0));
	zassert_equal(gpio_add_callback(GPIOA_DEV, &cb), -ENOSYS);
	zassert_equal(gpio_remove_callback(GPIOA_DEV, &cb), -ENOSYS);
	zassert_equal(gpio_get_pending_int(GPIOA_DEV), -ENOSYS);

	/* GPIOB and GPIOK remain usable without EXTI and also return -ENOSYS. */
	zassert_ok(gpio_pin_configure(GPIOB_DEV, 2,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_port_get_raw(GPIOB_DEV, &val));
	zassert_true((val & BIT(2)) != 0U);
	zassert_ok(gpio_pin_configure(GPIOK_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_port_get_raw(GPIOK_DEV, &val));
	zassert_true((val & BIT(0)) == 0U);
	zassert_equal(gpio_pin_configure(GPIOK_DEV, 8, GPIO_INPUT), -EINVAL);
	zassert_equal(gpio_pin_interrupt_configure(GPIOB_DEV, 2,
			GPIO_INT_EDGE_RISING), -ENOSYS);
	zassert_equal(gpio_pin_interrupt_configure(GPIOK_DEV, 0,
			GPIO_INT_EDGE_FALLING), -ENOSYS);
	zassert_equal(gpio_get_pending_int(GPIOB_DEV), -ENOSYS);
	zassert_equal(gpio_get_pending_int(GPIOK_DEV), -ENOSYS);
}
