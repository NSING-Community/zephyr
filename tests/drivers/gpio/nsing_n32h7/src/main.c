/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/pm/device.h>
#include <zephyr/pm/device_runtime.h>
#include <zephyr/ztest.h>

#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_gpioport.h>
#include <n32h7_lock.h>
#include <n32h7_exti_bank.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>
#include <zephyr/drivers/interrupt_controller/gpio_intc_n32h7.h>

struct gpio_n32h7_fixture {
	volatile uint32_t cb_count;
	volatile int32_t cb_lock_ret;
	struct gpio_callback test_cb;
	volatile int32_t isr_masked_ret;
	volatile int32_t isr_toggle_ret;
	volatile int32_t isr_set_bits_ret;
	volatile int32_t isr_clear_bits_ret;
	volatile int32_t isr_pod_after_masked;
	volatile int32_t isr_pod_after_toggle;
	volatile int32_t isr_pod_after_set;
	volatile int32_t isr_pod_after_clear;
	struct k_sem isr_busy_sem;
	struct k_timer isr_busy_timer;
	struct k_thread cfg_t1_thread;
	struct k_thread cfg_t2_thread;
};

/* ISR/callback context accesses the suite fixture through this pointer. */
static struct gpio_n32h7_fixture fixture_data;
static struct gpio_n32h7_fixture *fixture_state;


#define GPIOA_DEV DEVICE_DT_GET(DT_NODELABEL(gpioa))
#define GPIOB_DEV DEVICE_DT_GET(DT_NODELABEL(gpio_b))
#define GPIOD_DEV DEVICE_DT_GET(DT_NODELABEL(gpio_d))
#define GPIOK_DEV DEVICE_DT_GET(DT_NODELABEL(gpio_k))
#define RCC_DEV   DEVICE_DT_GET(DT_NODELABEL(rcc))
#define EXTI_DEV  DEVICE_DT_GET(DT_NODELABEL(exti))

/* Bypass the public GPIO API assertions for negative driver tests. */
static int raw_pin_configure(const struct device *dev, gpio_pin_t pin,
			     gpio_flags_t flags)
{
	return DEVICE_API_GET(gpio, dev)->pin_configure(dev, pin, flags);
}

static int raw_pin_interrupt_configure(const struct device *dev, gpio_pin_t pin,
				       gpio_flags_t flags)
{
	const struct gpio_driver_api *api = DEVICE_API_GET(gpio, dev);
	enum gpio_int_mode mode = (enum gpio_int_mode)(flags &
		(GPIO_INT_EDGE | GPIO_INT_DISABLE | GPIO_INT_ENABLE |
		 GPIO_INT_ENABLE_DISABLE_ONLY));
	enum gpio_int_trig trig = (enum gpio_int_trig)(flags &
		(GPIO_INT_LOW_0 | GPIO_INT_HIGH_1 | GPIO_INT_WAKEUP));

	return api->pin_interrupt_configure(dev, pin, mode, trig);
}


static void test_gpio_cb(const struct device *port, struct gpio_callback *cb,
			 uint32_t pins)
{
	struct n32h7_lock_token tok;

	ARG_UNUSED(port);
	ARG_UNUSED(cb);
	if ((pins & BIT(2)) != 0U) {
		fixture_state->cb_count++;
		fixture_state->cb_lock_ret = n32h7_lock_try_acquire(&tok);
		if (fixture_state->cb_lock_ret == 0) {
			n32h7_lock_release(&tok);
		}
	}
}

static void *suite_setup(void)
{
	k_sem_init(&fixture_data.isr_busy_sem, 0, 1);
	fixture_state = &fixture_data;
	return &fixture_data;
}

static void suite_before(void *fixture)
{
	ARG_UNUSED(fixture);
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_DISCONNECTED));
	if (!IS_ENABLED(CONFIG_GPIO_HOGS)) {
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 6, GPIO_DISCONNECTED));
	}
	zassert_ok(gpio_pin_configure(GPIOB_DEV, 2, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_configure(GPIOD_DEV, 0, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_configure(GPIOD_DEV, 1, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
}

ZTEST_SUITE(gpio_n32h7, NULL, suite_setup, suite_before, NULL, NULL);

/** @brief test boot hogs. */
ZTEST_F(gpio_n32h7, test_boot_hogs)
{
	ARG_UNUSED(fixture);
	const struct gpio_dt_spec out_high =
		GPIO_DT_SPEC_GET_OR(DT_PATH(zephyr_user), output_high_gpios, {0});
	const struct gpio_dt_spec in =
		GPIO_DT_SPEC_GET_OR(DT_PATH(zephyr_user), input_gpios, {0});
	const struct gpio_dt_spec out_low =
		GPIO_DT_SPEC_GET_OR(DT_PATH(zephyr_user), output_low_gpios, {0});
	gpio_flags_t flags;

	if (!DT_NODE_HAS_PROP(DT_PATH(zephyr_user), output_high_gpios)) {
		ztest_test_skip();
		return;
	}
#if defined(CONFIG_GPIO_HOGS)
	BUILD_ASSERT(CONFIG_GPIO_HOGS_INIT_PRIORITY == 41);
#endif
	zassert_equal(out_high.pin, 4U);
	zassert_equal(in.pin, 5U);
	zassert_equal(out_low.pin, 6U);
	zassert_ok(gpio_pin_get_config_dt(&out_high, &flags));
	zassert_true((flags & (GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH)) ==
		     (GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_get_config_dt(&in, &flags));
	zassert_true((flags & GPIO_INPUT) != 0U);
	zassert_ok(gpio_pin_get_config_dt(&out_low, &flags));
	zassert_true((flags & (GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW)) ==
		     (GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
}

/** @brief test flags and registers. */
ZTEST_F(gpio_n32h7, test_flags_and_registers)
{
	ARG_UNUSED(fixture);
	zassert_true(device_is_ready(GPIOA_DEV));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_equal((GPIOA->PMODE >> 0) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((GPIOA->POTYPE >> 0) & 0x1U, 0U);
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) >> 0) & 0x1U, 1U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) >> 0) & 0x1U, 0U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_SINGLE_ENDED |
				      GPIO_LINE_OPEN_DRAIN | GPIO_OUTPUT_INIT_HIGH));
	zassert_equal((GPIOA->POTYPE >> 0) & 0x1U, 1U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_UP));
	zassert_equal((GPIOA->PUPD >> 2) & 0x3U, N32H7_GPIO_PULL_UP);
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_DOWN));
	zassert_equal((GPIOA->PUPD >> 2) & 0x3U, N32H7_GPIO_PULL_DOWN);
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT));
	zassert_equal((GPIOA->PUPD >> 2) & 0x3U, N32H7_GPIO_PULL_NONE);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_DISCONNECTED));
	zassert_equal((GPIOA->PMODE >> 4) & 0x3U, N32H7_GPIO_MODE_ANALOG);
	zassert_equal((GPIOA->PUPD >> 4) & 0x3U, N32H7_GPIO_PULL_NONE);
}

/** @brief test port ops. */
ZTEST_F(gpio_n32h7, test_port_ops)
{
	ARG_UNUSED(fixture);
	gpio_port_value_t val;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));

	zassert_ok(gpio_port_set_masked_raw(GPIOA_DEV, BIT(0) | BIT(1), BIT(0)));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & (BIT(0) | BIT(1)), BIT(0));

	zassert_ok(gpio_port_set_bits_raw(GPIOA_DEV, BIT(1)));
	zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(0)));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & (BIT(0) | BIT(1)), BIT(1));

	zassert_ok(gpio_port_toggle_bits(GPIOA_DEV, BIT(0) | BIT(1)));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & (BIT(0) | BIT(1)), BIT(0));
}

/** @brief test invalid flags and range. */
ZTEST_F(gpio_n32h7, test_invalid_flags_and_range)
{
	ARG_UNUSED(fixture);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | GPIO_PULL_UP | GPIO_PULL_DOWN), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | GPIO_SINGLE_ENDED), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_LINE_OPEN_DRAIN | GPIO_OUTPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_SINGLE_ENDED), -ENOTSUP);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT_INIT_HIGH), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW | GPIO_OUTPUT_INIT_HIGH),
		      -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 16, GPIO_OUTPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 255, GPIO_INPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOK_DEV, 8, GPIO_INPUT), -EINVAL);
	zassert_ok(gpio_pin_configure(GPIOK_DEV, 7, GPIO_OUTPUT));
}

/** @brief test get config and direction. */
ZTEST_F(gpio_n32h7, test_get_config_and_direction)
{
	ARG_UNUSED(fixture);
	gpio_flags_t flags;
	gpio_port_pins_t in, out;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 0, &flags));
	zassert_true((flags & GPIO_OUTPUT) != 0U);
	zassert_true((flags & GPIO_OUTPUT_INIT_HIGH) != 0U);
	zassert_true((flags & GPIO_ACTIVE_LOW) == 0U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_UP));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 1, &flags));
	zassert_true((flags & GPIO_INPUT) != 0U);
	zassert_true((flags & GPIO_PULL_UP) != 0U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 2, &flags));
	zassert_equal(flags, GPIO_DISCONNECTED);

	zassert_ok(gpio_port_get_direction(GPIOA_DEV, BIT(0) | BIT(1) | BIT(2),
					   &in, &out));
	zassert_equal(in & (BIT(0) | BIT(1) | BIT(2)), BIT(1));
	zassert_equal(out & (BIT(0) | BIT(1) | BIT(2)), BIT(0));
}

/** @brief test exti gpio and non gpio. */
ZTEST_F(gpio_n32h7, test_exti_gpio_and_non_gpio)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	uint32_t word;
	bool en;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(GPIOB_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	word = AFIO->EXTI_CFG[0];
	zassert_equal((word >> 16) & 0xFFU, 0x16U);
	zassert_equal((*n32h7_exti_imask(0) & BIT(2)) != 0U, true);
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);

	/* Same line, different port via the GPIO front-end -> conflict. */
	zassert_equal(gpio_pin_interrupt_configure(GPIOB_DEV, 2,
			GPIO_INT_EDGE_RISING), -EBUSY);
	{
		uint8_t src_port = 0xFFU;

		zassert_ok(n32_exti_gpio_get_source(2, &src_port));
		zassert_equal(src_port, 0U);
	}

	/* DISABLE_ONLY preserves owner/trigger/source. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_equal((*n32h7_exti_imask(0) & BIT(2)) != 0U, false);
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_ENABLE_ONLY));

	/* Full disable clears shared trigger and owner, source remains. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) == 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(2)) == 0U);
	zassert_equal((AFIO->EXTI_CFG[0] >> 16) & 0xFFU, 0x16U);

	/* Non-GPIO configurable line 16 (PVD). */
	zassert_ok(n32_exti_configure_line(16, &cfg));
	zassert_true((EXTI->RT_CFG[0] & BIT(16)) != 0U);
	zassert_ok(n32_exti_disable_line(16));

	/* Reserved line and direct-line invalid requests. */
	zassert_equal(n32_exti_configure_line(26, &cfg), -EINVAL);
	zassert_equal(n32_exti_drc_configure(51, true, false), -ENOTSUP);
	zassert_ok(n32_exti_drc_configure(51, false, true));
}

/** @brief test exti callbacks. */
ZTEST_F(gpio_n32h7, test_exti_callbacks)
{
	uint32_t pending;
	bool en;

	fixture->cb_count = 0U;
	gpio_init_callback(&fixture->test_cb, test_gpio_cb, BIT(2));
	zassert_ok(gpio_add_callback(GPIOA_DEV, &fixture->test_cb));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));

	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_false(en);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_ENABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);

	zassert_equal(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_LEVEL_HIGH), -ENOTSUP);
	zassert_equal(raw_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_EDGE | GPIO_INT_TRIG_WAKE), -EINVAL);

	/* Wakeup maps to current-core EMASK; no PEND guarantee needed. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_EDGE_RISING | GPIO_INT_WAKEUP));
	zassert_ok(n32_exti_get_event_mask(2, &en));
	zassert_true(en);

	{
		const uint32_t irq = DT_IRQ_BY_NAME(DT_NODELABEL(exti), exti2, irq);

		irq_disable(irq);
		zassert_ok(n32_exti_clear_pending(2));
		zassert_ok(n32_exti_sw_interrupt(2));
		pending = gpio_get_pending_int(GPIOA_DEV);
		zassert_true((pending & BIT(2)) != 0U);
		zassert_ok(n32_exti_clear_pending(2));
		zassert_equal(gpio_get_pending_int(GPIOA_DEV) & BIT(2), 0U);
		irq_enable(irq);
	}

	/* The callback runs after the driver released its locks, so it can
	 * acquire the global lock from ISR context.
	 */
	fixture->cb_count = 0U;
	fixture->cb_lock_ret = -EAGAIN;
	EXTI->SWIE[0] = BIT(2);
	k_msleep(5);
	zassert_equal(fixture->cb_count, 1U);
	zassert_equal(fixture->cb_lock_ret, 0);

	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_ok(gpio_remove_callback(GPIOA_DEV, &fixture->test_cb));
	zassert_equal(gpio_remove_callback(GPIOA_DEV, &fixture->test_cb), -EINVAL);
}

/** @brief test pinctrl gpioport. */
ZTEST_F(gpio_n32h7, test_pinctrl_gpioport)
{
	ARG_UNUSED(fixture);
	pinctrl_soc_pin_t pins[4];
	uint32_t cfg;
	int32_t ret;

	/* PA1 output 3.3V 4mA (DS=10). */
	pins[0].pinmux = N32H7_PINMUX_NO_AF('A', 1, N32H7_PIN_OUTPUT,
					    N32H7_PULL_NONE) |
			 N32H7_PIN_OUTPUT_VALID;
	pins[0].drive_ua = 4000U;
	pins[0].flags = 0U;
	pins[0].slew = N32H7_SLEW_KEEP;

	/* PA6 analog default -> ANAEN_CFG0 bit8. */
	pins[1].pinmux = N32H7_PINMUX_NO_AF('A', 6, N32H7_PIN_ANALOG,
					    N32H7_PULL_NONE);
	pins[1].drive_ua = 0U;
	pins[1].flags = N32H7_PIN_F_ANALOG_CH;
	pins[1].slew = N32H7_SLEW_KEEP;

	/* PD0 HS mode + VREF default. */
	pins[2].pinmux = N32H7_PINMUX_NO_AF('D', 0, N32H7_PIN_ANALOG,
					    N32H7_PULL_NONE);
	pins[2].drive_ua = 0U;
	pins[2].flags = N32H7_PIN_F_HS_MODE;
	pins[2].slew = N32H7_SLEW_KEEP;

	/* PA6 analog disabled -> ANAEN cleared. */
	pins[3].pinmux = N32H7_PINMUX_NO_AF('A', 6, N32H7_PIN_ANALOG,
					    N32H7_PULL_NONE);
	pins[3].drive_ua = 0U;
	pins[3].flags = N32H7_PIN_F_ANALOG_CH_DIS;
	pins[3].slew = N32H7_SLEW_KEEP;

	zassert_ok(pinctrl_configure_pins(pins, 1, 0));
	cfg = GPIOA->DS;
	zassert_equal((cfg >> 2) & 0x3U, 2U);

	zassert_ok(pinctrl_configure_pins(&pins[1], 1, 0));
	zassert_true((AFIO->ANAEN_CFG0 & BIT(8)) != 0U);

	zassert_ok(pinctrl_configure_pins(&pins[2], 1, 0));
	zassert_true((AFIO->HSMODE_CFG[1] & BIT(0)) != 0U);
	zassert_true((AFIO->HSMODE_VREF_EN[0] & BIT(13)) != 0U);

	zassert_ok(pinctrl_configure_pins(&pins[3], 1, 0));
	zassert_true((AFIO->ANAEN_CFG0 & BIT(8)) == 0U);

	/* Invalid analog + pull returns -EINVAL without touching PUPD. */
	pins[3].flags = N32H7_PIN_F_ANALOG_CH;
	pins[3].pinmux = N32H7_PINMUX_NO_AF('A', 6, N32H7_PIN_ANALOG,
					    N32H7_PULL_UP);
	ret = n32h7_gpioport_validate_pin(0, 6, &pins[3]);
	zassert_equal(ret, -EINVAL);
}

/** @brief test exti tssel and info. */
ZTEST_F(gpio_n32h7, test_exti_tssel_and_info)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_info info;
	uint8_t line = 0U;
	uint32_t before = EXTI->TSSEL;

	zassert_ok(n32_exti_get_line_info(0, &info));
	zassert_equal(info.kind, N32_EXTI_LINE_CONFIGURABLE);
	zassert_equal(info.reg_bit, 0U);
	zassert_equal(info.gpio, 1U);
	zassert_ok(n32_exti_get_line_info(24, &info));
	zassert_equal(info.kind, N32_EXTI_LINE_DIRECT);
	zassert_ok(n32_exti_get_line_info(51, &info));
	zassert_equal(info.kind, N32_EXTI_LINE_DIRECT);
	zassert_equal(n32_exti_get_line_info(91, &info), -EINVAL);

	zassert_equal(EXTI->TSSEL, before);
	zassert_ok(n32_exti_tssel_select(7U));
	zassert_ok(n32_exti_tssel_get(&line));
	zassert_equal(line, 7U);
	zassert_equal(EXTI->TSSEL & ~(0xFU << 8), before & ~(0xFU << 8));
	zassert_ok(n32_exti_tssel_select(0U));
}

/** @brief test clock and pm save restore. */
ZTEST_F(gpio_n32h7, test_clock_and_pm_save_restore)
{
	ARG_UNUSED(fixture);
	struct n32h7_gpio_pm_ctx ctx;
	uint32_t v;

	zassert_ok(clock_control_on(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	zassert_ok(clock_control_off(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	zassert_ok(clock_control_on(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));

	/* Permanent gates: off must return 0 and never clear the bit. */
	v = RCC->APB5EN2 & BIT(15);
	zassert_ok(clock_control_off(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_EXTI));
	zassert_equal(RCC->APB5EN2 & BIT(15), v);
	zassert_ok(clock_control_off(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_AFIO));
	zassert_ok(clock_control_off(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_AFIO_LP));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(n32h7_gpioport_save(GPIOA, &ctx));
	zassert_true(ctx.valid);
	zassert_true((ctx.saved_pins & BIT(0)) != 0U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(n32h7_gpioport_restore(GPIOA, &ctx));
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) >> 0) & 0x1U, 1U);
	zassert_equal((GPIOA->PMODE >> 0) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
}

/** @brief test lock api. */
ZTEST_F(gpio_n32h7, test_lock_api)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;
	struct n32h7_lock_token tok2;

	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_true(n32h7_lock_ready());
	/* Same-context recursion must not deadlock. */
	int32_t try_ret = n32h7_lock_try_acquire(&tok2);

	zassert_true(try_ret == -EBUSY || try_ret == 0);
	if (try_ret == 0) {
		n32h7_lock_release(&tok2);
	}
	n32h7_lock_release(&tok);

	zassert_ok(n32h7_lock_try_acquire(&tok));
	n32h7_lock_release(&tok);
}


static void isr_busy_timer_fn(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	fixture_state->isr_masked_ret = gpio_port_set_masked_raw(GPIOA_DEV, BIT(1), BIT(1));
	fixture_state->isr_pod_after_masked = (n32h7_gpioport_read_pod(GPIOA) & BIT(1)) != 0U;
	fixture_state->isr_toggle_ret = gpio_port_toggle_bits(GPIOA_DEV, BIT(1));
	fixture_state->isr_pod_after_toggle = (n32h7_gpioport_read_pod(GPIOA) & BIT(1)) != 0U;
	fixture_state->isr_set_bits_ret = gpio_port_set_bits_raw(GPIOA_DEV, BIT(1));
	fixture_state->isr_pod_after_set = (n32h7_gpioport_read_pod(GPIOA) & BIT(1)) != 0U;
	fixture_state->isr_clear_bits_ret = gpio_port_clear_bits_raw(GPIOA_DEV, BIT(1));
	fixture_state->isr_pod_after_clear = (n32h7_gpioport_read_pod(GPIOA) & BIT(1)) != 0U;
	k_sem_give(&fixture_state->isr_busy_sem);
}

/** @brief test isr lock busy pbsc. */
ZTEST_F(gpio_n32h7, test_isr_lock_busy_pbsc)
{
	struct n32h7_lock_token tok;

	if (!n32h7_lock_is_dual()) {
		/* Single-core/local-backend build: exercise the same data path
		 * without cross-core lock contention.
		 */
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
		zassert_ok(gpio_port_set_bits_raw(GPIOA_DEV, BIT(1)));
		zassert_ok(gpio_port_set_masked_raw(GPIOA_DEV, BIT(1), 0U));
		zassert_ok(gpio_port_toggle_bits(GPIOA_DEV, BIT(1)));
		zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(1)));
		return;
	}
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(1)));
	zassert_ok(n32h7_lock_acquire(&tok));

	fixture->isr_masked_ret = 0x7FFFFFFF;
	fixture->isr_toggle_ret = 0x7FFFFFFF;
	fixture->isr_set_bits_ret = 0x7FFFFFFF;
	fixture->isr_clear_bits_ret = 0x7FFFFFFF;
	k_sem_reset(&fixture->isr_busy_sem);
	k_timer_init(&fixture->isr_busy_timer, isr_busy_timer_fn, NULL);
	k_timer_start(&fixture->isr_busy_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&fixture->isr_busy_sem, K_MSEC(1000)));
	n32h7_lock_release(&tok);

	zassert_equal(fixture->isr_masked_ret, -EBUSY);
	zassert_equal(fixture->isr_pod_after_masked, 0);
	zassert_equal(fixture->isr_toggle_ret, -EBUSY);
	zassert_equal(fixture->isr_pod_after_toggle, 0);
	if (IS_ENABLED(CONFIG_N32H7_GPIO_POD_DIRECT_WRITE)) {
		/* Fallback path: set_bits/clear_bits also take the global lock. */
		zassert_equal(fixture->isr_set_bits_ret, -EBUSY);
		zassert_equal(fixture->isr_pod_after_set, 0);
		zassert_equal(fixture->isr_clear_bits_ret, -EBUSY);
		zassert_equal(fixture->isr_pod_after_clear, 0);
	} else {
		/* DS4 path: PBSC/PBC are single hardware writes and never busy. */
		zassert_equal(fixture->isr_set_bits_ret, 0);
		zassert_equal(fixture->isr_pod_after_set, 1);
		zassert_equal(fixture->isr_clear_bits_ret, 0);
		zassert_equal(fixture->isr_pod_after_clear, 0);
	}
}

K_THREAD_STACK_DEFINE(cfg_t1_stack, 1024);
K_THREAD_STACK_DEFINE(cfg_t2_stack, 1024);

static void cfg_thread_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	gpio_pin_t pin = (gpio_pin_t)(uintptr_t)p1;

	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(gpio_pin_configure(GPIOA_DEV, pin,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
		zassert_ok(gpio_pin_set(GPIOA_DEV, pin, (i & 1) != 0));
	}
}

/** @brief test gpio t01 output initial and pod. */
ZTEST_F(gpio_n32h7, test_gpio_t01_output_initial_and_pod)
{
	ARG_UNUSED(fixture);
	uint16_t pod;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_equal((GPIOA->PMODE >> 0) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((GPIOA->POTYPE >> 0) & 0x1U, 0U);
	pod = n32h7_gpioport_read_pod(GPIOA);
	zassert_equal((pod >> 0) & 0x1U, 1U);

	/* Output without INIT must not alter POD. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0, GPIO_OUTPUT));
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) >> 0) & 0x1U, 1U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_SINGLE_ENDED |
				      GPIO_LINE_OPEN_DRAIN | GPIO_OUTPUT_INIT_LOW));
	zassert_equal((GPIOA->POTYPE >> 0) & 0x1U, 1U);
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) >> 0) & 0x1U, 0U);
}

/** @brief test gpio t02 t03 input pull disconnect. */
ZTEST_F(gpio_n32h7, test_gpio_t02_t03_input_pull_disconnect)
{
	ARG_UNUSED(fixture);
	gpio_flags_t flags;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT));
	zassert_equal((GPIOA->PUPD >> 2) & 0x3U, N32H7_GPIO_PULL_NONE);
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_UP));
	zassert_equal((GPIOA->PUPD >> 2) & 0x3U, N32H7_GPIO_PULL_UP);
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_DOWN));
	zassert_equal((GPIOA->PUPD >> 2) & 0x3U, N32H7_GPIO_PULL_DOWN);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_DISCONNECTED));
	zassert_equal((GPIOA->PMODE >> 4) & 0x3U, N32H7_GPIO_MODE_ANALOG);
	zassert_equal((GPIOA->PUPD >> 4) & 0x3U, N32H7_GPIO_PULL_NONE);
	zassert_false(gpio_pin_is_input(GPIOA_DEV, 2));
	zassert_false(gpio_pin_is_output(GPIOA_DEV, 2));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 2, &flags));
	zassert_equal(flags, GPIO_DISCONNECTED);
}

/** @brief test gpio t04 t06 t07 t08 api errors. */
ZTEST_F(gpio_n32h7, test_gpio_t04_t06_t07_t08_api_errors)
{
	ARG_UNUSED(fixture);
	gpio_flags_t flags;
	gpio_port_pins_t in, out;

	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | GPIO_PULL_UP | GPIO_PULL_DOWN), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | GPIO_SINGLE_ENDED), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_LINE_OPEN_DRAIN | GPIO_OUTPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_SINGLE_ENDED), -ENOTSUP);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT_INIT_HIGH), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW | GPIO_OUTPUT_INIT_HIGH),
		      -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | BIT(30)), -ENOTSUP);
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_SINGLE_ENDED | GPIO_LINE_OPEN_DRAIN));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_OUTPUT | GPIO_INPUT |
				      GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 1, &flags));
	zassert_true((flags & GPIO_OUTPUT) != 0U);
	zassert_true((flags & GPIO_INPUT) != 0U);
	zassert_true((flags & GPIO_OUTPUT_INIT_HIGH) != 0U);
	zassert_true((flags & GPIO_ACTIVE_LOW) == 0U);
	zassert_true(gpio_pin_is_input(GPIOA_DEV, 1));
	zassert_true(gpio_pin_is_output(GPIOA_DEV, 1));

	zassert_ok(gpio_port_get_direction(GPIOA_DEV, BIT(0) | BIT(1), &in, &out));
	zassert_equal(in & (BIT(0) | BIT(1)), BIT(1));
	zassert_equal(out & (BIT(0) | BIT(1)), BIT(0) | BIT(1));
}

/** @brief test gpio t09 swie and mask. */
ZTEST_F(gpio_n32h7, test_gpio_t09_swie_and_mask)
{
	ARG_UNUSED(fixture);
	bool en;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);
	zassert_equal((AFIO->EXTI_CFG[0] >> 16) & 0xFFU, 0x16U);
	zassert_ok(n32_exti_sw_interrupt(2));
	/* SWIE is write-1 self-clearing. */
	zassert_equal((EXTI->SWIE[0] & BIT(2)) != 0U, false);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
}

/** @brief test gpio t10 t11 range and reserved. */
ZTEST_F(gpio_n32h7, test_gpio_t10_t11_range_and_reserved)
{
	ARG_UNUSED(fixture);
	zassert_ok(gpio_pin_configure(GPIOK_DEV, 0, GPIO_OUTPUT));
	zassert_ok(gpio_pin_configure(GPIOK_DEV, 7, GPIO_OUTPUT));
	zassert_equal(raw_pin_configure(GPIOK_DEV, 8, GPIO_INPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOK_DEV, 15, GPIO_INPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 16, GPIO_INPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 32, GPIO_INPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 255, GPIO_INPUT), -EINVAL);
	zassert_equal(GPIO_DT_RESERVED_RANGES_NGPIOS(DT_NODELABEL(gpioa), 16), 0U);
	zassert_true(gpio_port_pin_is_supported(0xFFFFU, 0));
	zassert_false(gpio_port_pin_is_supported(0xFFFFU, 16));
}

/** @brief test gpio t12 callbacks add remove. */
ZTEST_F(gpio_n32h7, test_gpio_t12_callbacks_add_remove)
{
	struct gpio_callback cb1, cb2;

	fixture->cb_count = 0U;
	gpio_init_callback(&cb1, test_gpio_cb, BIT(2));
	gpio_init_callback(&cb2, test_gpio_cb, BIT(3));
	zassert_ok(gpio_add_callback(GPIOA_DEV, &cb1));
	zassert_ok(gpio_add_callback(GPIOA_DEV, &cb2));
	zassert_ok(gpio_remove_callback(GPIOA_DEV, &cb1));
	zassert_equal(gpio_remove_callback(GPIOA_DEV, &cb1), -EINVAL);
	zassert_ok(gpio_remove_callback(GPIOA_DEV, &cb2));
}

/** @brief test gpio int mode matrix. */
ZTEST_F(gpio_n32h7, test_gpio_int_mode_matrix)
{
	ARG_UNUSED(fixture);
	static const struct {
		gpio_flags_t trig;
		bool rt;
		bool ft;
	} cases[] = {
		{ GPIO_INT_EDGE_RISING, true, false },
		{ GPIO_INT_EDGE_FALLING, false, true },
		{ GPIO_INT_EDGE_BOTH, true, true },
	};

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	for (size_t i = 0U; i < ARRAY_SIZE(cases); i++) {
		gpio_flags_t trig = cases[i].trig;

		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, trig));
		zassert_equal((EXTI->RT_CFG[0] & BIT(2)) != 0U, cases[i].rt);
		zassert_equal((EXTI->FT_CFG[0] & BIT(2)) != 0U, cases[i].ft);
		zassert_true((*n32h7_exti_imask(0) & BIT(2)) != 0U);
		zassert_true((*n32h7_exti_emask(0) & BIT(2)) == 0U);

		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
							trig | GPIO_INT_WAKEUP));
		zassert_true((*n32h7_exti_emask(0) & BIT(2)) != 0U);
		zassert_true((*n32h7_exti_imask(0) & BIT(2)) != 0U);
		zassert_equal((EXTI->RT_CFG[0] & BIT(2)) != 0U, cases[i].rt);
		zassert_equal((EXTI->FT_CFG[0] & BIT(2)) != 0U, cases[i].ft);

		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
							GPIO_INT_MODE_DISABLE_ONLY));
		zassert_true((*n32h7_exti_imask(0) & BIT(2)) == 0U);
		zassert_true((*n32h7_exti_emask(0) & BIT(2)) != 0U);
		zassert_equal((EXTI->RT_CFG[0] & BIT(2)) != 0U, cases[i].rt);
		zassert_equal((EXTI->FT_CFG[0] & BIT(2)) != 0U, cases[i].ft);

		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
							GPIO_INT_MODE_ENABLE_ONLY));
		zassert_true((*n32h7_exti_imask(0) & BIT(2)) != 0U);
		zassert_true((*n32h7_exti_emask(0) & BIT(2)) != 0U);

		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
							GPIO_INT_DISABLE));
		zassert_true((*n32h7_exti_imask(0) & BIT(2)) == 0U);
		zassert_true((*n32h7_exti_emask(0) & BIT(2)) == 0U);
		zassert_true((EXTI->RT_CFG[0] & BIT(2)) == 0U);
		zassert_true((EXTI->FT_CFG[0] & BIT(2)) == 0U);
	}
}

/** @brief test gpio t13 t14 t15 t16 interrupt modes. */
ZTEST_F(gpio_n32h7, test_gpio_t13_t14_t15_t16_interrupt_modes)
{
	ARG_UNUSED(fixture);
	bool en;
	uint32_t rt_before, ft_before, im_before, em_before;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_false(en);
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_ENABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);
	zassert_ok(n32_exti_sw_interrupt(2));
	zassert_equal((EXTI->SWIE[0] & BIT(2)) != 0U, false);

	/* Unconfigured line ENABLE_ONLY is a no-op returning 0. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 3,
						GPIO_INT_MODE_ENABLE_ONLY));

	/* Wakeup maps to current-core EMASK; DISABLE_ONLY preserves it while
	 * ENABLE_ONLY only restores IMASK; DISABLED clears it.
	 */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_EDGE_RISING | GPIO_INT_WAKEUP));
	zassert_ok(n32_exti_get_event_mask(2, &en));
	zassert_true(en);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_MODE_DISABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_false(en);
	zassert_ok(n32_exti_get_event_mask(2, &en));
	zassert_true(en);
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_MODE_ENABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_ok(n32_exti_get_event_mask(2, &en));
	zassert_false(en);

	/* Level trigger is unsupported and must not change any register. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 4,
						GPIO_INT_EDGE_RISING));
	rt_before = EXTI->RT_CFG[0];
	ft_before = EXTI->FT_CFG[0];
	im_before = *n32h7_exti_imask(0);
	em_before = *n32h7_exti_emask(0);
	zassert_equal(gpio_pin_interrupt_configure(GPIOA_DEV, 4,
			GPIO_INT_LEVEL_HIGH), -ENOTSUP);
	zassert_equal(gpio_pin_interrupt_configure(GPIOA_DEV, 4,
			GPIO_INT_LEVEL_LOW), -ENOTSUP);
	zassert_equal(EXTI->RT_CFG[0], rt_before);
	zassert_equal(EXTI->FT_CFG[0], ft_before);
	zassert_equal(*n32h7_exti_imask(0), im_before);
	zassert_equal(*n32h7_exti_emask(0), em_before);
	zassert_equal(raw_pin_interrupt_configure(GPIOA_DEV, 4,
			GPIO_INT_EDGE | GPIO_INT_TRIG_WAKE), -EINVAL);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 4, GPIO_INT_DISABLE));

	/* INPUT|OUTPUT is accepted and direction reports both. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 4,
				      GPIO_INPUT | GPIO_OUTPUT |
				      GPIO_OUTPUT_INIT_HIGH));
	zassert_true(gpio_pin_is_input(GPIOA_DEV, 4));
	zassert_true(gpio_pin_is_output(GPIOA_DEV, 4));
}


/** @brief test gpio t18 concurrent configure. */
ZTEST_F(gpio_n32h7, test_gpio_t18_concurrent_configure)
{
	k_tid_t t1 = k_thread_create(&fixture->cfg_t1_thread, cfg_t1_stack,
		K_THREAD_STACK_SIZEOF(cfg_t1_stack), cfg_thread_entry,
		(void *)0, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	k_tid_t t2 = k_thread_create(&fixture->cfg_t2_thread, cfg_t2_stack,
		K_THREAD_STACK_SIZEOF(cfg_t2_stack), cfg_thread_entry,
		(void *)1, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);

	zassert_ok(k_thread_join(t1, K_MSEC(10000)));
	zassert_ok(k_thread_join(t2, K_MSEC(10000)));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0, GPIO_OUTPUT));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_OUTPUT));
	zassert_equal((GPIOA->PMODE >> 0) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((GPIOA->PMODE >> 2) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
}

/** @brief test gpio t19 t20 pm and clock refs. */
ZTEST_F(gpio_n32h7, test_gpio_t19_t20_pm_and_clock_refs)
{
	ARG_UNUSED(fixture);
	gpio_port_value_t val;
	uintptr_t id = (uintptr_t)N32H7_CLOCK_GPIOA;
	volatile uint32_t *en_reg = (volatile uint32_t *)((uintptr_t)RCC + (id >> 6));
	uint32_t bit = (uint32_t)(id & 0x1FU);

	/* Unclaimed port API is rejected while runtime PM is enabled. */
	zassert_true(pm_device_runtime_is_enabled(GPIOD_DEV));
	zassert_equal(gpio_port_get_raw(GPIOD_DEV, &val), -EIO);
	zassert_ok(gpio_pin_configure(GPIOD_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_port_get_raw(GPIOD_DEV, &val));
	zassert_equal((val >> 0) & 1U, 1U);
	zassert_ok(gpio_pin_configure(GPIOD_DEV, 0, GPIO_DISCONNECTED));
	zassert_equal(gpio_port_get_raw(GPIOD_DEV, &val), -EIO);

	/* Runtime PM usage references stay balanced under repeated get/put. */
	for (int32_t i = 0; i < 1000; i++) {
		zassert_ok(pm_device_runtime_get(GPIOD_DEV));
		zassert_ok(pm_device_runtime_put(GPIOD_DEV));
	}

	zassert_ok(clock_control_on(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	for (int32_t i = 0; i < 300; i++) {
		zassert_ok(clock_control_on(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	}
	zassert_ok(clock_control_off(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	zassert_true((*en_reg & BIT(bit)) != 0U);
	for (int32_t i = 0; i < 300; i++) {
		zassert_ok(clock_control_off(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	}

	static const uint32_t permanent_ids[] = {
		N32H7_CLOCK_EXTI, N32H7_CLOCK_EXTI_LP, N32H7_CLOCK_AFIO,
		N32H7_CLOCK_AFIO_LP, N32H7_CLOCK_IWDG1, N32H7_CLOCK_IWDG2,
	};

	for (size_t i = 0; i < ARRAY_SIZE(permanent_ids); i++) {
		uintptr_t pid = (uintptr_t)permanent_ids[i];
		volatile uint32_t *reg = (volatile uint32_t *)((uintptr_t)RCC + (pid >> 6));
		uint32_t bit = (uint32_t)(pid & 0x1FU);
		uint32_t before = *reg & BIT(bit);

		zassert_ok(clock_control_off(RCC_DEV,
			(clock_control_subsys_t)permanent_ids[i]));
		zassert_equal(*reg & BIT(bit), before,
			      "permanent gate 0x%x cleared", permanent_ids[i]);
	}
}

/** @brief test exti t05 t06 t07 t13 t17 t18. */
ZTEST_F(gpio_n32h7, test_exti_t05_t06_t07_t13_t17_t18)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	struct n32_exti_line_config cfg_evt = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = false,
		.event_enable = true,
	};
	uint8_t src_port;
	bool en, ev;

	/* EXTI-T05: source codes for several ports, K8-15 rejected. */
	zassert_ok(n32_exti_gpio_configure(5U, 0U, &cfg));
	zassert_ok(n32_exti_gpio_get_source(5U, &src_port));
	zassert_equal(src_port, 0U);
	zassert_ok(n32_exti_disable_line(5U));
	zassert_ok(n32_exti_gpio_configure(7U, 10U, &cfg));
	zassert_ok(n32_exti_gpio_get_source(7U, &src_port));
	zassert_equal(src_port, 10U);
	zassert_ok(n32_exti_disable_line(7U));
	zassert_equal(n32_exti_gpio_configure(8U, 10U, &cfg), -EINVAL);

	/* EXTI-T06: non-GPIO configurable lines and reserved line. */
	static const uint16_t non_gpio[] = {16, 17, 19, 20, 49, 52, 66, 70, 86, 87, 88, 89};

	for (size_t i = 0; i < ARRAY_SIZE(non_gpio); i++) {
		uint16_t line = non_gpio[i];

		zassert_ok(n32_exti_configure_line(line, &cfg));
		zassert_ok(n32_exti_get_interrupt_mask(line, &en));
		zassert_true(en);
		zassert_ok(n32_exti_sw_interrupt(line));
		zassert_ok(n32_exti_disable_line(line));
		zassert_ok(n32_exti_get_interrupt_mask(line, &en));
		zassert_false(en);
	}
	zassert_equal(n32_exti_configure_line(26U, &cfg), -EINVAL);
	zassert_equal(n32_exti_configure_line(30U, &cfg), -EINVAL);
	zassert_equal(n32_exti_configure_line(50U, &cfg), -EINVAL);

	/* EXTI-T07: all 14 direct lines, DRC mask readback, invalid requests. */
	static const uint16_t direct[] = {24, 25, 51, 54, 55, 56, 76, 77, 78, 79, 80, 83, 84, 85};

	for (size_t i = 0; i < ARRAY_SIZE(direct); i++) {
		uint16_t line = direct[i];
		bool im, em;

		zassert_ok(n32_exti_drc_configure(line, false, true));
		zassert_ok(n32_exti_drc_get_mask(line, &im, &em));
		zassert_false(im);
		zassert_true(em);
		zassert_ok(n32_exti_drc_configure(line, false, false));
	}
	zassert_equal(n32_exti_drc_configure(51U, true, false), -ENOTSUP);
	zassert_equal(n32_exti_drc_configure(24U, true, false), 0);
	zassert_equal(n32_exti_drc_configure(90U, false, true), -EINVAL);
	zassert_equal(n32_exti_drc_configure(0U, false, true), -EINVAL);

	/* EXTI-T13: EMASK-only configuration does not enable IMASK. */
	zassert_ok(n32_exti_gpio_configure(6U, 0U, &cfg_evt));
	zassert_ok(n32_exti_get_interrupt_mask(6U, &en));
	zassert_ok(n32_exti_get_event_mask(6U, &ev));
	zassert_false(en);
	zassert_true(ev);
	zassert_ok(n32_exti_disable_line(6U));
	zassert_ok(n32_exti_get_event_mask(6U, &ev));
	zassert_false(ev);

	/* EXTI-T17/T18: per-line mask/reconfigure isolation. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 5, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 7, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 5, GPIO_INT_EDGE_FALLING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_EDGE_BOTH));
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) != 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(5)) != 0U);
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) != 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(7)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) != 0U);
	zassert_true((*n32h7_exti_imask(0) & BIT(5)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) == 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(5)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 5, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 7, GPIO_INT_DISABLE));
}

/** @brief test bus t01 16bit access. */
ZTEST_F(gpio_n32h7, test_bus_t01_16bit_access)
{
	ARG_UNUSED(fixture);
	uint16_t pid = sys_read16((mm_reg_t)(uintptr_t)&GPIOA->PID);
	uint16_t pod = sys_read16((mm_reg_t)(uintptr_t)&GPIOA->POD);
	uint16_t sr = sys_read16((mm_reg_t)(uintptr_t)&GPIOA->SR);
	gpio_port_value_t val;

	zassert_ok(gpio_pin_configure(GPIOK_DEV, 0, GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_port_set_masked_raw(GPIOK_DEV, 0xFF00U, 0xFF00U));
	zassert_ok(gpio_port_get_raw(GPIOK_DEV, &val));
	zassert_equal(val & 0xFF00U, 0U);
	/* 16-bit PBSC/PBC writes must affect only the addressed data bit. */
	zassert_ok(gpio_pin_configure(GPIOK_DEV, 1, GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	n32h7_gpioport_write_pbsc(GPIOK, BIT(0));
	zassert_true((n32h7_gpioport_read_pod(GPIOK) & BIT(0)) != 0U);
	n32h7_gpioport_write_pbc(GPIOK, BIT(0));
	zassert_true((n32h7_gpioport_read_pod(GPIOK) & BIT(0)) == 0U);
	zassert_equal(pid, (uint16_t)(GPIOA->PID & 0xFFFFU));
	zassert_equal(pod, (uint16_t)(GPIOA->POD & 0xFFFFU));
	zassert_equal(sr, (uint16_t)(GPIOA->SR & 0xFFFFU));
}

/** @brief test exti filter bypass and pm resume idempotent. */
ZTEST_F(gpio_n32h7, test_exti_filter_bypass_and_pm_resume_idempotent)
{
	ARG_UNUSED(fixture);
	if (DT_PROP_OR(DT_NODELABEL(exti), nsing_exti_filter_bypass, 0)) {
		zassert_true((AFIO->RMP_CFG & BIT(30)) != 0U);
	}
	zassert_true(device_is_ready(EXTI_DEV));
	zassert_ok(n32_exti_drc_configure(24U, false, true));
	zassert_ok(n32_exti_drc_configure(24U, false, false));
}

/** @brief test exti info table. */
ZTEST_F(gpio_n32h7, test_exti_info_table)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_info info;
	int32_t configurable = 0, direct = 0, reserved = 0;

	for (uint16_t line = 0U; line < N32_EXTI_NUM_LINES; line++) {
		zassert_ok(n32_exti_get_line_info(line, &info));
		if (info.kind == N32_EXTI_LINE_CONFIGURABLE) {
			configurable++;
		} else if (info.kind == N32_EXTI_LINE_DIRECT) {
			direct++;
		} else {
			reserved++;
		}
	}
	zassert_equal(configurable, 46);
	zassert_equal(direct, 14);
	zassert_equal(reserved, 31);
}

/** @brief test exti all lines runtime. */
ZTEST_F(gpio_n32h7, test_exti_all_lines_runtime)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	uint32_t rt_before, ft_before, im_before, em_before;

	for (uint16_t line = 0U; line < N32_EXTI_NUM_LINES; line++) {
		struct n32_exti_line_info info;
		uint8_t bank, bit;

		zassert_ok(n32_exti_get_line_info(line, &info));
		if (info.kind == N32_EXTI_LINE_CONFIGURABLE) {
			if (line < N32_EXTI_NUM_GPIO_LINES) {
				const uint8_t ports[2] = {
					(uint8_t)(line % 10U),
					(uint8_t)((line + 5U) % 10U),
				};

				for (size_t s = 0U; s < ARRAY_SIZE(ports); s++) {
					const uint8_t src = ports[s];
					uint8_t got_port = 0xFFU;
					uint32_t word;
					uint8_t code;

					zassert_ok(n32_exti_gpio_configure(line, src,
									   &cfg));
					zassert_ok(n32_exti_gpio_get_source(line,
									    &got_port));
					zassert_equal(got_port, src);
					word = AFIO->EXTI_CFG[line / 4U];
					code = (uint8_t)((word >>
						((line % 4U) * 8U)) & 0xFFU);
					zassert_equal(code,
						(uint8_t)(line * 11U + src));
				}
			} else {
				zassert_ok(n32_exti_configure_line(line, &cfg));
			}
			bank = info.reg_bit / 32U;
			bit = info.reg_bit % 32U;
			zassert_true((EXTI->RT_CFG[bank] & BIT(bit)) != 0U);
			zassert_true((EXTI->FT_CFG[bank] & BIT(bit)) == 0U);
			zassert_true((*n32h7_exti_imask(bank) & BIT(bit)) != 0U);
			zassert_true((*n32h7_exti_emask(bank) & BIT(bit)) == 0U);
			zassert_ok(n32_exti_sw_interrupt(line));
			zassert_true((EXTI->SWIE[bank] & BIT(bit)) == 0U);
			zassert_ok(n32_exti_disable_line(line));
			zassert_true((*n32h7_exti_imask(bank) & BIT(bit)) == 0U);
			zassert_true((*n32h7_exti_emask(bank) & BIT(bit)) == 0U);
			zassert_true((EXTI->RT_CFG[bank] & BIT(bit)) == 0U);
			zassert_true((EXTI->FT_CFG[bank] & BIT(bit)) == 0U);
		} else if (info.kind == N32_EXTI_LINE_DIRECT) {
			bool im = false, em = false;

			zassert_ok(n32_exti_drc_configure(line, false, true));
			zassert_ok(n32_exti_drc_get_mask(line, &im, &em));
			zassert_false(im);
			zassert_true(em);
			zassert_ok(n32_exti_drc_configure(line, false, false));
			zassert_ok(n32_exti_drc_get_mask(line, &im, &em));
			zassert_false(im);
			zassert_false(em);
			if (info.nvic_connected == 0U) {
				zassert_equal(n32_exti_drc_configure(line, true, false),
					      -ENOTSUP);
			} else {
				zassert_ok(n32_exti_drc_configure(line, true, false));
				zassert_ok(n32_exti_drc_get_mask(line, &im, &em));
				zassert_true(im);
				zassert_ok(n32_exti_drc_configure(line, false, false));
			}
		}
	}

	/* Reserved lines reject all operations without touching registers. */
	rt_before = EXTI->RT_CFG[0];
	ft_before = EXTI->FT_CFG[0];
	im_before = *n32h7_exti_imask(0);
	em_before = *n32h7_exti_emask(0);
	for (uint16_t line = 0U; line < N32_EXTI_NUM_LINES; line++) {
		struct n32_exti_line_info info;

		zassert_ok(n32_exti_get_line_info(line, &info));
		if (info.kind == N32_EXTI_LINE_RESERVED) {
			zassert_equal(n32_exti_configure_line(line, &cfg), -EINVAL);
			zassert_equal(n32_exti_drc_configure(line, false, true), -EINVAL);
			zassert_equal(n32_exti_disable_line(line), -EINVAL);
			zassert_equal(n32_exti_sw_interrupt(line), -EINVAL);
		}
	}
	zassert_equal(EXTI->RT_CFG[0], rt_before);
	zassert_equal(EXTI->FT_CFG[0], ft_before);
	zassert_equal(*n32h7_exti_imask(0), im_before);
	zassert_equal(*n32h7_exti_emask(0), em_before);
}

/** @brief test PMODE/POTYPE/PUPD transitions leave no stale fields. */
ZTEST_F(gpio_n32h7, test_pmode_switch_register_states)
{
	ARG_UNUSED(fixture);
	const gpio_pin_t pin = 11U;
	const uint32_t shift = (uint32_t)pin * 2U;
	uint32_t pmode_before = GPIOA->PMODE;
	uint32_t potype_before = GPIOA->POTYPE;
	uint32_t pupd_before = GPIOA->PUPD;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, pin,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_equal((GPIOA->PMODE >> shift) & 0x3U,
		      N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((GPIOA->POTYPE >> pin) & 0x1U, 0U);
	zassert_equal((GPIOA->PUPD >> shift) & 0x3U, N32H7_GPIO_PULL_NONE);
	zassert_true((n32h7_gpioport_read_pod(GPIOA) & BIT(pin)) != 0U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, pin,
				      GPIO_OUTPUT | GPIO_OPEN_DRAIN));
	zassert_equal((GPIOA->PMODE >> shift) & 0x3U,
		      N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((GPIOA->POTYPE >> pin) & 0x1U, 1U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, pin, GPIO_OUTPUT));
	zassert_equal((GPIOA->PMODE >> shift) & 0x3U,
		      N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((GPIOA->POTYPE >> pin) & 0x1U, 0U);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, pin,
				      GPIO_INPUT | GPIO_PULL_UP));
	zassert_equal((GPIOA->PMODE >> shift) & 0x3U,
		      N32H7_GPIO_MODE_INPUT);
	zassert_equal((GPIOA->POTYPE >> pin) & 0x1U, 0U);
	zassert_equal((GPIOA->PUPD >> shift) & 0x3U, N32H7_GPIO_PULL_UP);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, pin,
				      GPIO_INPUT | GPIO_PULL_DOWN));
	zassert_equal((GPIOA->PUPD >> shift) & 0x3U, N32H7_GPIO_PULL_DOWN);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, pin, GPIO_DISCONNECTED));
	zassert_equal((GPIOA->PMODE >> shift) & 0x3U,
		      N32H7_GPIO_MODE_ANALOG);
	zassert_equal((GPIOA->POTYPE >> pin) & 0x1U, 0U);
	zassert_equal((GPIOA->PUPD >> shift) & 0x3U, N32H7_GPIO_PULL_NONE);

	/* Fields belonging to every other pin must be untouched. */
	zassert_equal(GPIOA->PMODE & ~(0x3U << shift),
		      pmode_before & ~(0x3U << shift));
	zassert_equal(GPIOA->POTYPE & ~BIT(pin),
		      potype_before & ~BIT(pin));
	zassert_equal(GPIOA->PUPD & ~(0x3U << shift),
		      pupd_before & ~(0x3U << shift));
}

/** @brief test exti trigger matrix and negative. */
ZTEST_F(gpio_n32h7, test_exti_trigger_matrix_and_negative)
{
	ARG_UNUSED(fixture);
	static const enum n32_exti_trigger triggers[] = {
		N32_EXTI_TRIG_RISING,
		N32_EXTI_TRIG_FALLING,
		N32_EXTI_TRIG_BOTH,
	};
	struct n32_exti_line_config cfg = {
		.interrupt_enable = true,
		.event_enable = false,
	};
	bool pending = false;
	uint8_t port = 0U;
	uint8_t tssel = 0U;
	struct n32_exti_line_info info;

	for (uint16_t line = 0U; line < N32_EXTI_NUM_LINES; line++) {
		zassert_ok(n32_exti_get_line_info(line, &info));
		if (info.kind != N32_EXTI_LINE_CONFIGURABLE) {
			continue;
		}
		for (size_t t = 0U; t < ARRAY_SIZE(triggers); t++) {
			uint8_t bank = info.reg_bit / 32U;
			uint8_t bit = info.reg_bit % 32U;
			bool expect_rt = (triggers[t] == N32_EXTI_TRIG_RISING) ||
					 (triggers[t] == N32_EXTI_TRIG_BOTH);
			bool expect_ft = (triggers[t] == N32_EXTI_TRIG_FALLING) ||
					 (triggers[t] == N32_EXTI_TRIG_BOTH);

			cfg.trigger = triggers[t];
			if (line < N32_EXTI_NUM_GPIO_LINES) {
				port = (uint8_t)(line % 10U);
				zassert_ok(n32_exti_gpio_configure(line, port, &cfg));
			} else {
				zassert_ok(n32_exti_configure_line(line, &cfg));
			}
			zassert_equal((EXTI->RT_CFG[bank] & BIT(bit)) != 0U, expect_rt);
			zassert_equal((EXTI->FT_CFG[bank] & BIT(bit)) != 0U, expect_ft);
			zassert_true((*n32h7_exti_imask(bank) & BIT(bit)) != 0U);
			zassert_ok(n32_exti_disable_line(line));
			zassert_true((EXTI->RT_CFG[bank] & BIT(bit)) == 0U);
			zassert_true((EXTI->FT_CFG[bank] & BIT(bit)) == 0U);
			zassert_true((*n32h7_exti_imask(bank) & BIT(bit)) == 0U);
		}
	}

	/* Negative/invalid-line API checks. */
	cfg.trigger = N32_EXTI_TRIG_RISING;
	zassert_equal(n32_exti_clear_pending(26U), -EINVAL);
	zassert_equal(n32_exti_clear_pending(24U), -EINVAL);
	zassert_equal(n32_exti_clear_pending(N32_EXTI_NUM_LINES), -EINVAL);
	zassert_equal(n32_exti_is_pending(26U, &pending), -EINVAL);
	zassert_equal(n32_exti_is_pending(24U, &pending), -EINVAL);
	zassert_equal(n32_exti_is_pending(2U, NULL), -EINVAL);
	zassert_equal(n32_exti_is_pending(N32_EXTI_NUM_LINES, &pending), -EINVAL);
	zassert_equal(n32_exti_gpio_get_source(N32_EXTI_NUM_GPIO_LINES, &port),
		      -EINVAL);
	zassert_equal(n32_exti_gpio_get_source(2U, NULL), -EINVAL);
	zassert_equal(n32_exti_tssel_select(16U), -EINVAL);
	zassert_equal(n32_exti_tssel_get(NULL), -EINVAL);
	zassert_ok(n32_exti_tssel_get(&tssel));
	zassert_equal(n32_exti_get_line_info(N32_EXTI_NUM_LINES, &info), -EINVAL);
	zassert_equal(n32_exti_get_line_info(2U, NULL), -EINVAL);
	zassert_equal(n32_exti_configure_line(N32_EXTI_NUM_LINES, &cfg), -EINVAL);
	zassert_equal(n32_exti_configure_line(2U, NULL), -EINVAL);
	zassert_equal(n32_exti_gpio_configure(N32_EXTI_NUM_GPIO_LINES, 0U, &cfg),
		      -EINVAL);
	zassert_equal(n32_exti_gpio_configure(2U, 11U, &cfg), -EINVAL);
	zassert_equal(n32_exti_gpio_configure(8U, 10U, &cfg), -EINVAL);
}

/* --------------------------------------------------------------------------
 * Additional L2 coverage for the N32H7 GPIO/EXTI register tests.
 * --------------------------------------------------------------------------
 */

/** @brief test gpio t04 t05 port data and initial value. */
ZTEST_F(gpio_n32h7, test_gpio_t04_t05_port_data_and_initial_value)
{
	ARG_UNUSED(fixture);
	gpio_port_value_t val;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));

	/* Masked write must leave bits outside the mask unchanged. */
	zassert_ok(gpio_port_set_masked_raw(GPIOA_DEV, BIT(0), BIT(0)));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & (BIT(0) | BIT(1)), BIT(0));
	zassert_ok(gpio_port_set_bits_raw(GPIOA_DEV, BIT(1)));
	zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(0)));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & (BIT(0) | BIT(1)), BIT(1));
	zassert_ok(gpio_port_toggle_bits(GPIOA_DEV, BIT(0) | BIT(1)));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & (BIT(0) | BIT(1)), BIT(0));

	/* PBSC/PBC single-bit writes are the Q-D1 DS4 initial-value path. */
	n32h7_gpioport_write_pbsc(GPIOA, BIT(0));
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) & BIT(0)) != 0U, true);
	n32h7_gpioport_write_pbc(GPIOA, BIT(0));
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) & BIT(0)) != 0U, false);

	/* Configured output initial value is observable before PMODE changes. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_equal((GPIOA->PMODE >> 4) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) & BIT(2)) != 0U, true);
	/* Output without INIT does not rewrite POD. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_OUTPUT));
	zassert_equal((n32h7_gpioport_read_pod(GPIOA) & BIT(2)) != 0U, true);
}

/** @brief test gpio t07 t08 get config and reserved pupd. */
ZTEST_F(gpio_n32h7, test_gpio_t07_t08_get_config_and_reserved_pupd)
{
	ARG_UNUSED(fixture);
	gpio_flags_t flags;
	gpio_port_pins_t in, out;
	uint32_t saved_pupd;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 0, &flags));
	zassert_equal(flags, GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH);
	zassert_true(gpio_pin_is_output(GPIOA_DEV, 0));
	zassert_false(gpio_pin_is_input(GPIOA_DEV, 0));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_UP));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 1, &flags));
	zassert_equal(flags, GPIO_INPUT | GPIO_PULL_UP);
	zassert_true(gpio_pin_is_input(GPIOA_DEV, 1));
	zassert_false(gpio_pin_is_output(GPIOA_DEV, 1));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_DISCONNECTED));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 2, &flags));
	zassert_equal(flags, GPIO_DISCONNECTED);
	zassert_false(gpio_pin_is_input(GPIOA_DEV, 2));
	zassert_false(gpio_pin_is_output(GPIOA_DEV, 2));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 3,
				      GPIO_INPUT | GPIO_OUTPUT |
				      GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 3, &flags));
	zassert_true((flags & (GPIO_INPUT | GPIO_OUTPUT)) ==
		     (GPIO_INPUT | GPIO_OUTPUT));
	zassert_ok(gpio_port_get_direction(GPIOA_DEV,
					   BIT(0) | BIT(1) | BIT(2) | BIT(3),
					   &in, &out));
	zassert_equal(in & (BIT(0) | BIT(1) | BIT(2) | BIT(3)),
		      BIT(1) | BIT(3));
	zassert_equal(out & (BIT(0) | BIT(1) | BIT(2) | BIT(3)),
		      BIT(0) | BIT(3));

	/* PUPD=11 is reserved and must be reported as -EIO. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT));
	saved_pupd = GPIOA->PUPD;
	GPIOA->PUPD = (saved_pupd & ~(0x3U << 2)) | (0x3U << 2);
	zassert_equal(gpio_pin_get_config(GPIOA_DEV, 1, &flags), -EIO);
	GPIOA->PUPD = saved_pupd;
}

/** @brief test exti t01 t02 t03 t04 t17 line ops. */
ZTEST_F(gpio_n32h7, test_exti_t01_t02_t03_t04_t17_line_ops)
{
	ARG_UNUSED(fixture);
	uint32_t rt, ft, im, em, afio;
	bool en, ev;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(GPIOB_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	zassert_equal((AFIO->EXTI_CFG[0] >> 16) & 0xFFU, 0x16U);
	zassert_true((*n32h7_exti_imask(0) & BIT(2)) != 0U);
	zassert_ok(n32_exti_sw_interrupt(2));
	zassert_equal((EXTI->SWIE[0] & BIT(2)) != 0U, false);

	rt = EXTI->RT_CFG[0];
	ft = EXTI->FT_CFG[0];
	im = *n32h7_exti_imask(0);
	em = *n32h7_exti_emask(0);
	afio = AFIO->EXTI_CFG[0];
	zassert_equal(gpio_pin_interrupt_configure(GPIOB_DEV, 2,
			GPIO_INT_EDGE_RISING), -EBUSY);
	zassert_equal(EXTI->RT_CFG[0], rt);
	zassert_equal(EXTI->FT_CFG[0], ft);
	zassert_equal(*n32h7_exti_imask(0), im);
	zassert_equal(*n32h7_exti_emask(0), em);
	zassert_equal(AFIO->EXTI_CFG[0], afio);

	/* DISABLE_ONLY keeps trigger/source/EMASK; ENABLE_ONLY restores IMASK. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_false(en);
	zassert_equal(EXTI->RT_CFG[0], rt);
	zassert_equal(AFIO->EXTI_CFG[0], afio);
	zassert_ok(n32_exti_get_event_mask(2, &ev));
	zassert_equal(ev, false);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_ENABLE_ONLY));
	zassert_ok(n32_exti_get_interrupt_mask(2, &en));
	zassert_true(en);

	/* Full DISABLED clears shared trigger only when no peer owner. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_true((EXTI->RT_CFG[0] & BIT(2)) == 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(2)) == 0U);
	zassert_true((*n32h7_exti_imask(0) & BIT(2)) == 0U);
	zassert_true((*n32h7_exti_emask(0) & BIT(2)) == 0U);
	zassert_equal((AFIO->EXTI_CFG[0] >> 16) & 0xFFU, 0x16U);

	/* Reconfigure and two-line isolation. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 5, GPIO_INPUT));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 6, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 5, GPIO_INT_EDGE_FALLING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 6, GPIO_INT_EDGE_BOTH));
	zassert_true((*n32h7_exti_imask(0) & (BIT(2) | BIT(5) | BIT(6))) ==
		     (BIT(2) | BIT(5) | BIT(6)));
	zassert_true((EXTI->RT_CFG[0] & (BIT(2) | BIT(5) | BIT(6))) ==
		     (BIT(2) | BIT(6)));
	zassert_true((EXTI->FT_CFG[0] & (BIT(5) | BIT(6))) == (BIT(5) | BIT(6)));
	zassert_ok(n32_exti_sw_interrupt(5));
	zassert_ok(n32_exti_sw_interrupt(6));
	zassert_equal((EXTI->SWIE[0] & (BIT(5) | BIT(6))) != 0U, false);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 5,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_true((*n32h7_exti_imask(0) & BIT(5)) == 0U);
	zassert_true((*n32h7_exti_imask(0) & BIT(2)) != 0U);
	zassert_true((*n32h7_exti_imask(0) & BIT(6)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 5, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 6, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
}

/** @brief test exti t05 t06 t07 sources and drc. */
ZTEST_F(gpio_n32h7, test_exti_t05_t06_t07_sources_and_drc)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	uint8_t port;
	uint32_t afio_before;
	bool im, em;
	static const uint16_t non_gpio[] = {
		16, 17, 19, 20, 49, 52, 66, 70, 81, 82, 86, 87, 88, 89,
	};
	static const uint16_t direct[] = {
		24, 25, 51, 54, 55, 56, 76, 77, 78, 79, 80, 83, 84, 85,
	};

	/* Port encodings: line*11+port. */
	zassert_ok(n32_exti_gpio_configure(2U, 1U, &cfg));
	zassert_ok(n32_exti_gpio_get_source(2U, &port));
	zassert_equal(port, 1U);
	zassert_equal((AFIO->EXTI_CFG[0] >> 16) & 0xFFU, 0x17U);
	zassert_ok(n32_exti_disable_line(2U));
	zassert_ok(n32_exti_gpio_configure(7U, 10U, &cfg));
	zassert_ok(n32_exti_gpio_get_source(7U, &port));
	zassert_equal(port, 10U);
	zassert_equal((AFIO->EXTI_CFG[1] >> 24) & 0xFFU, 0x57U);
	zassert_ok(n32_exti_disable_line(7U));
	zassert_ok(n32_exti_gpio_configure(15U, 9U, &cfg));
	zassert_ok(n32_exti_gpio_get_source(15U, &port));
	zassert_equal(port, 9U);
	zassert_equal((AFIO->EXTI_CFG[3] >> 24) & 0xFFU, 0xAEU);
	zassert_ok(n32_exti_disable_line(15U));
	for (uint16_t line = 8U; line < 16U; line++) {
		zassert_equal(n32_exti_gpio_configure(line, 10U, &cfg), -EINVAL);
	}

	afio_before = AFIO->EXTI_CFG[0];
	for (size_t i = 0; i < ARRAY_SIZE(non_gpio); i++) {
		uint16_t line = non_gpio[i];
		bool pending = false;
		struct n32_exti_line_info info;
		uint8_t bank, bit;

		zassert_ok(n32_exti_get_line_info(line, &info));
		bank = info.reg_bit / 32U;
		bit = info.reg_bit % 32U;
		zassert_ok(n32_exti_configure_line(line, &cfg));
		zassert_ok(n32_exti_get_interrupt_mask(line, &im));
		zassert_true(im);
		zassert_ok(n32_exti_get_event_mask(line, &em));
		zassert_false(em);
		zassert_true((EXTI->RT_CFG[bank] & BIT(bit)) != 0U);
		zassert_true((EXTI->FT_CFG[bank] & BIT(bit)) == 0U);
		zassert_ok(n32_exti_is_pending(line, &pending));
		zassert_false(pending);
		zassert_ok(n32_exti_sw_interrupt(line));
		zassert_false((EXTI->SWIE[bank] & BIT(bit)) != 0U);
		zassert_ok(n32_exti_disable_line(line));
		zassert_ok(n32_exti_get_interrupt_mask(line, &im));
		zassert_false(im);
		zassert_equal(AFIO->EXTI_CFG[0], afio_before);
	}
	zassert_equal(n32_exti_configure_line(26U, &cfg), -EINVAL);
	zassert_equal(n32_exti_configure_line(50U, &cfg), -EINVAL);
	zassert_equal(n32_exti_configure_line(90U, &cfg), -EINVAL);

	/* Direct lines: per-core DRC masks only, no PEND/SWIE/RT/FT changes. */
	{
		uint32_t rt_before = EXTI->RT_CFG[0];
		uint32_t ft_before = EXTI->FT_CFG[0];
		uint32_t swie_before = EXTI->SWIE[0];

		for (size_t i = 0; i < ARRAY_SIZE(direct); i++) {
			uint16_t line = direct[i];

			zassert_ok(n32_exti_drc_configure(line, false, true));
			zassert_ok(n32_exti_drc_get_mask(line, &im, &em));
			zassert_false(im);
			zassert_true(em);
			zassert_ok(n32_exti_drc_configure(line, false, false));
		}
		zassert_equal(EXTI->RT_CFG[0], rt_before);
		zassert_equal(EXTI->FT_CFG[0], ft_before);
		zassert_equal(EXTI->SWIE[0], swie_before);
	}
	zassert_equal(n32_exti_drc_configure(51U, true, false), -ENOTSUP);
	zassert_equal(n32_exti_drc_configure(54U, true, false), -ENOTSUP);
	zassert_equal(n32_exti_drc_configure(76U, true, false), -ENOTSUP);
	zassert_equal(n32_exti_drc_configure(90U, false, true), -EINVAL);
	zassert_equal(n32_exti_drc_configure(0U, false, true), -EINVAL);
}

/** @brief test exti t08 t11 t13 t15 tssel filter event. */
ZTEST_F(gpio_n32h7, test_exti_t08_t11_t13_t15_tssel_filter_event)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config evt = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = false,
		.event_enable = true,
	};
	uint8_t line = 0U;
	uint32_t tssel_before;
	uint32_t rmp_before;
	bool en, ev, pending;

	/* TSSEL preserves reserved bits and selects the RTC line. */
	zassert_ok(n32_exti_tssel_select(0U));
	tssel_before = EXTI->TSSEL;
	zassert_equal(tssel_before & 0xFFFU, 0x3U);
	zassert_ok(n32_exti_tssel_select(7U));
	zassert_equal(EXTI->TSSEL & 0xFFFU, 0x703U);
	zassert_equal(EXTI->TSSEL & ~(0xFU << 8),
		      tssel_before & ~(0xFU << 8));
	zassert_ok(n32_exti_tssel_get(&line));
	zassert_equal(line, 7U);
	zassert_ok(n32_exti_tssel_select(0U));

	/* Normal configure paths never touch TSSEL. */
	tssel_before = EXTI->TSSEL;
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_EDGE_RISING));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_equal(EXTI->TSSEL, tssel_before);

	/* Event-only (EMASK) configuration does not enable IMASK or set PEND. */
	zassert_ok(n32_exti_configure_line(16U, &evt));
	zassert_ok(n32_exti_get_interrupt_mask(16U, &en));
	zassert_ok(n32_exti_get_event_mask(16U, &ev));
	zassert_false(en);
	zassert_true(ev);
	zassert_ok(n32_exti_is_pending(16U, &pending));
	zassert_false(pending);
	zassert_ok(n32_exti_disable_line(16U));

	/* Filter bypass property only controls RMP_CFG bit30; bit0-2 preserved. */
	rmp_before = AFIO->RMP_CFG;
	if (DT_PROP_OR(DT_NODELABEL(exti), nsing_exti_filter_bypass, 0)) {
		zassert_true((AFIO->RMP_CFG & BIT(30)) != 0U);
	} else {
		zassert_true((AFIO->RMP_CFG & BIT(30)) == 0U);
	}
	zassert_equal(AFIO->RMP_CFG & 0x7U, rmp_before & 0x7U);
}

/** @brief test pm t01 t03 save restore and lpen. */
ZTEST_F(gpio_n32h7, test_pm_t01_t03_save_restore_and_lpen)
{
	ARG_UNUSED(fixture);
	struct n32h7_gpio_pm_ctx ctx;
	uint32_t pmode, potype, pupd, afl, afh, ds;
	uint16_t sr, pod;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_UP));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 6,
				      GPIO_INPUT | GPIO_PULL_DOWN));

	pmode = GPIOA->PMODE;
	potype = GPIOA->POTYPE;
	pupd = GPIOA->PUPD;
	afl = GPIOA->AFL;
	afh = GPIOA->AFH;
	ds = GPIOA->DS;
	sr = n32h7_gpioport_read_sr(GPIOA);
	pod = n32h7_gpioport_read_pod(GPIOA);
	zassert_ok(n32h7_gpioport_save(GPIOA, &ctx));
	zassert_true(ctx.valid);
	zassert_equal(ctx.pmode, pmode);
	zassert_equal(ctx.potype, potype);
	zassert_equal(ctx.pupd, pupd);
	zassert_equal(ctx.afl, afl);
	zassert_equal(ctx.afh, afh);
	zassert_equal(ctx.ds, ds);
	zassert_equal(ctx.sr, sr);
	zassert_equal(ctx.pod, pod);
	zassert_true((ctx.saved_pins & BIT(0)) != 0U);

	/* Mutate all restore classes, then verify owner-aware restore. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_DOWN));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 6, GPIO_OUTPUT | GPIO_PULL_UP));
	zassert_ok(n32h7_gpioport_restore(GPIOA, &ctx));
	zassert_equal(GPIOA->PMODE, pmode);
	zassert_equal(GPIOA->POTYPE, potype);
	zassert_equal(GPIOA->PUPD, pupd);
	zassert_equal(GPIOA->AFL, afl);
	zassert_equal(GPIOA->AFH, afh);
	zassert_equal(GPIOA->DS, ds);
	zassert_equal(n32h7_gpioport_read_sr(GPIOA), sr);
	zassert_equal(n32h7_gpioport_read_pod(GPIOA) & BIT(0), BIT(0));

	/* PM-T03: EN and LPEN bits are both claimed for a configured pin. */
	{
		uintptr_t en_id = (uintptr_t)N32H7_CLOCK_GPIOA;
		uintptr_t lp_id = (uintptr_t)N32H7_CLOCK_GPIOA_LP;
		volatile uint32_t *en_reg =
			(volatile uint32_t *)((uintptr_t)RCC + (en_id >> 6));
		volatile uint32_t *lp_reg =
			(volatile uint32_t *)((uintptr_t)RCC + (lp_id >> 6));

		zassert_true((*en_reg & BIT(en_id & 0x1FU)) != 0U);
		zassert_true((*lp_reg & BIT(lp_id & 0x1FU)) != 0U);
	}
}

K_THREAD_STACK_DEFINE(clk_t1_stack, 1024);
K_THREAD_STACK_DEFINE(clk_t2_stack, 1024);

static void clk_gate_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	const uintptr_t id = (uintptr_t)p1;

	for (int32_t i = 0; i < 1000; i++) {
		zassert_ok(clock_control_on(RCC_DEV,
			(clock_control_subsys_t)id));
		zassert_ok(clock_control_off(RCC_DEV,
			(clock_control_subsys_t)id));
	}
}

/** @brief test clk t04 t05 boot and concurrent gates. */
ZTEST_F(gpio_n32h7, test_clk_t04_t05_boot_and_concurrent_gates)
{
	ARG_UNUSED(fixture);
	static struct k_thread t1, t2;
	uintptr_t en_id = (uintptr_t)N32H7_CLOCK_GPIOA;
	uintptr_t afio_id = (uintptr_t)N32H7_CLOCK_AFIO;
	uintptr_t afio_lp_id = (uintptr_t)N32H7_CLOCK_AFIO_LP;
	uintptr_t exti_id = (uintptr_t)N32H7_CLOCK_EXTI;
	uintptr_t exti_lp_id = (uintptr_t)N32H7_CLOCK_EXTI_LP;
	volatile uint32_t *en_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (en_id >> 6));
	volatile uint32_t *afio_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (afio_id >> 6));
	volatile uint32_t *afio_lp_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (afio_lp_id >> 6));
	volatile uint32_t *exti_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (exti_id >> 6));
	volatile uint32_t *exti_lp_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (exti_lp_id >> 6));

	BUILD_ASSERT(CONFIG_CLOCK_CONTROL_INIT_PRIORITY == 30);
	BUILD_ASSERT(CONFIG_N32H7_GPIO_AFIO_INIT_PRIORITY == 31);
	BUILD_ASSERT(CONFIG_GPIO_INIT_PRIORITY == 40);
	BUILD_ASSERT(CONFIG_APPLICATION_INIT_PRIORITY == 90);
	BUILD_ASSERT(CONFIG_CLOCK_CONTROL_INIT_PRIORITY <
		     CONFIG_N32H7_GPIO_AFIO_INIT_PRIORITY);
	BUILD_ASSERT(CONFIG_N32H7_GPIO_AFIO_INIT_PRIORITY <
		     CONFIG_GPIO_INIT_PRIORITY);
	BUILD_ASSERT(CONFIG_GPIO_INIT_PRIORITY <
		     CONFIG_APPLICATION_INIT_PRIORITY);

	BUILD_ASSERT(IS_ENABLED(CONFIG_N32H7_DUALCORE) ||
		     (!IS_ENABLED(CONFIG_N32H7_LOCK) &&
		      !IS_ENABLED(CONFIG_N32H7_DCMU_LOCK) &&
		      !IS_ENABLED(CONFIG_MBOX_N32H7_DCMU)));
	zassert_true(device_is_ready(GPIOA_DEV));
	zassert_true(device_is_ready(EXTI_DEV));
	/* Permanent AFIO/EXTI gates are on before the first consumer runs. */
	zassert_true((*afio_reg & BIT(afio_id & 0x1FU)) != 0U);
	zassert_true((*afio_lp_reg & BIT(afio_lp_id & 0x1FU)) != 0U);
	zassert_true((*exti_reg & BIT(exti_id & 0x1FU)) != 0U);
	zassert_true((*exti_lp_reg & BIT(exti_lp_id & 0x1FU)) != 0U);

	/* Hold a runtime PM reference so the gate is shared while other
	 * callers toggle clock_control on/off.
	 */
	zassert_ok(pm_device_runtime_get(GPIOA_DEV));
	zassert_true((*en_reg & BIT(en_id & 0x1FU)) != 0U);

	zassert_ok(clock_control_on(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	k_tid_t tid1 = k_thread_create(&t1, clk_t1_stack,
		K_THREAD_STACK_SIZEOF(clk_t1_stack), clk_gate_thread,
		(void *)(uintptr_t)N32H7_CLOCK_GPIOA, NULL, NULL,
		K_PRIO_PREEMPT(6), 0, K_NO_WAIT);
	k_tid_t tid2 = k_thread_create(&t2, clk_t2_stack,
		K_THREAD_STACK_SIZEOF(clk_t2_stack), clk_gate_thread,
		(void *)(uintptr_t)N32H7_CLOCK_GPIOB, NULL, NULL,
		K_PRIO_PREEMPT(6), 0, K_NO_WAIT);

	zassert_ok(k_thread_join(tid1, K_MSEC(30000)));
	zassert_ok(k_thread_join(tid2, K_MSEC(30000)));
	zassert_ok(clock_control_off(RCC_DEV,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	zassert_true((*en_reg & BIT(en_id & 0x1FU)) != 0U);
	zassert_ok(pm_device_runtime_put(GPIOA_DEV));
}

/** @brief test pm t05 exti resume idempotent. */
ZTEST_F(gpio_n32h7, test_pm_t05_exti_resume_idempotent)
{
	ARG_UNUSED(fixture);
	uint32_t rt, ft, im, em;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	rt = EXTI->RT_CFG[0];
	ft = EXTI->FT_CFG[0];
	im = *n32h7_exti_imask(0);
	em = *n32h7_exti_emask(0);

	zassert_ok(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_SUSPEND));
	/* Perturb the saved line fields; RESUME must restore this core's line. */
	EXTI->RT_CFG[0] &= ~BIT(2);
	EXTI->FT_CFG[0] |= BIT(2);
	*n32h7_exti_imask(0) &= ~BIT(2);
	*n32h7_exti_emask(0) |= BIT(2);
	zassert_ok(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_RESUME));
	zassert_equal(EXTI->RT_CFG[0] & BIT(2), rt & BIT(2));
	zassert_equal(EXTI->FT_CFG[0] & BIT(2), ft & BIT(2));
	zassert_equal(*n32h7_exti_imask(0) & BIT(2), im & BIT(2));
	zassert_equal(*n32h7_exti_emask(0) & BIT(2), em & BIT(2));
	zassert_equal(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_RESUME),
		      -EALREADY);
	zassert_equal(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_TURN_ON),
		      -ENOTSUP);
	zassert_ok(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_SUSPEND));
	zassert_ok(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_RESUME));
	zassert_equal(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_RESUME),
		      -EALREADY);
	zassert_true(device_is_ready(EXTI_DEV));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
}

/** @brief test pm t02 exti t16 stop register retention. */
ZTEST_F(gpio_n32h7, test_pm_t02_exti_t16_stop_register_retention)
{
	ARG_UNUSED(fixture);
	pinctrl_soc_pin_t p;
	uint32_t gpio_regs[6];
	uint32_t rt, ft, im, em, anaen, hsmode, vref, dsn, dsp, rmp;
	uint32_t scr;
	uint32_t pm;

	/* Configure representative GPIO/EXTI/AFIO state before STOP entry. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_INPUT | GPIO_PULL_UP));
	p.pinmux = N32H7_PINMUX_NO_AF('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE);
	p.drive_ua = 0U;
	p.flags = N32H7_PIN_F_ANALOG_CH;
	p.slew = N32H7_SLEW_KEEP;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	p.pinmux = N32H7_PINMUX_NO_AF('D', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE);
	p.flags = N32H7_PIN_F_HS_MODE;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING |
						GPIO_INT_WAKEUP));

	gpio_regs[0] = GPIOA->PMODE;
	gpio_regs[1] = GPIOA->POTYPE;
	gpio_regs[2] = GPIOA->PUPD;
	gpio_regs[3] = GPIOA->DS;
	gpio_regs[4] = GPIOA->AFL;
	gpio_regs[5] = GPIOA->AFH;
	rt = EXTI->RT_CFG[0];
	ft = EXTI->FT_CFG[0];
	im = *n32h7_exti_imask(0);
	em = *n32h7_exti_emask(0);
	anaen = AFIO->ANAEN_CFG0;
	hsmode = AFIO->HSMODE_CFG[1];
	vref = AFIO->HSMODE_VREF_EN[0];
	dsn = AFIO->HS_DSN_CFG[0];
	dsp = AFIO->HS_DSP_CFG[0];
	rmp = AFIO->RMP_CFG;

	/* Q11/EXTI-T16 smoke: execute the STOP0/STOP2 entry sequence with a
	 * pending EXTI vector so WFI returns; full wake latency/pulse checks
	 * remain board experiments.  Registers must retain their state.
	 */
	RCC->AHB5EN2 |= RCC_AHB5EN2_PWREN;
	if (IS_ENABLED(CONFIG_SOC_N32H787_CM4)) {
		PWR->M4CTRL1 &= ~PWR_M4CTRL1_PDS;
		PWR->M4CTRL2 &= ~PWR_M4CTRL2_STOP2EN;
	} else {
		PWR->M7CTRL1 &= ~PWR_M7CTRL1_PDS;
		PWR->M7CTRL2 &= ~PWR_M7CTRL2_STOP2EN;
	}
	/* Use EXTI line 2 (PA2, wakeup enabled above) as the STOP wake source.
	 * A pending NVIC IRQ alone does not wake the CPU from STOP2.
	 */
	NVIC_EnableIRQ(7);
	pm = __get_PRIMASK();
	__disable_irq();
	zassert_ok(n32_exti_sw_interrupt(2));
	scr = SCB->SCR;
	SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
	__WFI();
	SCB->SCR = scr;
	__set_PRIMASK(pm);
	zassert_ok(n32_exti_clear_pending(2));
	NVIC_ClearPendingIRQ(7);
	NVIC_DisableIRQ(7);

	if (IS_ENABLED(CONFIG_SOC_N32H787_CM4)) {
		PWR->M4CTRL1 &= ~PWR_M4CTRL1_PDS;
		PWR->M4CTRL2 |= PWR_M4CTRL2_STOP2EN;
	} else {
		PWR->M7CTRL1 &= ~PWR_M7CTRL1_PDS;
		PWR->M7CTRL2 |= PWR_M7CTRL2_STOP2EN;
	}
	NVIC_EnableIRQ(7);
	pm = __get_PRIMASK();
	__disable_irq();
	zassert_ok(n32_exti_sw_interrupt(2));
	SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
	__WFI();
	SCB->SCR = scr;
	__set_PRIMASK(pm);
	zassert_ok(n32_exti_clear_pending(2));
	NVIC_ClearPendingIRQ(7);
	NVIC_DisableIRQ(7);

	zassert_equal(GPIOA->PMODE, gpio_regs[0]);
	zassert_equal(GPIOA->POTYPE, gpio_regs[1]);
	zassert_equal(GPIOA->PUPD, gpio_regs[2]);
	zassert_equal(GPIOA->DS, gpio_regs[3]);
	zassert_equal(GPIOA->AFL, gpio_regs[4]);
	zassert_equal(GPIOA->AFH, gpio_regs[5]);
	zassert_equal(EXTI->RT_CFG[0], rt);
	zassert_equal(EXTI->FT_CFG[0], ft);
	zassert_equal(*n32h7_exti_imask(0), im);
	zassert_equal(*n32h7_exti_emask(0), em);
	zassert_equal(AFIO->ANAEN_CFG0, anaen);
	zassert_equal(AFIO->HSMODE_CFG[1], hsmode);
	zassert_equal(AFIO->HSMODE_VREF_EN[0], vref);
	zassert_equal(AFIO->HS_DSN_CFG[0], dsn);
	zassert_equal(AFIO->HS_DSP_CFG[0], dsp);
	zassert_equal(AFIO->RMP_CFG, rmp);
	if (IS_ENABLED(CONFIG_SOC_N32H787_CM4)) {
		zassert_true((RCC->AHB5EN2 & BIT(2)) != 0U);
	} else if (IS_ENABLED(CONFIG_N32H7_DUALCORE)) {
		zassert_true((RCC->AHB5EN2 & (BIT(2) | BIT(3))) != 0U);
		zassert_equal((RCC->AHB5EN2 & (BIT(2) | BIT(3))),
			      (BIT(2) | BIT(3)));
	} else {
		zassert_true((RCC->AHB5EN2 & BIT(3)) != 0U);
	}
	zassert_true((RCC->APB5EN2 & BIT(15)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
}

static void exti_cfg_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	const gpio_pin_t pin = (gpio_pin_t)(uintptr_t)p1;

	for (int32_t i = 0; i < 100; i++) {
		zassert_ok(gpio_pin_configure(GPIOA_DEV, pin, GPIO_INPUT));
		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin,
							GPIO_INT_EDGE_RISING));
		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin,
							GPIO_INT_MODE_DISABLE_ONLY));
		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin,
							GPIO_INT_MODE_ENABLE_ONLY));
		zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin,
							GPIO_INT_DISABLE));
	}
}

K_THREAD_STACK_DEFINE(exti_t1_stack, 1024);
K_THREAD_STACK_DEFINE(exti_t2_stack, 1024);

/** @brief test exti t19 concurrent lines. */
ZTEST_F(gpio_n32h7, test_exti_t19_concurrent_lines)
{
	ARG_UNUSED(fixture);
	static struct k_thread t1, t2;
	k_tid_t tid1 = k_thread_create(&t1, exti_t1_stack,
		K_THREAD_STACK_SIZEOF(exti_t1_stack), exti_cfg_thread,
		(void *)(uintptr_t)10U, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	k_tid_t tid2 = k_thread_create(&t2, exti_t2_stack,
		K_THREAD_STACK_SIZEOF(exti_t2_stack), exti_cfg_thread,
		(void *)(uintptr_t)11U, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);

	zassert_ok(k_thread_join(tid1, K_MSEC(5000)));
	zassert_ok(k_thread_join(tid2, K_MSEC(5000)));
}

/** @brief test gpio pm action. */
ZTEST_F(gpio_n32h7, test_gpio_pm_action)
{
	ARG_UNUSED(fixture);
	const uintptr_t id = (uintptr_t)N32H7_CLOCK_GPIOA;
	volatile uint32_t *en_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (id >> 6));
	const uint32_t bit = (uint32_t)(id & 0x1FU);
	uint32_t pmode, potype, pupd, ds, afl, afh;
	enum pm_device_state state;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_INPUT | GPIO_PULL_UP));
	pmode = GPIOA->PMODE;
	potype = GPIOA->POTYPE;
	pupd = GPIOA->PUPD;
	ds = GPIOA->DS;
	afl = GPIOA->AFL;
	afh = GPIOA->AFH;

	zassert_ok(pm_device_action_run(GPIOA_DEV, PM_DEVICE_ACTION_SUSPEND));
	zassert_ok(pm_device_state_get(GPIOA_DEV, &state));
	zassert_equal(state, PM_DEVICE_STATE_SUSPENDED);
	zassert_ok(pm_device_action_run(GPIOA_DEV, PM_DEVICE_ACTION_TURN_OFF));
	zassert_ok(pm_device_state_get(GPIOA_DEV, &state));
	zassert_equal(state, PM_DEVICE_STATE_OFF);
	zassert_ok(pm_device_action_run(GPIOA_DEV, PM_DEVICE_ACTION_TURN_ON));
	zassert_ok(pm_device_state_get(GPIOA_DEV, &state));
	zassert_equal(state, PM_DEVICE_STATE_SUSPENDED);
	zassert_ok(pm_device_action_run(GPIOA_DEV, PM_DEVICE_ACTION_RESUME));
	zassert_ok(pm_device_state_get(GPIOA_DEV, &state));
	zassert_equal(state, PM_DEVICE_STATE_ACTIVE);
	zassert_equal(pm_device_action_run(GPIOA_DEV, PM_DEVICE_ACTION_RESUME),
		      -EALREADY);
	zassert_equal(pm_device_action_run(GPIOA_DEV, PM_DEVICE_ACTION_TURN_OFF),
		      -ENOTSUP);
	zassert_true((*en_reg & BIT(bit)) != 0U);
	zassert_equal(GPIOA->PMODE, pmode);
	zassert_equal(GPIOA->POTYPE, potype);
	zassert_equal(GPIOA->PUPD, pupd);
	zassert_equal(GPIOA->DS, ds);
	zassert_equal(GPIOA->AFL, afl);
	zassert_equal(GPIOA->AFH, afh);
}

/** @brief test pm pend not restored. */
ZTEST_F(gpio_n32h7, test_pm_pend_not_restored)
{
	ARG_UNUSED(fixture);
	const uint32_t irq = DT_IRQ_BY_NAME(DT_NODELABEL(exti), exti2, irq);
	bool pending = false;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 2, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	irq_disable(irq);
	zassert_ok(n32_exti_clear_pending(2));
	zassert_ok(n32_exti_sw_interrupt(2));
	zassert_ok(n32_exti_is_pending(2, &pending));
	zassert_true(pending);

	zassert_ok(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_SUSPEND));
	zassert_ok(n32_exti_clear_pending(2));
	zassert_ok(pm_device_action_run(EXTI_DEV, PM_DEVICE_ACTION_RESUME));
	zassert_ok(n32_exti_is_pending(2, &pending));
	zassert_false(pending);
	irq_enable(irq);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
}

/** @brief test negative api errors. */
ZTEST_F(gpio_n32h7, test_negative_api_errors)
{
	ARG_UNUSED(fixture);
	gpio_port_value_t val;
	struct gpio_callback cb;

	/* Ensure the port has a claimed pin so port_guard passes. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0, GPIO_INPUT));

	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | GPIO_PULL_UP | GPIO_PULL_DOWN), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_INPUT | GPIO_SINGLE_ENDED), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_LINE_OPEN_DRAIN), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT_INIT_HIGH), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW |
			GPIO_OUTPUT_INIT_HIGH), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_PULL_UP), -ENOTSUP);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_SINGLE_ENDED), -ENOTSUP);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 0,
			GPIO_OUTPUT | GPIO_SINGLE_ENDED |
			GPIO_LINE_OPEN_DRAIN | BIT(31)), -ENOTSUP);
	zassert_equal(raw_pin_configure(GPIOK_DEV, 8, GPIO_INPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 16, GPIO_INPUT), -EINVAL);
	zassert_equal(raw_pin_configure(GPIOA_DEV, 255, GPIO_INPUT), -EINVAL);

	zassert_equal(gpio_port_get_raw(GPIOA_DEV, NULL), -EINVAL);
	zassert_equal(gpio_pin_get_config(GPIOA_DEV, 0, NULL), -EINVAL);
	{
		const struct gpio_driver_api *api =
			DEVICE_API_GET(gpio, GPIOA_DEV);

		zassert_not_null(api->manage_callback);
		zassert_equal(api->manage_callback(GPIOA_DEV, NULL, true),
			      -EINVAL);
		zassert_equal(api->manage_callback(GPIOA_DEV, NULL, false),
			      -EINVAL);
	}
	zassert_equal(gpio_pin_get_config(GPIOA_DEV, 16, &val), -EINVAL);
	zassert_equal(gpio_add_callback(GPIOA_DEV, NULL), -EINVAL);
	zassert_equal(gpio_remove_callback(GPIOA_DEV, NULL), -EINVAL);

	gpio_init_callback(&cb, test_gpio_cb, BIT(0));
	zassert_equal(raw_pin_interrupt_configure(GPIOA_DEV, 16,
			GPIO_INT_EDGE_RISING), -EINVAL);
	zassert_equal(raw_pin_interrupt_configure(GPIOK_DEV, 8,
			GPIO_INT_EDGE_RISING), -EINVAL);
	zassert_equal(raw_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_LEVEL_HIGH), -ENOTSUP);
	zassert_equal(raw_pin_interrupt_configure(GPIOA_DEV, 2,
			GPIO_INT_EDGE | 0), -EINVAL);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_MODE_ENABLE_ONLY));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	zassert_ok(gpio_pin_get_config(GPIOA_DEV, 0, &val));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
}

/** @brief test gpio int unconfigured modes. */
ZTEST_F(gpio_n32h7, test_gpio_int_unconfigured_modes)
{
	ARG_UNUSED(fixture);
	const gpio_pin_t pin = 11U;
	uint32_t rt_before, ft_before, im_before, em_before;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, pin, GPIO_INPUT));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin, GPIO_INT_DISABLE));
	rt_before = EXTI->RT_CFG[0];
	ft_before = EXTI->FT_CFG[0];
	im_before = *n32h7_exti_imask(0);
	em_before = *n32h7_exti_emask(0);

	/* Unconfigured line: disable/enable-only/disable must be no-ops. */
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin,
						GPIO_INT_MODE_DISABLE_ONLY));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin,
						GPIO_INT_MODE_ENABLE_ONLY));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, pin,
						GPIO_INT_MODE_DISABLED));
	zassert_equal(EXTI->RT_CFG[0], rt_before);
	zassert_equal(EXTI->FT_CFG[0], ft_before);
	zassert_equal(*n32h7_exti_imask(0), im_before);
	zassert_equal(*n32h7_exti_emask(0), em_before);
}
