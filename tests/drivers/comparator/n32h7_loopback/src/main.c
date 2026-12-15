/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/comparator.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/sections.h>
#include <zephyr/ztest.h>

#define N32H7_COMP_NODE DT_NODELABEL(comp1)
#define N32H7_COMP_GPIO DT_NODELABEL(gpio_b)

#define N32H7_COMP_RESULT_PASS 0x50415353U
#define N32H7_COMP_RESULT_FAIL 0x4641494CU

Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h7_comp_test_result;

ZTEST(n32h7_comp, test_gpio_loopback)
{
	const struct device *comp = DEVICE_DT_GET(N32H7_COMP_NODE);
	const struct device *gpio = DEVICE_DT_GET(N32H7_COMP_GPIO);

	n32h7_comp_test_result = N32H7_COMP_RESULT_FAIL;

	zassert_true(device_is_ready(comp), "COMP1 is not ready");
	zassert_true(device_is_ready(gpio), "GPIOB is not ready");

	zassert_ok(gpio_pin_configure(gpio, 0, GPIO_OUTPUT_ACTIVE), "PB0 configure failed");
	zassert_ok(gpio_pin_configure(gpio, 1, GPIO_OUTPUT_INACTIVE), "PB1 configure failed");

	k_busy_wait(1000U);
	zassert_equal(comparator_get_output(comp), 1, "PB0 high / PB1 low expected 1");

	zassert_ok(gpio_pin_set(gpio, 0, 0), "PB0 low failed");
	zassert_ok(gpio_pin_set(gpio, 1, 1), "PB1 high failed");

	k_busy_wait(1000U);
	zassert_equal(comparator_get_output(comp), 0, "PB0 low / PB1 high expected 0");

	n32h7_comp_test_result = N32H7_COMP_RESULT_PASS;
}

ZTEST_SUITE(n32h7_comp, NULL, NULL, NULL, NULL, NULL);
