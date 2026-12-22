/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/pm/device.h>
#include <zephyr/pm/device_runtime.h>
#include <zephyr/ztest.h>

#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_lock.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>
#include <zephyr/drivers/interrupt_controller/gpio_intc_n32h7.h>

#define GPIOA_DEV DEVICE_DT_GET(DT_NODELABEL(gpioa))

static volatile uint32_t cb_count;
static struct gpio_callback test_cb;

static void test_gpio_cb(const struct device *port, struct gpio_callback *cb,
			 uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	if ((pins & BIT(2)) != 0U) {
		cb_count++;
	}
}

static int raw_pin_interrupt_configure(const struct device *dev, gpio_pin_t pin,
				       gpio_flags_t flags)
{
	const struct gpio_driver_api *api = DEVICE_API_GET(gpio, dev);
	enum gpio_int_mode mode = (enum gpio_int_mode)(flags &
		(GPIO_INT_EDGE | GPIO_INT_DISABLE | GPIO_INT_ENABLE));
	enum gpio_int_trig trig = (enum gpio_int_trig)(flags &
		(GPIO_INT_LOW_0 | GPIO_INT_HIGH_1 | GPIO_INT_WAKEUP));

	return api->pin_interrupt_configure(dev, pin, mode, trig);
}


/** @brief Optional Kconfigs disabled runtime behavior (opt_min scenario). */
ZTEST(gpio_n32h7_int_min, test_optional_kconfig_disabled_runtime)
{
	gpio_port_value_t val;
	enum pm_device_state state;

	if (IS_ENABLED(CONFIG_GPIO_GET_CONFIG) ||
	    IS_ENABLED(CONFIG_GPIO_GET_DIRECTION) ||
	    IS_ENABLED(CONFIG_GPIO_ENABLE_DISABLE_INTERRUPT) ||
	    IS_ENABLED(CONFIG_PM_DEVICE) ||
	    IS_ENABLED(CONFIG_PM_DEVICE_RUNTIME) ||
	    IS_ENABLED(CONFIG_GPIO_HOGS)) {
		ztest_test_skip();
		return;
	}

	zassert_false(IS_ENABLED(CONFIG_GPIO_GET_CONFIG));
	zassert_false(IS_ENABLED(CONFIG_GPIO_GET_DIRECTION));
	zassert_false(IS_ENABLED(CONFIG_GPIO_ENABLE_DISABLE_INTERRUPT));
	zassert_false(IS_ENABLED(CONFIG_PM_DEVICE));
	zassert_false(IS_ENABLED(CONFIG_PM_DEVICE_RUNTIME));
	zassert_false(IS_ENABLED(CONFIG_GPIO_HOGS));
	zassert_true(device_is_ready(GPIOA_DEV));

	/* Core GPIO API remains functional without the optional features. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_true((val & BIT(0)) != 0U);
	zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(0)));
	zassert_ok(gpio_port_set_bits_raw(GPIOA_DEV, BIT(0)));
	zassert_ok(gpio_port_toggle_bits(GPIOA_DEV, BIT(0)));
	zassert_ok(gpio_port_set_masked_raw(GPIOA_DEV, BIT(0), BIT(0)));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT));
	zassert_equal(gpio_pin_configure(GPIOA_DEV, 16, GPIO_INPUT), -EINVAL);
	zassert_equal(gpio_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | GPIO_SINGLE_ENDED), -EINVAL);

	/* PM runtime and state helpers are no-ops/inline when PM_DEVICE=n. */
	zassert_ok(pm_device_runtime_get(GPIOA_DEV));
	zassert_ok(pm_device_runtime_put(GPIOA_DEV));
	zassert_ok(pm_device_state_get(GPIOA_DEV, &state));
	zassert_equal(state, PM_DEVICE_STATE_ACTIVE);
	zassert_true(pm_device_is_powered(GPIOA_DEV));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_DISCONNECTED));
}
ZTEST_SUITE(gpio_n32h7_int_min, NULL, NULL, NULL, NULL, NULL);

/** @brief Runtime behavior with CONFIG_GPIO_ENABLE_DISABLE_INTERRUPT=n. */
ZTEST(gpio_n32h7_int_min, test_interrupt_config_without_enable_disable_option)
{
	bool en;

	zassert_false(IS_ENABLED(CONFIG_GPIO_ENABLE_DISABLE_INTERRUPT));
	zassert_true(device_is_ready(GPIOA_DEV));

	/* Normal edge configuration, callback dispatch and full disable work. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	cb_count = 0U;
	gpio_init_callback(&test_cb, test_gpio_cb, BIT(2));
	zassert_ok(gpio_add_callback(GPIOA_DEV, &test_cb));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) != 0U);

	EXTI->SWIE[0] = BIT(2);
	k_msleep(5);
	zassert_equal(cb_count, 1U);

	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_false(en);
	zassert_equal(n32_gpio_intc_get_line_src_port(2), -1);

	/* Reconfigure after a full disable succeeds. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_FALLING));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);
	zassert_true((EXTI->FT_CFG[0] & BIT(2)) != 0U);
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) == 0U);

	/* Level interrupts remain unsupported; invalid trig is rejected. */
	zassert_equal(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_LEVEL_HIGH), -ENOTSUP);
	zassert_equal(raw_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_EDGE | GPIO_INT_TRIG_WAKE), -EINVAL);

	/* The raw driver interface also accepts normal disable mode. */
	zassert_equal(raw_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_DISABLE), 0);
	zassert_ok(gpio_remove_callback(GPIOA_DEV, &test_cb));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_DISCONNECTED));
}
