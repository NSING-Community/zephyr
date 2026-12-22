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
#include <zephyr/drivers/mbox.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

#include <soc.h>
#include <zephyr/dt-bindings/memory-attr/memory-attr-arm.h>
#include <n32h7_lock.h>
#include <n32h7_lock_dcmu.h>
#include <n32h7_shared.h>
#include <n32h7_gpioport.h>
#include <n32h7_hal.h>
#include <n32h7_exti_bank.h>
static volatile uint32_t *test_sync(void)
{
	return &n32h7_shared_ctrl()->reserved4[0];
}

static void sync_wait_bit(uint32_t bit)
{
	for (int32_t i = 0; i < 4000; i++) {
		if ((*test_sync() & bit) != 0U) {
			__DMB();
			return;
		}
		k_msleep(1);
	}
	zassert_unreachable("dual-core test sync timeout");
}

static void sync_set_bit(uint32_t bit)
{
	*test_sync() |= bit;
	__DMB();
}

#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>

#define GPIOA_DEV DEVICE_DT_GET(DT_NODELABEL(gpioa))
#define MBOX_DEV  DEVICE_DT_GET(DT_NODELABEL(dcmu))
#define RCC_DEV   DEVICE_DT_GET(DT_NODELABEL(rcc))


struct dual_n32h7_cm4_fixture {
	volatile uint32_t cm4_rx_count;
	volatile uint32_t cm4_rx_value;
	struct k_sem probe_sem;
	struct k_timer probe_timer;
	struct n32h7_lock_token probe_tok;
	struct n32h7_lock_token probe_tok2;
	volatile int32_t probe_try_ret;
	volatile int32_t probe_acq_ret;
	volatile int32_t gpio_isr_bits_ret;
	volatile int32_t gpio_isr_masked_ret;
	volatile int32_t gpio_isr_toggle_ret;
	struct k_sem gpio_probe_sem;
	struct k_timer gpio_probe_timer;
	volatile int32_t exti_isr_ret;
	struct k_sem exti_probe_sem;
	struct k_timer exti_probe_timer;
	volatile bool stress_stop;
	atomic_t stress_ops;
	atomic_t stress_errors;
	volatile uint32_t stress_err_ops;
	volatile int32_t stress_last_ret;
	atomic_t stress_mbox_sent;
	atomic_t stress_mbox_busy;
	atomic_t stress_try_ok;
	atomic_t stress_try_busy;
	atomic_t stress_try_err;
	volatile uint32_t stress_try_max_cycles;
	volatile uint32_t stress_lock_max_cycles;
	struct k_thread stress_thread;
	struct k_timer stress_timer;
	struct k_timer stress_hb_timer;
	atomic_t stress_hb_last_ops;
	atomic_t stress_hb_stalls;
};

/* ISR/callback context accesses the suite fixture through this pointer. */
static struct dual_n32h7_cm4_fixture fixture_data;
static struct dual_n32h7_cm4_fixture *fixture_state;

static void *suite_setup(void)
{
	k_sem_init(&fixture_data.probe_sem, 0, 1);
	k_sem_init(&fixture_data.gpio_probe_sem, 0, 1);
	k_sem_init(&fixture_data.exti_probe_sem, 0, 1);
	fixture_state = &fixture_data;
	return &fixture_data;
}

static void cm4_mbox_cb(const struct device *dev, uint32_t channel,
			void *user_data, struct mbox_msg *msg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(channel);
	ARG_UNUSED(user_data);
	if (msg != NULL && msg->data != NULL && msg->size == sizeof(uint32_t)) {
		fixture_state->cm4_rx_value = *(const uint32_t *)msg->data;
		fixture_state->cm4_rx_count++;
	}
}

ZTEST_SUITE(dual_n32h7_cm4, NULL, suite_setup, NULL, NULL, NULL);

/** @brief test client ready and mbox. */
ZTEST_F(dual_n32h7_cm4, test_client_ready_and_mbox)
{
	BUILD_ASSERT((DT_PROP(DT_NODELABEL(shared_mem), zephyr_memory_attr) &
		      DT_MEM_ARM_MPU_RAM_NOCACHE) != 0U);
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	uint32_t payload = 0xA5A50001U;
	struct mbox_msg msg = { .data = &payload, .size = sizeof(payload) };

	zassert_true(n32h7_lock_ready());
	zassert_true(n32h7_lock_is_dual());
	zassert_equal(shared->version, N32H7_SHARED_VERSION);
	zassert_equal(shared->cm4_state, N32H7_CM4_STATE_RUNNING);
	zassert_true(shared->cm4_boot_epoch > 0U);

	zassert_true(device_is_ready(MBOX_DEV));
	zassert_equal(mbox_max_channels_get(MBOX_DEV), 3U);
	zassert_equal(mbox_send(MBOX_DEV, 3U, &msg), -EINVAL);
	zassert_equal(mbox_register_callback(MBOX_DEV, 3U, cm4_mbox_cb, NULL),
		      -EINVAL);
	zassert_equal(mbox_set_enabled(MBOX_DEV, 3U, true), -EINVAL);
	zassert_true((DCMU->CTRL & DCMU_CTRL_RFIE3) != 0U);

	zassert_ok(mbox_register_callback(MBOX_DEV, 0U, cm4_mbox_cb, NULL));
	zassert_ok(mbox_set_enabled(MBOX_DEV, 0U, true));
	/* Wait until CM7 has channel 0 enabled, then send the handshake and
	 * wait for CM7's reply.
	 */
	sync_wait_bit(BIT(16));
	zassert_ok(mbox_send(MBOX_DEV, 0U, &msg));
	for (int32_t i = 0; i < 3000 && fixture->cm4_rx_count == 0U; i++) {
		k_msleep(1);
	}
	zassert_true(fixture->cm4_rx_count > 0U);
	zassert_equal(fixture->cm4_rx_value, 0x5A5A0001U);
}

/** @brief test client lock and gpio. */
ZTEST_F(dual_n32h7_cm4, test_client_lock_and_gpio)
{
	ARG_UNUSED(fixture);
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	struct n32h7_lock_token tok, tok2;
	uint32_t generation;

	/* The boot RELEASE(0) handshake must not advance reset_generation. */
	for (int32_t i = 0; i < 100 && !n32h7_lock_test_client_session_ready(); i++) {
		k_msleep(1);
	}
	zassert_true(n32h7_lock_test_client_session_ready());
	generation = shared->reset_generation;

	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_true(n32h7_lock_try_acquire(&tok2) == -EBUSY);
	n32h7_lock_release(&tok);

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	for (int32_t i = 0; i < 500; i++) {
		zassert_ok(n32h7_lock_acquire(&tok));
		zassert_ok(gpio_pin_set(GPIOA_DEV, 1, (i & 1) != 0));
		n32h7_lock_release(&tok);
	}
	/* Release PA1 so the CM7 PA1 input test can claim it later. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_DISCONNECTED));
	/* Release may be asynchronous; give the manager time to process. */
	k_msleep(5);
	zassert_true(n32h7_lock_test_client_session_ready());
	zassert_equal(shared->reset_generation, generation);
}

/** @brief test client exti and quiesce. */
ZTEST_F(dual_n32h7_cm4, test_client_exti_and_quiesce)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};

	/* Different line from CM7 (line 4 / PA4). */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 4, GPIO_INPUT));
	zassert_ok(n32_exti_gpio_configure(4U, 0U, &cfg));
	zassert_ok(n32_exti_disable_line(4U));
	zassert_true((*n32h7_exti_imask(0) & BIT(4)) == 0U);
}

/** @brief test lck t16 mgr suspended. */
ZTEST_F(dual_n32h7_cm4, test_lck_t16_mgr_suspended)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;

	sync_wait_bit(BIT(0));
	zassert_equal(n32h7_lock_acquire(&tok), -ENODEV);
	zassert_equal(n32h7_lock_try_acquire(&tok), -ENODEV);
	sync_set_bit(BIT(1));
}

/** @brief test lck t03 t04 wait and release. */
ZTEST_F(dual_n32h7_cm4, test_lck_t03_t04_wait_and_release)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok, tok2;

	sync_wait_bit(BIT(2));
	zassert_equal(n32h7_lock_try_acquire(&tok2), -EBUSY);
	sync_set_bit(BIT(3));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_set_bit(BIT(4));
}

/** @brief test lck t07 client timeout cancel. */
ZTEST_F(dual_n32h7_cm4, test_lck_t07_client_timeout_cancel)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;

	sync_wait_bit(BIT(5));
	zassert_equal(n32h7_lock_acquire(&tok), -ETIMEDOUT);
	sync_set_bit(BIT(6));
	/* CM7 releases after observing bit 6; a new acquire must succeed. */
	for (int32_t i = 0; i < 100; i++) {
		int32_t ret = n32h7_lock_acquire(&tok);

		if (ret == 0) {
			n32h7_lock_release(&tok);
			break;
		}
		zassert_true(ret == -ETIMEDOUT || ret == -EBUSY);
		k_msleep(5);
	}
	sync_set_bit(BIT(7));
}

/** @brief test lck t19 recursion. */
ZTEST_F(dual_n32h7_cm4, test_lck_t19_recursion)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok, tok2;

	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_equal(n32h7_lock_acquire(&tok2), -EDEADLK);
	zassert_equal(n32h7_lock_try_acquire(&tok2), -EBUSY);
	n32h7_lock_release(&tok);
	n32h7_lock_release(&tok); /* stale token: safe no-op */
}

/** @brief test gpio d03 exti d01 shared owner. */
ZTEST_F(dual_n32h7_cm4, test_gpio_d03_exti_d01_shared_owner)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	uint8_t port = 0xFFU;

	sync_wait_bit(BIT(8));
	zassert_equal(gpio_pin_configure(GPIOA_DEV, 5, GPIO_INPUT), -EBUSY);
	sync_set_bit(BIT(9));
	sync_wait_bit(BIT(10));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 5,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 5, GPIO_DISCONNECTED));
	sync_set_bit(BIT(11));

	/* PA6 is owned by CM7; EXTI line 6 source is shared. */
	sync_wait_bit(BIT(12));
	zassert_ok(n32_exti_gpio_configure(6U, 0U, &cfg));
	zassert_true((*n32h7_exti_imask(0) & BIT(6)) != 0U);
	sync_set_bit(BIT(13));
	zassert_ok(n32_exti_gpio_get_source(6U, &port));
	zassert_equal(port, 0U);
	sync_wait_bit(BIT(14));
	zassert_ok(n32_exti_disable_line(6U));
	zassert_true((EXTI->RT_CFG[0] & BIT(6)) == 0U);
	sync_set_bit(BIT(15));
}

/** @brief test gpio d01 d06 exti d03 d07 clk d01 d02. */
ZTEST_F(dual_n32h7_cm4, test_gpio_d01_d06_exti_d03_d07_clk_d01_d02)
{
	ARG_UNUSED(fixture);
	struct n32h7_gpio_pm_ctx ctx;
	uint8_t line = 0U;
	uint32_t before = EXTI->TSSEL;

	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 2,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 3,
					      GPIO_INPUT | GPIO_PULL_DOWN));
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 2,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	}
	zassert_ok(n32h7_gpioport_save(GPIOA, &ctx));
	zassert_true(ctx.valid);
	zassert_ok(n32h7_gpioport_restore(GPIOA, &ctx));

	zassert_ok(n32_exti_tssel_select(5U));
	zassert_ok(n32_exti_tssel_get(&line));
	zassert_equal(line, 5U);
	zassert_ok(n32_exti_tssel_select(0U));
	zassert_equal(EXTI->TSSEL & ~(0xFU << 8), before & ~(0xFU << 8));

	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(clock_control_on(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
		zassert_ok(clock_control_off(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA));
	}
	{
		static const uint32_t permanent[] = {
			N32H7_CLOCK_EXTI, N32H7_CLOCK_EXTI_LP,
			N32H7_CLOCK_AFIO, N32H7_CLOCK_AFIO_LP,
			N32H7_CLOCK_IWDG1, N32H7_CLOCK_IWDG2,
		};

		for (size_t i = 0; i < ARRAY_SIZE(permanent); i++) {
			uintptr_t pid = (uintptr_t)permanent[i];
			volatile uint32_t *reg =
				(volatile uint32_t *)((uintptr_t)RCC + (pid >> 6));
			uint32_t bit = (uint32_t)(pid & 0x1FU);
			uint32_t before = *reg & BIT(bit);

			zassert_ok(clock_control_off(RCC_DEV,
				(clock_control_subsys_t)permanent[i]));
			zassert_equal(*reg & BIT(bit), before);
		}
	}
	zassert_true((RCC->CFG4 & (RCC_CFG4_DCMUM7CLKEN |
				   RCC_CFG4_DCMUM4CLKEN)) ==
		     (RCC_CFG4_DCMUM7CLKEN | RCC_CFG4_DCMUM4CLKEN));

	/* EXTI-D04: DRC masks are per-core independent. */
	{
		bool im, em;

		zassert_ok(n32_exti_drc_configure(24U, false, true));
		zassert_ok(n32_exti_drc_get_mask(24U, &im, &em));
		zassert_false(im);
		zassert_true(em);
		zassert_ok(n32_exti_drc_configure(24U, false, false));
	}
}

/** @brief test lck t22 t25 diag and shared. */
ZTEST_F(dual_n32h7_cm4, test_lck_t22_t25_diag_and_shared)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;
	uint32_t payload = 0x55AAU;
	struct mbox_msg msg = { .data = &payload, .size = sizeof(payload) };

	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	zassert_true(n32h7_lock_test_client_session_ready());
	zassert_equal(n32h7_lock_test_get_mode(), 2U);
	n32h7_lock_test_set_client_seq(0xFFFFFEU);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	zassert_ok(mbox_send(MBOX_DEV, 0U, &msg));
	zassert_equal(mbox_max_channels_get(MBOX_DEV), 3U);
}

static volatile uint32_t *test_sync_word(uint32_t idx);
static void sync_word_set(volatile uint32_t *w, uint32_t bit);

/** @brief test lck t06 t08 t09 t10 stale and wrap. */
ZTEST_F(dual_n32h7_cm4, test_lck_t06_t08_t09_t10_stale_and_wrap)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;
	uint32_t stale_grant = (1U << 30) | 0x12345U;
	uint32_t bad_lock = (1U << 30) | (1U << 24) | 0x77U;

	/* Inject a late GRANT for an inactive seq; client auto-releases it. */
	n32h7_lock_test_inject_rx(stale_grant);
	n32h7_lock_test_inject_rx(bad_lock);
	/* seq counter wrap: must skip 0 and remain usable. */
	n32h7_lock_test_set_client_seq(0xFFFFFFU);
	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_true(tok.seq != 0U);
	n32h7_lock_release(&tok);
	k_msleep(10);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_set(test_sync_word(1), BIT(13));
}

/* --------------------------------------------------------------------------
 * Additional dual-core coverage mirrored from the CM7 image.
 * --------------------------------------------------------------------------
 */

static volatile uint32_t *test_sync_word(uint32_t idx)
{
	return &n32h7_shared_ctrl()->reserved4[idx];
}

static void sync_word_wait(volatile uint32_t *w, uint32_t bit)
{
	for (int32_t i = 0; i < 4000; i++) {
		if ((*w & bit) != 0U) {
			__DMB();
			return;
		}
		k_msleep(1);
	}
	zassert_unreachable("dual-core sync word timeout");
}

static void sync_word_set(volatile uint32_t *w, uint32_t bit)
{
	(void)__atomic_fetch_or(w, bit, __ATOMIC_SEQ_CST);
	__DMB();
}


static void probe_timer_fn(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	fixture_state->probe_try_ret = n32h7_lock_try_acquire(&fixture_state->probe_tok);
	if (fixture_state->probe_try_ret == 0) {
		n32h7_lock_release(&fixture_state->probe_tok);
	}
	fixture_state->probe_acq_ret = n32h7_lock_acquire(&fixture_state->probe_tok2);
	if (fixture_state->probe_acq_ret == 0) {
		n32h7_lock_release(&fixture_state->probe_tok2);
	}
	k_sem_give(&fixture_state->probe_sem);
}

static void probe_isr_run(int32_t *try_ret, int32_t *acq_ret)
{
	k_sem_reset(&fixture_state->probe_sem);
	fixture_state->probe_try_ret = 0x7FFFFFFF;
	fixture_state->probe_acq_ret = 0x7FFFFFFF;
	k_timer_init(&fixture_state->probe_timer, probe_timer_fn, NULL);
	k_timer_start(&fixture_state->probe_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&fixture_state->probe_sem, K_MSEC(1000)));
	*try_ret = fixture_state->probe_try_ret;
	*acq_ret = fixture_state->probe_acq_ret;
}

static pinctrl_soc_pin_t dual_make_pin(char port, uint8_t pin, uint8_t mode,
				       uint8_t pull, uint16_t drive_ua, uint8_t flags,
				       uint8_t slew, bool no_af)
{
	pinctrl_soc_pin_t p = {
		.pinmux = no_af ?
			N32H7_PINMUX_NO_AF(port, pin, mode, pull) :
			N32H7_PINMUX(port, pin, 0, mode, pull),
		.drive_ua = drive_ua,
		.flags = flags,
		.slew = slew,
	};

	return p;
}

/** @brief test lck t05 t19 isr try. */
ZTEST_F(dual_n32h7_cm4, test_lck_t05_t19_isr_try)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(1);
	struct n32h7_lock_token tok;
	int32_t try_ret, acq_ret;

	sync_word_wait(w, BIT(0));
	probe_isr_run(&try_ret, &acq_ret);
	zassert_equal(try_ret, 0);
	zassert_equal(acq_ret, -EDEADLK);
	sync_word_set(w, BIT(1));
	sync_word_wait(w, BIT(2));
	sync_word_set(w, BIT(3));
	sync_word_wait(w, BIT(4));
	probe_isr_run(&try_ret, &acq_ret);
	zassert_equal(try_ret, -EBUSY);
	zassert_equal(acq_ret, -EDEADLK);
	sync_word_set(w, BIT(5));
	sync_word_wait(w, BIT(6));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(7));
	sync_word_wait(w, BIT(8));
	zassert_ok(n32h7_lock_acquire(&tok));
	sync_word_set(w, BIT(9));
	sync_word_wait(w, BIT(10));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(11));
	sync_word_wait(w, BIT(12));
}

static void sync_word_clear_bit(volatile uint32_t *w, uint32_t bit)
{
	(void)__atomic_fetch_and(w, ~bit, __ATOMIC_SEQ_CST);
	__DMB();
}

static void sync_word_wait_clear(volatile uint32_t *w, uint32_t bit)
{
	for (int32_t i = 0; i < 4000; i++) {
		if ((*w & bit) == 0U) {
			__DMB();
			return;
		}
		k_msleep(1);
	}
	zassert_unreachable("dual-core sync clear timeout");
}

/** @brief test lck t12 peer reset held 100. */
ZTEST_F(dual_n32h7_cm4, test_lck_t12_peer_reset_held_100)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(2);
	struct n32h7_lock_token tok;

	sync_word_wait(w, BIT(24));
	for (int32_t i = 0; i < 100; i++) {
		int32_t ret = -EIO;

		for (int32_t j = 0; j < 500; j++) {
			ret = n32h7_lock_acquire(&tok);
			if (ret == 0) {
				break;
			}
			zassert_true(ret == -EIO || ret == -ENODEV ||
				     ret == -ETIMEDOUT);
			k_msleep(1);
		}
		zassert_equal(ret, 0);
		sync_word_set(w, BIT(25));
		sync_word_wait(w, BIT(26));
		n32h7_lock_release(&tok);
		sync_word_clear_bit(w, BIT(25));
		sync_word_set(w, BIT(27));
		sync_word_wait_clear(w, BIT(26));
	}
	{
		int32_t ret = -EIO;

		for (int32_t j = 0; j < 500; j++) {
			ret = n32h7_lock_acquire(&tok);
			if (ret == 0) {
				break;
			}
			zassert_true(ret == -EIO || ret == -ENODEV ||
				     ret == -ETIMEDOUT);
			k_msleep(1);
		}
		zassert_equal(ret, 0);
		n32h7_lock_release(&tok);
	}
	sync_word_set(w, BIT(28));
}

/** @brief test lck t12 t13 t15 t24 t25 reset and visibility. */
ZTEST_F(dual_n32h7_cm4, test_lck_t12_t13_t15_t24_t25_reset_and_visibility)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(2);
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	int32_t qret = -EBUSY;

	sync_word_wait(w, BIT(17));
	sync_word_set(w, BIT(18));
	sync_word_wait(w, BIT(19));
	zassert_equal(shared->reserved4[3], 0xA5A55A5AU);
	shared->reserved4[4] = 0x5A5AA5A5U;
	__DMB();
	sync_word_set(w, BIT(20));
	sync_word_wait(w, BIT(21));
	zassert_true(n32h7_lock_test_client_session_ready());
	zassert_equal(n32h7_lock_test_get_mode(), 2U);
	for (int32_t i = 0; i < 100; i++) {
		qret = n32h7_lock_quiesce();
		if (qret == 0) {
			break;
		}
		k_msleep(1);
	}
	zassert_equal(qret, 0);
	sync_word_set(w, BIT(22));
}


static void gpio_probe_timer_fn(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	fixture_state->gpio_isr_bits_ret = gpio_port_set_bits_raw(GPIOA_DEV, BIT(1));
	fixture_state->gpio_isr_masked_ret = gpio_port_set_masked_raw(GPIOA_DEV, BIT(1), 0U);
	fixture_state->gpio_isr_toggle_ret = gpio_port_toggle_bits(GPIOA_DEV, BIT(1));
	k_sem_give(&fixture_state->gpio_probe_sem);
}

/** @brief test gpio d02 d04 t23 t25 data and isr. */
ZTEST_F(dual_n32h7_cm4, test_gpio_d02_d04_t23_t25_data_and_isr)
{
	volatile uint32_t *w = test_sync_word(5);
	gpio_port_value_t val;

	sync_word_wait(w, BIT(0));
	sync_word_set(w, BIT(1));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	sync_word_set(w, BIT(3));
	sync_word_wait(w, BIT(2));

	for (int32_t i = 0; i < 300; i++) {
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
					      GPIO_OUTPUT |
					      ((i & 1) ? GPIO_OUTPUT_INIT_HIGH
						       : GPIO_OUTPUT_INIT_LOW)));
		zassert_equal((n32h7_gpioport_read_pod(GPIOA) & BIT(1)) != 0U,
			      (i & 1) != 0);
		zassert_ok(gpio_port_set_bits_raw(GPIOA_DEV, BIT(1)));
		zassert_ok(gpio_port_set_masked_raw(GPIOA_DEV, BIT(1), 0U));
		zassert_ok(gpio_port_toggle_bits(GPIOA_DEV, BIT(1)));
		zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(1)));
	}
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & BIT(1), 0U);
	sync_word_set(w, BIT(5));
	sync_word_wait(w, BIT(4));

	sync_word_wait(w, BIT(6));
	fixture->gpio_isr_bits_ret = -999;
	fixture->gpio_isr_masked_ret = -999;
	fixture->gpio_isr_toggle_ret = -999;
	k_sem_reset(&fixture->gpio_probe_sem);
	k_timer_init(&fixture->gpio_probe_timer, gpio_probe_timer_fn, NULL);
	k_timer_start(&fixture->gpio_probe_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&fixture->gpio_probe_sem, K_MSEC(1000)));
	sync_word_set(w, BIT(7));
	sync_word_wait(w, BIT(8));
	zassert_equal(fixture->gpio_isr_bits_ret, 0);
	zassert_equal(fixture->gpio_isr_masked_ret, -EBUSY);
	zassert_equal(fixture->gpio_isr_toggle_ret, -EBUSY);
	sync_word_set(w, BIT(9));
}

/** @brief test gpio d05 pin t19 t20 exti d02 d06. */
ZTEST_F(dual_n32h7_cm4, test_gpio_d05_pin_t19_t20_exti_d02_d06)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(2);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	pinctrl_soc_pin_t p;
	uint32_t afio_before, rt_before, ft_before;
	bool en;

	sync_word_wait(w, BIT(31));
	sync_word_wait(w, BIT(0));
	sync_word_set(w, BIT(1));

	p = dual_make_pin('A', 5, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
			  N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);
	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 5, p, true));
	}
	sync_word_set(w, BIT(3));
	sync_word_wait(w, BIT(2));

	p = dual_make_pin('D', 1, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 4000U,
			  N32H7_PIN_F_HS_MODE, N32H7_SLEW_KEEP, true);
	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 1, p, true));
	}
	sync_word_set(w, BIT(5));
	sync_word_wait(w, BIT(4));

	/* PA8 is owned by CM7; pinctrl configure must fail without writes. */
	p = dual_make_pin('A', 8, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 0U,
			  0U, N32H7_SLEW_KEEP, true);
	p.pinmux |= N32H7_PIN_OUTPUT_VALID;
	sync_word_wait(w, BIT(6));
	zassert_equal(n32h7_gpioport_configure_pin(GPIOA, 8, p, true), -EBUSY);
	sync_word_set(w, BIT(7));
	sync_word_wait(w, BIT(8));
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 8, p, true));
	sync_word_set(w, BIT(9));

	/* EXTI-D02: conflicting source/trigger must fail without register writes. */
	sync_word_wait(w, BIT(10));
	afio_before = AFIO->EXTI_CFG[1];
	rt_before = EXTI->RT_CFG[0];
	ft_before = EXTI->FT_CFG[0];
	zassert_equal(n32_exti_gpio_configure(7U, 1U, &cfg), -EBUSY);
	{
		struct n32_exti_line_config falling = {
			.trigger = N32_EXTI_TRIG_FALLING,
			.interrupt_enable = true,
			.event_enable = false,
		};

		zassert_equal(n32_exti_gpio_configure(7U, 0U, &falling), -EBUSY);
	}
	zassert_equal(AFIO->EXTI_CFG[1], afio_before);
	zassert_equal(EXTI->RT_CFG[0], rt_before);
	zassert_equal(EXTI->FT_CFG[0], ft_before);
	sync_word_set(w, BIT(11));
	zassert_ok(n32_exti_gpio_configure(7U, 0U, &cfg));
	zassert_true((*n32h7_exti_imask(0) & BIT(7)) != 0U);
	sync_word_set(w, BIT(12));
	sync_word_wait(w, BIT(13));

	/* EXTI-D06: DISABLE_ONLY preserves trigger; DISABLED preserves peer RT/FT. */
	zassert_ok(n32_exti_set_interrupt_mask(7U, false));
	zassert_ok(n32_exti_get_interrupt_mask(7U, &en));
	zassert_false(en);
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) != 0U);
	zassert_ok(n32_exti_set_interrupt_mask(7U, true));
	zassert_ok(n32_exti_get_interrupt_mask(7U, &en));
	zassert_true(en);
	zassert_ok(n32_exti_disable_line(7U));
	zassert_ok(n32_exti_get_interrupt_mask(7U, &en));
	zassert_false(en);
	zassert_ok(n32_exti_get_event_mask(7U, &en));
	zassert_false(en);
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) != 0U);
	sync_word_set(w, BIT(14));
	sync_word_wait(w, BIT(15));
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) == 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(7)) == 0U);
	sync_word_set(w, BIT(16));
}

/** @brief test pm d01 d02 d03 clk d03 boot d03. */
ZTEST_F(dual_n32h7_cm4, test_pm_d01_d02_d03_clk_d03_boot_d03)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(1);
	struct n32h7_gpio_pm_ctx ctx;
	struct n32h7_lock_token tok;
	uintptr_t en_id = (uintptr_t)N32H7_CLOCK_GPIOK;
	uintptr_t lp_id = (uintptr_t)N32H7_CLOCK_GPIOK_LP;
	volatile uint32_t *en_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (en_id >> 6));
	volatile uint32_t *lp_reg =
		(volatile uint32_t *)((uintptr_t)RCC + (lp_id >> 6));

	zassert_ok(n32h7_lock_acquire(&tok));
	ctx.valid = true;
	zassert_equal(n32h7_gpioport_save(GPIOA, &ctx), -EDEADLK);
	zassert_false(ctx.valid);
	n32h7_lock_release(&tok);
	zassert_ok(n32h7_gpioport_save(GPIOA, &ctx));
	zassert_true(ctx.valid);
	zassert_ok(n32h7_gpioport_restore(GPIOA, &ctx));

	sync_word_wait(w, BIT(16));
	zassert_ok(n32h7_gpioport_pm_get(10));
	zassert_ok(n32h7_gpioport_lp_get(10));
	zassert_true((*en_reg & BIT(en_id & 0x1FU)) != 0U);
	zassert_true((*lp_reg & BIT(lp_id & 0x1FU)) != 0U);
	sync_word_set(w, BIT(17));
	sync_word_wait(w, BIT(18));
	zassert_true((*en_reg & BIT(en_id & 0x1FU)) != 0U);
	zassert_true((*lp_reg & BIT(lp_id & 0x1FU)) != 0U);
	zassert_ok(n32h7_gpioport_lp_put(10));
	zassert_ok(n32h7_gpioport_pm_put(10));
	sync_word_set(w, BIT(19));
	sync_word_wait(w, BIT(20));
	zassert_true((RCC->CFG4 & (RCC_CFG4_DCMUM7CLKEN |
				   RCC_CFG4_DCMUM4CLKEN)) ==
		     (RCC_CFG4_DCMUM7CLKEN | RCC_CFG4_DCMUM4CLKEN));
	zassert_equal(n32h7_shared_ctrl()->lock_mgr_suspended, 0U);
	zassert_equal(n32h7_lock_quiesce(), 0);

	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(clock_control_on(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOB));
		zassert_ok(clock_control_off(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOB));
		zassert_ok(n32h7_gpioport_pm_get(10));
		zassert_ok(n32h7_gpioport_pm_put(10));
	}
	sync_word_set(w, BIT(21));
}

/** @brief test exti d05 owner reset cleanup. */
ZTEST_F(dual_n32h7_cm4, test_exti_d05_owner_reset_cleanup)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(3);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	uint8_t port = 0xFFU;

	sync_word_wait(w, BIT(0));
	zassert_ok(n32_exti_gpio_configure(8U, 1U, &cfg));
	sync_word_set(w, BIT(1));
	sync_word_wait(w, BIT(2));
	zassert_ok(n32_exti_gpio_get_source(8U, &port));
	zassert_equal(port, 0U);
	sync_word_set(w, BIT(3));
	sync_word_wait(w, BIT(4));
	zassert_true((EXTI->RT_CFG[0] & BIT(8)) == 0U);
	zassert_ok(n32_exti_set_interrupt_mask(8U, false));
	/* CM7 advanced reset_generation to emulate a peer reset; re-establish
	 * the client session before releasing CM7 to the next test.
	 */
	{
		struct n32h7_lock_token tok;
		int32_t ret = -EIO;

		for (int32_t i = 0; i < 200; i++) {
			ret = n32h7_lock_acquire(&tok);
			if (ret == 0) {
				n32h7_lock_release(&tok);
				break;
			}
			zassert_true(ret == -EIO || ret == -ENODEV ||
				     ret == -ETIMEDOUT);
			k_msleep(1);
		}
		zassert_equal(ret, 0);
	}
	sync_word_set(w, BIT(5));
}


static void exti_probe_timer_fn(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	fixture_state->exti_isr_ret = gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						    GPIO_INT_EDGE_RISING);
	k_sem_give(&fixture_state->exti_probe_sem);
}

/** @brief test exti d08 isr reconfigure. */
ZTEST_F(dual_n32h7_cm4, test_exti_d08_isr_reconfigure)
{
	volatile uint32_t *w = test_sync_word(5);

	sync_word_wait(w, BIT(10));
	k_sem_reset(&fixture->exti_probe_sem);
	fixture->exti_isr_ret = 0x7FFFFFFF;
	k_timer_init(&fixture->exti_probe_timer, exti_probe_timer_fn, NULL);
	k_timer_start(&fixture->exti_probe_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&fixture->exti_probe_sem, K_MSEC(1000)));
	zassert_equal(fixture->exti_isr_ret, -EBUSY);
	sync_word_set(w, BIT(11));
	sync_word_wait(w, BIT(12));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	zassert_true((*n32h7_exti_imask(0) & BIT(2)) != 0U);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
	sync_word_set(w, BIT(13));
}

/** @brief test exti d09 pend dual. */
ZTEST_F(dual_n32h7_cm4, test_exti_d09_pend_dual)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(5);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	const uint32_t irq = DT_IRQ_BY_NAME(DT_NODELABEL(exti), exti9_5, irq);
	bool pending = false;

	irq_disable(irq);
	sync_word_wait(w, BIT(14));
	zassert_ok(n32_exti_gpio_configure(6U, 0U, &cfg));
	zassert_ok(n32_exti_clear_pending(6U));
	zassert_true((*n32h7_exti_imask(0) & BIT(6)) != 0U);
	sync_word_set(w, BIT(15));

	sync_word_wait(w, BIT(16));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_true(pending);
	sync_word_set(w, BIT(17));

	sync_word_wait(w, BIT(18));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_true(pending);
	zassert_ok(n32_exti_clear_pending(6U));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_false(pending);
	sync_word_set(w, BIT(19));

	sync_word_wait(w, BIT(20));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_true(pending);
	sync_word_set(w, BIT(21));

	sync_word_wait(w, BIT(22));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_true(pending);
	zassert_ok(n32_exti_clear_pending(6U));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_false(pending);
	sync_word_set(w, BIT(23));

	sync_word_wait(w, BIT(24));
	zassert_ok(n32_exti_disable_line(6U));
	zassert_true((EXTI->RT_CFG[0] & BIT(6)) == 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(6)) == 0U);
	zassert_ok(n32_exti_clear_pending(6U));
	irq_enable(irq);
	sync_word_set(w, BIT(25));
	sync_word_wait(w, BIT(26));
	sync_word_set(w, BIT(27));
}

/*
 * Matching CM4 coverage for LCK-T04/T11/T13/T15/T21/T24, BOOT-D02, PM-D03.
 */

/** @brief test lck t04 multi-thread waiter. */
ZTEST_F(dual_n32h7_cm4, test_lck_t04_multi_thread_waiter)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	struct n32h7_lock_token tok;

	sync_word_wait(w, BIT(16));
	zassert_ok(n32h7_lock_acquire(&tok));
	sync_word_set(w, BIT(0));
	sync_word_wait(w, BIT(1));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(2));
}

/** @brief test lck t11 txq backpressure. */
ZTEST_F(dual_n32h7_cm4, test_lck_t11_txq_backpressure)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	const uint32_t dcmu_irq = DT_IRQN(DT_NODELABEL(dcmu));
	struct n32h7_lock_token tok;
	struct n32h7_lock_stats before, after, busy_before, busy_after;

	sync_word_wait(w, BIT(17));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_diag_get(&busy_before);
	/* Hold BUSY replies in the DCMU RX path so the manager TXQ backs up. */
	irq_disable(dcmu_irq);
	sync_word_set(w, BIT(3));
	sync_word_wait(w, BIT(4));
	irq_enable(dcmu_irq);
	k_msleep(20);
	n32h7_lock_diag_get(&busy_after);
	zassert_true(busy_after.rx_busy > busy_before.rx_busy);
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(5));

	/* Client-side protocol fault injection: duplicate and stale GRANTs are
	 * classified without corrupting ownership; malformed lock_id frames
	 * increment rx_bad/protocol_errors.
	 */
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_diag_get(&before);
	n32h7_lock_test_inject_rx((1U << 30) | (tok.seq & 0xFFFFFFU));
	n32h7_lock_diag_get(&after);
	zassert_true(after.dup_grant > before.dup_grant);
	n32h7_lock_diag_get(&before);
	n32h7_lock_test_inject_rx((1U << 30) |
				  ((tok.seq + 1U) & 0xFFFFFFU));
	n32h7_lock_diag_get(&after);
	zassert_true(after.stale_grant > before.stale_grant);
	zassert_true(after.late_msg > before.late_msg);
	n32h7_lock_diag_get(&before);
	n32h7_lock_test_inject_rx((1U << 30) | (1U << 24) | 0x77U);
	n32h7_lock_diag_get(&after);
	zassert_true(after.rx_bad > before.rx_bad);
	zassert_true(after.protocol_errors > before.protocol_errors);
	n32h7_lock_release(&tok);
}

/** @brief test lck t13 t15 t24 peer reset waiter. */
ZTEST_F(dual_n32h7_cm4, test_lck_t13_t15_t24_peer_reset_waiter)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	struct n32h7_lock_token tok;
	int32_t ret = -EIO;

	sync_word_wait(w, BIT(18));
	zassert_ok(n32h7_lock_acquire(&tok));
	sync_word_set(w, BIT(6));
	sync_word_wait(w, BIT(7));
	n32h7_lock_release(&tok);

	for (int32_t i = 0; i < 400; i++) {
		ret = n32h7_lock_acquire(&tok);
		if (ret == 0) {
			n32h7_lock_release(&tok);
			break;
		}
		zassert_true(ret == -EIO || ret == -ENODEV ||
			     ret == -ETIMEDOUT);
		k_msleep(5);
	}
	zassert_equal(ret, 0);
	sync_word_set(w, BIT(8));
}

/** @brief test boot d02 version failfast. */
ZTEST_F(dual_n32h7_cm4, test_boot_d02_version_failfast)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);

	sync_word_wait(w, BIT(19));
	sync_word_set(w, BIT(9));
	sync_word_wait(w, BIT(10));
	sync_word_set(w, BIT(11));
}

/** @brief test pm d03 quiesce suspended clock. */
ZTEST_F(dual_n32h7_cm4, test_pm_d03_quiesce_suspended_clock)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	struct n32h7_lock_token tok;

	sync_word_wait(w, BIT(20));
	sync_word_set(w, BIT(12));
	sync_word_wait(w, BIT(13));
	zassert_equal(n32h7_lock_acquire(&tok), -ENODEV);
	zassert_equal(n32h7_lock_try_acquire(&tok), -ENODEV);
	sync_word_set(w, BIT(14));
	sync_word_wait(w, BIT(15));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(22));
}

/** @brief test lck t21 latency. */
ZTEST_F(dual_n32h7_cm4, test_lck_t21_latency)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	struct n32h7_lock_token tok;
	uint32_t max_cycles = 0U;
	uint64_t sum_cycles = 0U;

	sync_word_wait(w, BIT(21));
	for (int32_t i = 0; i < 100; i++) {
		uint32_t t0 = k_cycle_get_32();
		uint32_t dt;

		zassert_ok(n32h7_lock_acquire(&tok));
		n32h7_lock_release(&tok);
		dt = k_cycle_get_32() - t0;
		if (dt > max_cycles) {
			max_cycles = dt;
		}
		sum_cycles += dt;
	}
	TC_PRINT("CM4 lock latency max=%u avg=%u cycles\n", max_cycles,
		 (uint32_t)(sum_cycles / 100U));
	zassert_true(max_cycles < 4U * 1000U * 1000U);
	sync_word_set(w, BIT(23));
	sync_word_wait(w, BIT(24));
	sync_word_set(w, BIT(25));
}

#define STRESS_DURATION_MS CONFIG_N32H7_DUAL_STRESS_DURATION_MS
static K_THREAD_STACK_DEFINE(stress_stack, 2048);

static void stress_hb_fn(struct k_timer *timer)
{
	int32_t ops = (int32_t)atomic_get(&fixture_state->stress_ops);

	ARG_UNUSED(timer);
	if (ops == (int32_t)atomic_get(&fixture_state->stress_hb_last_ops)) {
		atomic_inc(&fixture_state->stress_hb_stalls);
	} else {
		atomic_set(&fixture_state->stress_hb_last_ops, ops);
	}
}

static void stress_timer_fn(struct k_timer *timer)
{
	struct n32h7_lock_token tok;
	uint32_t t0 = k_cycle_get_32();
	int32_t ret = n32h7_lock_try_acquire(&tok);
	uint32_t dt = k_cycle_get_32() - t0;

	ARG_UNUSED(timer);
	if (dt > fixture_state->stress_try_max_cycles) {
		fixture_state->stress_try_max_cycles = dt;
	}
	if (ret == 0) {
		atomic_inc(&fixture_state->stress_try_ok);
		n32h7_lock_release(&tok);
	} else if (ret == -EBUSY) {
		atomic_inc(&fixture_state->stress_try_busy);
	} else {
		atomic_inc(&fixture_state->stress_try_err);
	}
}

static void stress_worker(void *p1, void *p2, void *p3)
{
	const gpio_pin_t pin = (gpio_pin_t)(uintptr_t)p1;
	const uint16_t line = (uint16_t)(uintptr_t)p2;
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	struct n32h7_lock_token tok;
	uint32_t i = 0U;

	ARG_UNUSED(p3);
	while (!fixture_state->stress_stop) {
		int32_t ret;

		ret = gpio_pin_configure(GPIOA_DEV, pin, GPIO_INPUT);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(0);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_pin_configure(GPIOA_DEV, pin,
					 GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(1);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_pin_configure(GPIOA_DEV, pin,
					 GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(2);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_port_set_bits_raw(GPIOA_DEV, BIT(pin));
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(3);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_port_clear_bits_raw(GPIOA_DEV, BIT(pin));
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(4);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_port_set_masked_raw(GPIOA_DEV, BIT(pin), BIT(pin));
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(5);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_port_toggle_bits(GPIOA_DEV, BIT(pin));
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(6);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_port_toggle_bits(GPIOA_DEV, BIT(pin));
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(7);
			fixture_state->stress_last_ret = ret;
		}
		ret = clock_control_on(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(8);
			fixture_state->stress_last_ret = ret;
		}
		ret = clock_control_off(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOA);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(9);
			fixture_state->stress_last_ret = ret;
		}
		ret = n32_exti_gpio_configure(line, 0U, &cfg);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(10);
			fixture_state->stress_last_ret = ret;
		}
		ret = n32_exti_disable_line(line);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(11);
			fixture_state->stress_last_ret = ret;
		}
		ret = n32h7_gpioport_pm_get(10U);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(12);
			fixture_state->stress_last_ret = ret;
		}
		ret = n32h7_gpioport_lp_get(10U);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(13);
			fixture_state->stress_last_ret = ret;
		}
		ret = n32h7_gpioport_lp_put(10U);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(14);
			fixture_state->stress_last_ret = ret;
		}
		ret = n32h7_gpioport_pm_put(10U);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(15);
			fixture_state->stress_last_ret = ret;
		}

		{
			uint32_t t0 = k_cycle_get_32();
			uint32_t dt;

			ret = n32h7_lock_acquire(&tok);
			dt = k_cycle_get_32() - t0;
			if (ret == 0) {
				if (dt > fixture_state->stress_lock_max_cycles) {
					fixture_state->stress_lock_max_cycles = dt;
				}
				n32h7_lock_release(&tok);
			} else {
				atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(16);
			fixture_state->stress_last_ret = ret;
			}
		}

		if ((i & 0x0FU) == 0U) {
			uint32_t payload = 0x434D3400U | (i & 0xFFU);
			struct mbox_msg msg = {
				.data = &payload,
				.size = sizeof(payload),
			};

			ret = mbox_send(MBOX_DEV, (uint32_t)(i % 3U), &msg);
			if (ret == 0) {
				atomic_inc(&fixture_state->stress_mbox_sent);
			} else if (ret == -EBUSY) {
				atomic_inc(&fixture_state->stress_mbox_busy);
			} else {
				atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(17);
			fixture_state->stress_last_ret = ret;
			}
		}
		i++;
		atomic_inc(&fixture_state->stress_ops);
	}
	{
		int32_t ret = n32_exti_disable_line(line);

		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(18);
			fixture_state->stress_last_ret = ret;
		}
		ret = gpio_pin_configure(GPIOA_DEV, pin,
					 GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW);
		if (ret != 0) {
			atomic_inc(&fixture_state->stress_errors);
			fixture_state->stress_err_ops |= BIT(19);
			fixture_state->stress_last_ret = ret;
		}
	}
}

static void stress_sync_wait(volatile uint32_t *w, uint32_t bit)
{
	for (int32_t i = 0; i < 30000; i++) {
		if ((*w & bit) != 0U) {
			__DMB();
			return;
		}
		k_msleep(1);
	}
	zassert_unreachable("stress sync timeout");
}

/** @brief test lck t20 long stress. */
ZTEST_F(dual_n32h7_cm4, test_lck_t20_long_stress)
{
	volatile uint32_t *w = test_sync_word(0);
	struct n32h7_lock_stats before, after;
	size_t unused_main = 0U;
	size_t unused_worker = 0U;
	uint32_t rx_before;
	uint32_t elapsed_ms;
	int64_t t_start;
	k_tid_t tid;

	stress_sync_wait(w, BIT(0));
	for (uint32_t ch = 0U; ch < 3U; ch++) {
		int32_t ret;

		zassert_ok(mbox_register_callback(MBOX_DEV, ch, cm4_mbox_cb, NULL));
		ret = mbox_set_enabled(MBOX_DEV, ch, true);
		zassert_true(ret == 0 || ret == -EALREADY);
	}
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));

	n32h7_lock_diag_get(&before);
	rx_before = fixture->cm4_rx_count;
	fixture->stress_stop = false;
	atomic_clear(&fixture->stress_ops);
	atomic_clear(&fixture->stress_errors);
	fixture->stress_err_ops = 0U;
	fixture->stress_last_ret = 0;
	atomic_clear(&fixture->stress_mbox_sent);
	atomic_clear(&fixture->stress_mbox_busy);
	atomic_clear(&fixture->stress_try_ok);
	atomic_clear(&fixture->stress_try_busy);
	atomic_clear(&fixture->stress_try_err);
	fixture->stress_try_max_cycles = 0U;
	fixture->stress_lock_max_cycles = 0U;
	atomic_clear(&fixture->stress_hb_stalls);
	atomic_set(&fixture->stress_hb_last_ops, 0);
	sync_word_set(w, BIT(1));

	k_timer_init(&fixture->stress_timer, stress_timer_fn, NULL);
	k_timer_start(&fixture->stress_timer, K_MSEC(5), K_MSEC(5));
	k_timer_init(&fixture->stress_hb_timer, stress_hb_fn, NULL);
	k_timer_start(&fixture->stress_hb_timer, K_MSEC(200), K_MSEC(200));
	tid = k_thread_create(&fixture->stress_thread, stress_stack,
			      K_THREAD_STACK_SIZEOF(stress_stack),
			      stress_worker, (void *)(uintptr_t)1U,
			      (void *)(uintptr_t)11U, NULL,
			      K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	t_start = k_uptime_get();
	k_msleep(STRESS_DURATION_MS);
	fixture->stress_stop = true;
	k_timer_stop(&fixture->stress_hb_timer);
	zassert_ok(k_thread_join(tid, K_MSEC(30000)));
	k_timer_stop(&fixture->stress_timer);
	k_msleep(20);

	stress_sync_wait(w, BIT(2));
	sync_word_set(w, BIT(3));
	elapsed_ms = (uint32_t)(k_uptime_get() - t_start);

	n32h7_lock_diag_get(&after);
	zassert_ok(k_thread_stack_space_get(k_current_get(), &unused_main));
	zassert_ok(k_thread_stack_space_get(&fixture->stress_thread, &unused_worker));
	TC_PRINT("CM4 stress elapsed_ms=%u ops=%u mbox_sent=%u mbox_busy=%u acq_delta=%u "
		 "max_wait=%u try_ok=%u try_busy=%u try_err=%u max_try=%u "
		 "rx=%u stack=%u/%u err_ops=0x%x last_ret=%d to=%u proto=%u txwt=%u\n",
		 elapsed_ms,
		 (uint32_t)atomic_get(&fixture->stress_ops),
		 (uint32_t)atomic_get(&fixture->stress_mbox_sent),
		 (uint32_t)atomic_get(&fixture->stress_mbox_busy),
		 after.acquire_ok - before.acquire_ok,
		 fixture->stress_lock_max_cycles,
		 (uint32_t)atomic_get(&fixture->stress_try_ok),
		 (uint32_t)atomic_get(&fixture->stress_try_busy),
		 (uint32_t)atomic_get(&fixture->stress_try_err),
		 fixture->stress_try_max_cycles,
		 fixture->cm4_rx_count - rx_before,
		 (uint32_t)unused_main, (uint32_t)unused_worker,
		 fixture->stress_err_ops, fixture->stress_last_ret,
		 after.acquire_timeout - before.acquire_timeout,
		 after.protocol_errors - before.protocol_errors,
		 after.tx_wait_timeout - before.tx_wait_timeout);

	zassert_true(elapsed_ms >= (uint32_t)STRESS_DURATION_MS);
	zassert_equal(atomic_get(&fixture->stress_errors), 0);
	zassert_equal(atomic_get(&fixture->stress_try_err), 0);
	zassert_true(atomic_get(&fixture->stress_ops) > 200);
	zassert_equal(fixture->stress_err_ops, 0U);
	zassert_true(fixture->stress_lock_max_cycles > 0U);
	zassert_true(fixture->stress_lock_max_cycles < 4000000U);
	zassert_true(fixture->stress_try_max_cycles > 0U);
	zassert_true(fixture->stress_try_max_cycles < 4000000U);
	zassert_true(atomic_get(&fixture->stress_try_busy) > 0);
	zassert_true(atomic_get(&fixture->stress_try_busy) < 1000000);
	zassert_equal(atomic_get(&fixture->stress_mbox_busy), 0);
	zassert_equal(atomic_get(&fixture->stress_hb_stalls), 0);
	zassert_true(atomic_get(&fixture->stress_try_ok) > 0U);
	zassert_true(after.acquire_ok > before.acquire_ok);
	zassert_equal(after.acquire_timeout, before.acquire_timeout);
	zassert_equal(after.protocol_errors, before.protocol_errors);
	zassert_equal(after.tx_wait_timeout, before.tx_wait_timeout);
	zassert_true(fixture->cm4_rx_count > rx_before);
	zassert_true(unused_main > 0U && unused_worker > 0U);
}


/** @brief test lck t08 duplicate req and duplicate release. */
ZTEST_F(dual_n32h7_cm4, test_lck_t08_duplicate_req_release)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(0);
	volatile uint32_t *data = test_sync_word(5);
	struct n32h7_lock_token tok;

	sync_word_wait(w, BIT(8));
	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_true(tok.seq != 0U);
	*data = tok.seq & 0xFFFFFFU;
	__DMB();
	sync_word_set(w, BIT(9));
	sync_word_wait(w, BIT(10));
	/* CM7 already injected duplicate REQ and duplicate RELEASE; the local
	 * token is still held, so release sends one more (stale) RELEASE.
	 */
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(11));
	sync_word_wait(w, BIT(12));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(13));
}

/** @brief test lck t08 gpif3 w1c. */
ZTEST_F(dual_n32h7_cm4, test_lck_t08_gpif3_w1c)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(0);
	struct n32h7_lock_token tok;
	bool seen;

	sync_word_wait(w, BIT(16));
	sync_word_wait(w, BIT(18));
	seen = false;
	for (int32_t i = 0; i < 200; i++) {
		if ((DCMU->STS & DCMU_STS_GPIF3) != 0U) {
			seen = true;
			break;
		}
		k_msleep(1);
	}
	zassert_true(seen);
	sync_word_set(w, BIT(19));
	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_equal(DCMU->STS & DCMU_STS_GPIF3, 0U);
	sync_word_set(w, BIT(20));

	DCMU->CTRL |= DCMU_CTRL_GPIR3;
	__DMB();
	sync_word_set(w, BIT(21));
	sync_word_wait(w, BIT(22)); /* CM7 observed GPIF3 set */
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(23));
	sync_word_wait(w, BIT(24));
	sync_word_set(w, BIT(25));
}
