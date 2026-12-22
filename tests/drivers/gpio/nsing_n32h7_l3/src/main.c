/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 *
 * L3 loopback tests. One external jumper pair per GPIO port is used
 * (fixture n32h7_gpio_loopback_all_ports); PB0 -> PB1 is the primary
 * pair for the deep edge/EXTI tests. Pins occupied by board keys, LEDs
 * and UART consoles are avoided.
 */

#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/ztest.h>

#include <soc.h>
#include <n32h7_exti_bank.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>
#include <zephyr/drivers/interrupt_controller/gpio_intc_n32h7.h>

struct gpio_n32h7_l3_fixture {
	volatile uint32_t edge_count;
	volatile uint32_t line5_count;
	volatile uint32_t line6_count;
	struct gpio_callback edge_cb;
	struct gpio_callback line5_cb;
	struct gpio_callback line6_cb;
	volatile uint32_t loopback_edge_count;
	struct gpio_callback loopback_cb;
};

/* ISR/callback context accesses the suite fixture through this pointer. */
static struct gpio_n32h7_l3_fixture fixture_data;
static struct gpio_n32h7_l3_fixture *fixture_state;


#define GPIOA_DEV DEVICE_DT_GET(DT_NODELABEL(gpioa))
#define LOOPBACK_DEV DEVICE_DT_GET(DT_NODELABEL(gpio_b))
#define DRIVE_PIN 0U
#define EDGE_PIN  1U


static void edge_handler(const struct device *port, struct gpio_callback *cb,
			 uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	if ((pins & (BIT(EDGE_PIN) | BIT(DRIVE_PIN))) != 0U) {
		fixture_state->edge_count++;
	}
}

static void line5_handler(const struct device *port, struct gpio_callback *cb,
			  uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	if ((pins & BIT(7)) != 0U) {
		fixture_state->line5_count++;
	}
}

static void line6_handler(const struct device *port, struct gpio_callback *cb,
			  uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	if ((pins & BIT(8)) != 0U) {
		fixture_state->line6_count++;
	}
}

static void pulse_drive(void)
{
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 1));
	k_msleep(5);
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
	k_msleep(5);
}

static void *suite_setup(void)
{
	fixture_state = &fixture_data;
	return &fixture_data;
}

static void suite_before(void *fixture)
{
	ARG_UNUSED(fixture);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, DRIVE_PIN,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INPUT));
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
	k_msleep(5);
}

ZTEST_SUITE(gpio_n32h7_l3, NULL, suite_setup, suite_before, NULL, NULL);

/** @brief test edge rising callback. */
ZTEST_F(gpio_n32h7_l3, test_edge_rising_callback)
{
	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(EDGE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));

	pulse_drive();
	zassert_equal(fixture->edge_count, 1U);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
}

/** @brief test disable only and enable only. */
ZTEST_F(gpio_n32h7_l3, test_disable_only_and_enable_only)
{
	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(EDGE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));

	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_true((*n32h7_exti_imask(0) & BIT(EDGE_PIN)) == 0U);
	zassert_true((EXTI->RT_CFG[0] & BIT(EDGE_PIN)) != 0U);
	pulse_drive();
	zassert_equal(fixture->edge_count, 0U);

	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_MODE_ENABLE_ONLY));
	zassert_true((*n32h7_exti_imask(0) & BIT(EDGE_PIN)) != 0U);
	zassert_true((EXTI->RT_CFG[0] & BIT(EDGE_PIN)) != 0U);
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	pulse_drive();
	zassert_equal(fixture->edge_count, 1U);

	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
}

/** @brief test disconnect clears stale pending. */
ZTEST_F(gpio_n32h7_l3, test_disconnect_clears_stale_pending)
{
	const uint32_t irq = DT_IRQ_BY_NAME(DT_NODELABEL(exti), exti1, irq);
	bool pending = false;

	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(EDGE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, DRIVE_PIN,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	irq_disable(irq);
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	pulse_drive();
	zassert_ok(n32_exti_is_pending(EDGE_PIN, &pending));
	zassert_true(pending);
	zassert_equal(fixture->edge_count, 0U);

	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_DISCONNECTED));
	zassert_ok(n32_exti_is_pending(EDGE_PIN, &pending));
	zassert_false(pending);
	irq_enable(irq);

	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	k_msleep(5);
	zassert_equal(fixture->edge_count, 0U);
	pulse_drive();
	zassert_equal(fixture->edge_count, 1U);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
}

/** @brief test disable clears stale pending. */
ZTEST_F(gpio_n32h7_l3, test_disable_clears_stale_pending)
{
	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(EDGE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));

	/* Edge while disabled must not fire a stale callback after re-enable. */
	pulse_drive();
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	k_msleep(5);
	zassert_equal(fixture->edge_count, 0U);
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));

	pulse_drive();
	zassert_equal(fixture->edge_count, 1U);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
}

/** @brief test falling and both edges. */
ZTEST_F(gpio_n32h7_l3, test_falling_and_both_edges)
{
	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(EDGE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));

	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_FALLING));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 1));
	k_msleep(5);
	zassert_equal(fixture->edge_count, 0U);
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
	k_msleep(5);
	zassert_equal(fixture->edge_count, 1U);

	fixture->edge_count = 0U;
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_BOTH));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 1));
	k_msleep(5);
	zassert_equal(fixture->edge_count, 1U);
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
	k_msleep(5);
	zassert_equal(fixture->edge_count, 2U);

	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
}

/** @brief test exti t01e t14 edge sequence. */
ZTEST_F(gpio_n32h7_l3, test_exti_t01e_t14_edge_sequence)
{
	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(EDGE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));

	for (int32_t i = 0; i < 100; i++) {
		zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 1));
		k_msleep(2);
		zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
		k_msleep(2);
	}
	zassert_equal(fixture->edge_count, 100U);

	fixture->edge_count = 0U;
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_FALLING));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	for (int32_t i = 0; i < 100; i++) {
		zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 1));
		k_msleep(2);
		zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
		k_msleep(2);
	}
	zassert_equal(fixture->edge_count, 100U);

	fixture->edge_count = 0U;
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_BOTH));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	for (int32_t i = 0; i < 100; i++) {
		zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 1));
		k_msleep(2);
		zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
		k_msleep(2);
	}
	zassert_equal(fixture->edge_count, 200U);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
}

/** @brief test exti t03e t04e shared vector reconfigure. */
ZTEST_F(gpio_n32h7_l3, test_exti_t03e_t04e_shared_vector_reconfigure)
{
	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(EDGE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	pulse_drive();
	zassert_equal(fixture->edge_count, 0U);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	pulse_drive();
	zassert_equal(fixture->edge_count, 1U);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
}

/** @brief test exti t03e t04e pa7 pa8 shared vector. */
ZTEST_F(gpio_n32h7_l3, test_exti_t03e_t04e_pa7_pa8_shared_vector)
{
	/* PA7/PA8 share IRQ10 with other lines; self-drive each pin so no
	 * jumpers are required.  Both lines must deliver independent callbacks.
	 */
	fixture->line5_count = 0U;
	fixture->line6_count = 0U;
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 8, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 7,
				      GPIO_INPUT | GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 8,
				      GPIO_INPUT | GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	gpio_init_callback(&fixture->line5_cb, line5_handler, BIT(7));
	gpio_init_callback(&fixture->line6_cb, line6_handler, BIT(8));
	zassert_ok(gpio_add_callback(GPIOA_DEV, &fixture->line5_cb));
	zassert_ok(gpio_add_callback(GPIOA_DEV, &fixture->line6_cb));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 8, GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_clear_pending(7));
	zassert_ok(n32_exti_clear_pending(8));
	zassert_true((*n32h7_exti_imask(0) & (BIT(7) | BIT(8))) ==
		     (BIT(7) | BIT(8)));

	zassert_ok(gpio_pin_set(GPIOA_DEV, 7, 1));
	k_msleep(5);
	zassert_equal(fixture->line5_count, 1U);
	zassert_equal(fixture->line6_count, 0U);
	zassert_ok(gpio_pin_set(GPIOA_DEV, 8, 1));
	k_msleep(5);
	zassert_equal(fixture->line5_count, 1U);
	zassert_equal(fixture->line6_count, 1U);

	/* Full disable of PA7 must not disturb PA8. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_DISABLE));
	zassert_true((*n32h7_exti_imask(0) & BIT(8)) != 0U);
	zassert_ok(gpio_pin_set(GPIOA_DEV, 8, 0));
	k_msleep(5);
	zassert_ok(gpio_pin_set(GPIOA_DEV, 8, 1));
	k_msleep(5);
	zassert_equal(fixture->line6_count, 2U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 8, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(GPIOA_DEV, &fixture->line5_cb));
	zassert_ok(gpio_remove_callback(GPIOA_DEV, &fixture->line6_cb));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 7, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 8, GPIO_INPUT));
}

/** @brief test gpio t16 input output self drive. */
ZTEST_F(gpio_n32h7_l3, test_gpio_t16_input_output_self_drive)
{
	/* PB0 is wired to PB1; PB0 itself can also sample its own output. */
	fixture->edge_count = 0U;
	gpio_init_callback(&fixture->edge_cb, edge_handler, BIT(DRIVE_PIN));
	zassert_ok(gpio_add_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, DRIVE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, DRIVE_PIN,
				      GPIO_INPUT | GPIO_OUTPUT |
				      GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, DRIVE_PIN,
						GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_clear_pending(DRIVE_PIN));
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 1));
	k_msleep(5);
	zassert_true(gpio_pin_get(LOOPBACK_DEV, DRIVE_PIN) == 1);
	zassert_equal(fixture->edge_count, 1U);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, DRIVE_PIN, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(LOOPBACK_DEV, &fixture->edge_cb));
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, DRIVE_PIN,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	k_msleep(5);
}

/** @brief test pending int clears. */
ZTEST_F(gpio_n32h7_l3, test_pending_int_clears)
{
	const uint32_t irq = DT_IRQ_BY_NAME(DT_NODELABEL(exti), exti1, irq);

	fixture->edge_count = 0U;
	/* Earlier tests may leave the drive pin as an input. */
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, DRIVE_PIN,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_set(LOOPBACK_DEV, DRIVE_PIN, 0));
	k_msleep(5);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	/* Keep the line unmasked so hardware latches PEND, but mask the NVIC
	 * vector so the ISR cannot consume the pending bit before we observe
	 * it.
	 */
	irq_disable(irq);
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	pulse_drive();
	zassert_true((gpio_get_pending_int(LOOPBACK_DEV) & BIT(EDGE_PIN)) != 0U);
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	zassert_equal(gpio_get_pending_int(LOOPBACK_DEV) & BIT(EDGE_PIN), 0U);
	irq_enable(irq);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));
}

/** @brief test pending int semantics. */
ZTEST_F(gpio_n32h7_l3, test_pending_int_semantics)
{
	ARG_UNUSED(fixture);
	const uint32_t irq1 = DT_IRQ_BY_NAME(DT_NODELABEL(exti), exti1, irq);
	const uint32_t irq9_5 = DT_IRQ_BY_NAME(DT_NODELABEL(exti), exti9_5, irq);
	const struct device *gpiod = DEVICE_DT_GET(DT_NODELABEL(gpio_d));
	bool pending = false;

	/* PB1/line 1: masked lines must not latch PEND; unmasked lines do. */
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, DRIVE_PIN,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_EDGE_RISING));
	irq_disable(irq1);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	pulse_drive();
	zassert_ok(n32_exti_is_pending(EDGE_PIN, &pending));
	zassert_false(pending);
	zassert_equal(gpio_get_pending_int(LOOPBACK_DEV) & BIT(EDGE_PIN), 0U);

	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN,
						GPIO_INT_MODE_ENABLE_ONLY));
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	pulse_drive();
	zassert_ok(n32_exti_is_pending(EDGE_PIN, &pending));
	zassert_true(pending);
	zassert_true((gpio_get_pending_int(LOOPBACK_DEV) & BIT(EDGE_PIN)) != 0U);
	/* Per-port filtering: another port must not report line 1. */
	zassert_equal(gpio_get_pending_int(GPIOA_DEV) & BIT(EDGE_PIN), 0U);
	zassert_equal(gpio_get_pending_int(gpiod) & BIT(EDGE_PIN), 0U);
	zassert_ok(n32_exti_clear_pending(EDGE_PIN));
	zassert_ok(n32_exti_is_pending(EDGE_PIN, &pending));
	zassert_false(pending);
	zassert_equal(gpio_get_pending_int(LOOPBACK_DEV) & BIT(EDGE_PIN), 0U);
	irq_enable(irq1);
	zassert_ok(gpio_pin_interrupt_configure(LOOPBACK_DEV, EDGE_PIN, GPIO_INT_DISABLE));

	/* PA7/PA8 (lines 7 and 8): W1C must clear only the selected line. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 8, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 7,
				      GPIO_INPUT | GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 8,
				      GPIO_INPUT | GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 8, GPIO_INT_EDGE_RISING));
	irq_disable(irq9_5);
	zassert_ok(n32_exti_clear_pending(7));
	zassert_ok(n32_exti_clear_pending(8));
	zassert_ok(gpio_pin_set(GPIOA_DEV, 7, 1));
	zassert_ok(gpio_pin_set(GPIOA_DEV, 8, 1));
	k_msleep(5);
	zassert_equal(gpio_get_pending_int(GPIOA_DEV) & (BIT(7) | BIT(8)),
		      (BIT(7) | BIT(8)));
	zassert_equal(gpio_get_pending_int(LOOPBACK_DEV) & (BIT(7) | BIT(8)), 0U);
	zassert_ok(n32_exti_clear_pending(7));
	zassert_ok(n32_exti_is_pending(7, &pending));
	zassert_false(pending);
	zassert_ok(n32_exti_is_pending(8, &pending));
	zassert_true(pending);
	zassert_true((gpio_get_pending_int(GPIOA_DEV) & BIT(8)) != 0U);
	zassert_ok(n32_exti_clear_pending(8));
	zassert_ok(n32_exti_is_pending(8, &pending));
	zassert_false(pending);
	irq_enable(irq9_5);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 8, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 7, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 8, GPIO_INPUT));
}

/** @brief test shared exti line0 conflict. */
ZTEST_F(gpio_n32h7_l3, test_shared_exti_line0_conflict)
{
	ARG_UNUSED(fixture);
	const struct device *gpioc = DEVICE_DT_GET(DT_NODELABEL(gpio_c));

	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 0, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(gpioc, 0, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(gpioc, 0, GPIO_INPUT));

	/* PA0 and PC0 share EXTI line 0: only one source port may own it. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 0,
						GPIO_INT_EDGE_RISING));
	zassert_equal(gpio_pin_interrupt_configure(gpioc, 0,
			GPIO_INT_EDGE_RISING), -EBUSY);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 0, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(gpioc, 0,
						GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(gpioc, 0, GPIO_INT_DISABLE));
}

struct loop_pair {
	const struct device *dev;
	gpio_pin_t out;
	gpio_pin_t in;
	const char *name;
};

#define LOOP_PAIR(_node, _out, _in, _name) \
	{ .dev = DEVICE_DT_GET(DT_NODELABEL(_node)), .out = (_out), .in = (_in), .name = (_name) }

#if defined(CONFIG_SOC_SERIES_N32H76X)
/* N32H765IIB7_STB V1.1 exposes ports A-H only and uses these jumper pairs. */
static const struct loop_pair loop_pairs[] = {
	LOOP_PAIR(gpioa, 5U, 6U, "PA5->PA6"),
	LOOP_PAIR(gpio_b, 0U, 1U, "PB0->PB1"),
	LOOP_PAIR(gpio_c, 4U, 5U, "PC4->PC5"),
	LOOP_PAIR(gpio_d, 12U, 13U, "PD12->PD13"),
	LOOP_PAIR(gpio_e, 2U, 3U, "PE2->PE3"),
	LOOP_PAIR(gpio_f, 1U, 2U, "PF1->PF2"),
	LOOP_PAIR(gpio_g, 0U, 1U, "PG0->PG1"),
	LOOP_PAIR(gpio_h, 4U, 5U, "PH4->PH5"),
};
#else
static const struct loop_pair loop_pairs[] = {
	LOOP_PAIR(gpioa, 5U, 6U, "PA5->PA6"),
	LOOP_PAIR(gpio_b, 0U, 1U, "PB0->PB1"),
	LOOP_PAIR(gpio_c, 4U, 5U, "PC4->PC5"),
	LOOP_PAIR(gpio_d, 10U, 11U, "PD10->PD11"),
	LOOP_PAIR(gpio_e, 0U, 1U, "PE0->PE1"),
	LOOP_PAIR(gpio_f, 0U, 1U, "PF0->PF1"),
	LOOP_PAIR(gpio_g, 0U, 1U, "PG0->PG1"),
	LOOP_PAIR(gpio_h, 2U, 3U, "PH2->PH3"),
	LOOP_PAIR(gpio_i, 0U, 1U, "PI0->PI1"),
	LOOP_PAIR(gpio_j, 0U, 1U, "PJ0->PJ1"),
	LOOP_PAIR(gpio_k, 0U, 1U, "PK0->PK1"),
};
#endif


static void loopback_handler(const struct device *port, struct gpio_callback *cb,
			     uint32_t pins)
{
	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);
	fixture_state->loopback_edge_count++;
}

/** @brief test loopback all port pairs. */
ZTEST_F(gpio_n32h7_l3, test_loopback_all_port_pairs)
{
	for (size_t i = 0; i < ARRAY_SIZE(loop_pairs); i++) {
		const struct loop_pair *p = &loop_pairs[i];
		const struct device *dev = p->dev;

		zassert_true(device_is_ready(dev), "%s: GPIO device not ready",
			     p->name);
		zassert_ok(gpio_pin_interrupt_configure(dev, p->in, GPIO_INT_DISABLE));
		zassert_ok(gpio_pin_configure(dev, p->out,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW),
			   "%s: output configure failed", p->name);
		zassert_ok(gpio_pin_configure(dev, p->in, GPIO_INPUT),
			   "%s: input configure failed", p->name);
		zassert_ok(gpio_pin_set(dev, p->out, 0));
		k_msleep(5);
		zassert_equal(gpio_pin_get(dev, p->in), 0,
			      "%s: jumper missing or input stuck high", p->name);

		fixture->loopback_edge_count = 0U;
		gpio_init_callback(&fixture->loopback_cb, loopback_handler, BIT(p->in));
		zassert_ok(gpio_add_callback(dev, &fixture->loopback_cb));
		zassert_ok(gpio_pin_interrupt_configure(dev, p->in,
							GPIO_INT_EDGE_RISING));
		zassert_ok(n32_exti_clear_pending(p->in));
		zassert_ok(gpio_pin_set(dev, p->out, 1));
		k_msleep(5);
		zassert_equal(gpio_pin_get(dev, p->in), 1,
			      "%s: jumper missing or input stuck low", p->name);
		zassert_equal(fixture->loopback_edge_count, 1U,
			      "%s: rising edge callback count", p->name);

		zassert_ok(gpio_pin_interrupt_configure(dev, p->in,
							GPIO_INT_EDGE_BOTH));
		zassert_ok(n32_exti_clear_pending(p->in));
		zassert_ok(gpio_pin_set(dev, p->out, 0));
		k_msleep(5);
		zassert_ok(gpio_pin_set(dev, p->out, 1));
		k_msleep(5);
		zassert_equal(fixture->loopback_edge_count, 3U,
			      "%s: both-edge callback count", p->name);

		zassert_ok(gpio_pin_interrupt_configure(dev, p->in,
							GPIO_INT_DISABLE));
		zassert_ok(gpio_remove_callback(dev, &fixture->loopback_cb));
		zassert_ok(gpio_pin_configure(dev, p->out, GPIO_INPUT));
		zassert_ok(gpio_pin_configure(dev, p->in, GPIO_INPUT));
	}
}
