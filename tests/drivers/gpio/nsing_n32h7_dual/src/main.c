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
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

#include <soc.h>
#include <zephyr/dt-bindings/memory-attr/memory-attr-arm.h>
#include <n32h7_lock.h>
#include <n32h7_lock_dcmu.h>
#include <n32h7_shared.h>
#include <n32h7_exti_bank.h>
#include <n32h7_gpioport.h>
#include <n32h7_hal.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>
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

static void sync_clear_bits(uint32_t mask)
{
	*test_sync() &= ~mask;
	__DMB();
}

#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>

#define GPIOA_DEV DEVICE_DT_GET(DT_NODELABEL(gpioa))
#define GPIOB_DEV DEVICE_DT_GET(DT_NODELABEL(gpio_b))
#define MBOX_DEV  DEVICE_DT_GET(DT_NODELABEL(dcmu))
#define RCC_DEV   DEVICE_DT_GET(DT_NODELABEL(rcc))


struct dual_n32h7_fixture {
	volatile uint32_t mbox_rx_count;
	volatile uint32_t mbox_rx_value;
	struct k_sem probe_sem;
	struct k_timer probe_timer;
	struct n32h7_lock_token probe_tok;
	struct n32h7_lock_token probe_tok2;
	volatile int32_t probe_try_ret;
	volatile int32_t probe_acq_ret;
	volatile int32_t cm7_isr_reconfig_ret;
	struct k_sem cm7_isr_reconfig_sem;
	struct k_timer cm7_isr_reconfig_timer;
	struct k_thread t04_t1;
	struct k_thread t04_t2;
	atomic_t t04_done;
	struct k_thread t13_t;
	atomic_t t13_done;
	struct k_thread t20_t1;
	struct k_thread t20_t2;
	atomic_t t20_ops;
	struct k_timer t20_timer;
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
static struct dual_n32h7_fixture fixture_data;
static struct dual_n32h7_fixture *fixture_state;

static void *suite_setup(void)
{
	k_sem_init(&fixture_data.probe_sem, 0, 1);
	k_sem_init(&fixture_data.cm7_isr_reconfig_sem, 0, 1);
	fixture_state = &fixture_data;
	return &fixture_data;
}

static void mbox_cb(const struct device *dev, uint32_t channel,
		    void *user_data, struct mbox_msg *msg)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(channel);
	ARG_UNUSED(user_data);
	if (msg != NULL && msg->data != NULL && msg->size == sizeof(uint32_t)) {
		fixture_state->mbox_rx_value = *(const uint32_t *)msg->data;
		fixture_state->mbox_rx_count++;
	}
}

static void wait_cm4_running(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	for (int32_t i = 0; i < 2000; i++) {
		if (shared->cm4_state == N32H7_CM4_STATE_RUNNING) {
			return;
		}
		k_msleep(1);
	}
	zassert_unreachable("CM4 did not reach RUNNING");
}

ZTEST_SUITE(dual_n32h7, NULL, suite_setup, NULL, NULL, NULL);

/** @brief test shared v3 layout. */
ZTEST_F(dual_n32h7, test_shared_v3_layout)
{
	ARG_UNUSED(fixture);
	BUILD_ASSERT(sizeof(struct n32h7_shared_ctrl) <= 4096U);
	BUILD_ASSERT((DT_PROP(DT_NODELABEL(shared_mem), zephyr_memory_attr) &
		      DT_MEM_ARM_MPU_RAM_NOCACHE) != 0U);
	BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, exti_owner) % 32U == 0U);
	BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, gpio_pin_owner) % 32U == 0U);
	BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, lock_mgr_suspended) % 32U == 0U);

	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	zassert_equal(shared->magic, N32H7_SHARED_MAGIC);
	zassert_equal(shared->version, N32H7_SHARED_VERSION);
	zassert_equal(shared->cm7_state, N32H7_CM7_STATE_READY);
	wait_cm4_running();
	zassert_equal(shared->cm4_state, N32H7_CM4_STATE_RUNNING);
}

/** @brief test lock manager basic. */
ZTEST_F(dual_n32h7, test_lock_manager_basic)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok, tok2;
	int32_t ret;

	zassert_true(n32h7_lock_ready());
	zassert_true(n32h7_lock_is_dual());

	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_true(n32h7_lock_acquire(&tok2) == -EDEADLK);
	zassert_true(n32h7_lock_try_acquire(&tok2) == -EBUSY);
	n32h7_lock_release(&tok);

	zassert_ok(n32h7_lock_try_acquire(&tok));
	n32h7_lock_release(&tok);

	/* Idle quiesce should normally succeed; if CM4 owns/waits, -EBUSY is valid. */
	ret = n32h7_lock_quiesce();
	zassert_true(ret == 0 || ret == -EBUSY);
}

/** @brief test mbox channel3 reserved. */
ZTEST_F(dual_n32h7, test_mbox_channel3_reserved)
{
	ARG_UNUSED(fixture);
	uint32_t payload = 0x12345678U;
	struct mbox_msg msg = { .data = &payload, .size = sizeof(payload) };

	zassert_true(device_is_ready(MBOX_DEV));
	zassert_equal(mbox_max_channels_get(MBOX_DEV), 3U);
	zassert_equal(mbox_send(MBOX_DEV, 3U, &msg), -EINVAL);
	zassert_equal(mbox_register_callback(MBOX_DEV, 3U, mbox_cb, NULL), -EINVAL);
	zassert_equal(mbox_set_enabled(MBOX_DEV, 3U, true), -EINVAL);
	zassert_true((DCMU->CTRL & DCMU_CTRL_RFIE3) != 0U);

	zassert_ok(mbox_register_callback(MBOX_DEV, 0U, mbox_cb, NULL));
	{
		int32_t ret = mbox_set_enabled(MBOX_DEV, 0U, false);

		zassert_true(ret == 0 || ret == -EALREADY);
	}
	zassert_ok(mbox_set_enabled(MBOX_DEV, 0U, true));
	zassert_ok(mbox_set_enabled(MBOX_DEV, 0U, false));
	zassert_true((DCMU->CTRL & DCMU_CTRL_RFIE3) != 0U);
	zassert_ok(mbox_set_enabled(MBOX_DEV, 0U, true));
}

/** @brief test dual gpio and lock stress. */
ZTEST_F(dual_n32h7, test_dual_gpio_and_lock_stress)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	for (int32_t i = 0; i < 500; i++) {
		zassert_ok(n32h7_lock_acquire(&tok));
		zassert_ok(gpio_pin_set(GPIOA_DEV, 0, (i & 1) != 0));
		n32h7_lock_release(&tok);
	}
}

/** @brief test dual mbox handshake. */
ZTEST_F(dual_n32h7, test_dual_mbox_handshake)
{
	uint32_t payload = 0x5A5A0001U;
	struct mbox_msg msg = { .data = &payload, .size = sizeof(payload) };

	zassert_ok(mbox_register_callback(MBOX_DEV, 0U, mbox_cb, NULL));
	{
		int32_t ret = mbox_set_enabled(MBOX_DEV, 0U, true);

		zassert_true(ret == 0 || ret == -EALREADY);
	}
	/* Tell CM4 that channel 0 is enabled before it sends the handshake. */
	sync_clear_bits(BIT(16));
	sync_set_bit(BIT(16));
	/* Wait for CM4's 0xA5A50001 handshake. */
	for (int32_t i = 0; i < 3000 && fixture->mbox_rx_count == 0U; i++) {
		k_msleep(1);
	}
	zassert_true(fixture->mbox_rx_count > 0U);
	zassert_equal(fixture->mbox_rx_value, 0xA5A50001U);
	zassert_ok(mbox_send(MBOX_DEV, 0U, &msg));
}

/** @brief test owner conflict and exti shared. */
ZTEST_F(dual_n32h7, test_owner_conflict_and_exti_shared)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};

	/* CM4 uses PA1; CM7 uses PA0. Same pin is claimed by one core only. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0, GPIO_OUTPUT));
	zassert_ok(n32_exti_gpio_configure(3U, 0U, &cfg));
	zassert_ok(n32_exti_disable_line(3U));
}

/** @brief test diag dump. */
ZTEST_F(dual_n32h7, test_diag_dump)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_stats stats;
	char buf[160];

	n32h7_lock_diag_get(&stats);
	zassert_true(n32h7_lock_diag_dump(buf, sizeof(buf)) > 0);
}

/** @brief test lck t16 mgr suspended. */
ZTEST_F(dual_n32h7, test_lck_t16_mgr_suspended)
{
	ARG_UNUSED(fixture);
	sync_clear_bits(0x3U);
	n32h7_lock_dcmu_set_mgr_suspended(true);
	sync_set_bit(BIT(0));
	sync_wait_bit(BIT(1));
	n32h7_lock_dcmu_set_mgr_suspended(false);
	sync_clear_bits(0x3U);
}

/** @brief test lck t03 t04 wait and release. */
ZTEST_F(dual_n32h7, test_lck_t03_t04_wait_and_release)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;

	sync_clear_bits(BIT(2) | BIT(3) | BIT(4));
	zassert_ok(n32h7_lock_acquire(&tok));
	sync_set_bit(BIT(2));
	sync_wait_bit(BIT(3));
	n32h7_lock_release(&tok);
	sync_wait_bit(BIT(4));
	sync_clear_bits(BIT(2) | BIT(3) | BIT(4));
}

/** @brief test lck t07 client timeout cancel. */
ZTEST_F(dual_n32h7, test_lck_t07_client_timeout_cancel)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;

	sync_clear_bits(BIT(5) | BIT(6) | BIT(7));
	zassert_ok(n32h7_lock_acquire(&tok));
	sync_set_bit(BIT(5));
	sync_wait_bit(BIT(6));
	n32h7_lock_release(&tok);
	sync_wait_bit(BIT(7));
	sync_clear_bits(BIT(5) | BIT(6) | BIT(7));
}

/** @brief test lck t17 t19 t21 t22. */
ZTEST_F(dual_n32h7, test_lck_t17_t19_t21_t22)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok, tok2;
	uint32_t cycles;
	struct n32h7_lock_stats st;
	uint32_t payload = 0x1234U;
	struct mbox_msg msg = { .data = &payload, .size = sizeof(payload) };

	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_true(n32h7_lock_acquire(&tok2) == -EDEADLK);
	zassert_true(n32h7_lock_try_acquire(&tok2) == -EBUSY);
	zassert_equal(n32h7_lock_quiesce(), -EBUSY);
	n32h7_lock_release(&tok);

	/* Double release of a stale token must be a safe no-op. */
	n32h7_lock_release(&tok);

	cycles = k_cycle_get_32();
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	cycles = k_cycle_get_32() - cycles;
	zassert_true(cycles > 0U);

	/* Application mbox channels coexist with channel 3 lock traffic. */
	for (int32_t i = 0; i < 100; i++) {
		int32_t ret = mbox_send(MBOX_DEV, 0U, &msg);

		if (ret == 0) {
			break;
		}
		zassert_equal(ret, -EBUSY);
		k_msleep(1);
	}
	zassert_true(mbox_max_channels_get(MBOX_DEV) == 3U);
	n32h7_lock_diag_get(&st);
	zassert_true(st.acquire_ok > 0U);
}

/** @brief test gpio d03 exti d01 shared owner. */
ZTEST_F(dual_n32h7, test_gpio_d03_exti_d01_shared_owner)
{
	ARG_UNUSED(fixture);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	uint8_t port = 0xFFU;

	sync_clear_bits(BIT(8) | BIT(9) | BIT(10) | BIT(11) |
			BIT(12) | BIT(13) | BIT(14) | BIT(15));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 5,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	sync_set_bit(BIT(8));
	sync_wait_bit(BIT(9));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 5, GPIO_DISCONNECTED));
	sync_set_bit(BIT(10));
	sync_wait_bit(BIT(11));

	zassert_ok(gpio_pin_configure(GPIOA_DEV, 6, GPIO_INPUT));
	zassert_ok(n32_exti_gpio_configure(6U, 0U, &cfg));
	sync_set_bit(BIT(12));
	sync_wait_bit(BIT(13));
	/* Peer owns the same line/source/trigger; disable must preserve RT/FT. */
	zassert_ok(n32_exti_disable_line(6U));
	zassert_true((EXTI->RT_CFG[0] & BIT(6)) != 0U);
	zassert_ok(n32_exti_gpio_get_source(6U, &port));
	zassert_equal(port, 0U);
	sync_set_bit(BIT(14));
	sync_wait_bit(BIT(15));
	sync_clear_bits(BIT(8) | BIT(9) | BIT(10) | BIT(11) |
			BIT(12) | BIT(13) | BIT(14) | BIT(15));
}

/** @brief test gpio d01 d06 exti d03 d07 clk d01 d02. */
ZTEST_F(dual_n32h7, test_gpio_d01_d06_exti_d03_d07_clk_d01_d02)
{
	ARG_UNUSED(fixture);
	struct n32h7_gpio_pm_ctx ctx;
	uint8_t line = 0U;
	uint32_t before = EXTI->TSSEL;

	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 1,
					      GPIO_INPUT | GPIO_PULL_UP));
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	}
	/* Release PA1 for the CM4 PA1 output test. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 1, GPIO_DISCONNECTED));
	zassert_ok(n32h7_gpioport_save(GPIOA, &ctx));
	zassert_true(ctx.valid);
	zassert_ok(n32h7_gpioport_restore(GPIOA, &ctx));

	/* TSSEL primitive is global-lock protected; normal paths leave it 0x3. */
	zassert_ok(n32_exti_tssel_select(7U));
	zassert_ok(n32_exti_tssel_get(&line));
	zassert_equal(line, 7U);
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

/** @brief test lck t14 t20 boot and stress. */
ZTEST_F(dual_n32h7, test_lck_t14_t20_boot_and_stress)
{
	ARG_UNUSED(fixture);
	BUILD_ASSERT(CONFIG_N32H7_DCMU_MBOX_INIT_PRIORITY == 26);
	BUILD_ASSERT(CONFIG_N32H7_DCMU_LOCK_INIT_PRIORITY == 28);
	BUILD_ASSERT(CONFIG_CLOCK_CONTROL_INIT_PRIORITY == 30);
	BUILD_ASSERT(CONFIG_N32H7_GPIO_AFIO_INIT_PRIORITY == 31);
	BUILD_ASSERT(CONFIG_GPIO_INIT_PRIORITY == 40);
	BUILD_ASSERT(CONFIG_INTC_INIT_PRIORITY == 40);
	BUILD_ASSERT(CONFIG_APPLICATION_INIT_PRIORITY == 90);
	BUILD_ASSERT(CONFIG_N32H7_DCMU_MBOX_INIT_PRIORITY <
		     CONFIG_N32H7_DCMU_LOCK_INIT_PRIORITY);
	BUILD_ASSERT(CONFIG_N32H7_DCMU_LOCK_INIT_PRIORITY <
		     CONFIG_CLOCK_CONTROL_INIT_PRIORITY);
	BUILD_ASSERT(CONFIG_CLOCK_CONTROL_INIT_PRIORITY <
		     CONFIG_N32H7_GPIO_AFIO_INIT_PRIORITY);
	BUILD_ASSERT(CONFIG_N32H7_GPIO_AFIO_INIT_PRIORITY <
		     CONFIG_GPIO_INIT_PRIORITY);
	BUILD_ASSERT(CONFIG_GPIO_INIT_PRIORITY < CONFIG_APPLICATION_INIT_PRIORITY);

	struct n32h7_lock_token tok;

	zassert_true(n32h7_lock_ready());
	zassert_true(n32h7_lock_is_dual());
	zassert_equal(n32h7_shared_ctrl()->version, N32H7_SHARED_VERSION);

	for (int32_t i = 0; i < 100; i++) {
		zassert_ok(n32h7_lock_acquire(&tok));
		zassert_ok(gpio_pin_set(GPIOA_DEV, 0, (i & 1) != 0));
		n32h7_lock_release(&tok);
	}
}

/** @brief test lck t08 t09 protocol errors. */
ZTEST_F(dual_n32h7, test_lck_t08_t09_protocol_errors)
{
	ARG_UNUSED(fixture);
	struct n32h7_lock_token tok;
	struct n32h7_lock_stats before, after;
	uint32_t bad_lock = (1U << 30) | (1U << 24) | 0x123U; /* lock_id != 0 */
	uint32_t zero_seq = (0U << 30) | (0U << 24) | 0U;       /* REQ seq 0 */

	n32h7_lock_diag_get(&before);
	n32h7_lock_test_inject_rx(bad_lock);
	n32h7_lock_test_inject_rx(zero_seq);
	n32h7_lock_test_inject_rx((1U << 30) | 0x456U); /* GRANT from manager side */
	n32h7_lock_test_inject_rx((2U << 30) | 0x777U); /* stale RELEASE */
	n32h7_lock_diag_get(&after);
	zassert_true(after.protocol_errors > before.protocol_errors);
	zassert_true(after.rx_bad > before.rx_bad);
	zassert_true(after.stale_release > before.stale_release);
	/* State remains usable after malformed frames. */
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
}

/* --------------------------------------------------------------------------
 * Additional dual-core coverage: LCK-T05/T12/T13/T15/T19/T24/T25,
 * GPIO-D02/D04/D05/T23/T25, EXTI-D02/D06, PIN-T19/T20.
 * --------------------------------------------------------------------------
 */

static volatile uint32_t *test_sync_word(uint32_t idx)
{
	return &n32h7_shared_ctrl()->reserved4[idx];
}

static void sync_word_clear(volatile uint32_t *w)
{
	*w = 0U;
	__DMB();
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
ZTEST_F(dual_n32h7, test_lck_t05_t19_isr_try)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(1);
	struct n32h7_lock_token tok;
	int32_t try_ret, acq_ret;

	sync_word_clear(w);
	sync_word_set(w, BIT(0));
	sync_word_wait(w, BIT(1));
	probe_isr_run(&try_ret, &acq_ret);
	zassert_equal(try_ret, 0);
	zassert_equal(acq_ret, -EDEADLK);
	sync_word_set(w, BIT(2));
	sync_word_wait(w, BIT(3));
	zassert_ok(n32h7_lock_acquire(&tok));
	sync_word_set(w, BIT(4));
	sync_word_wait(w, BIT(5));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(6));
	sync_word_wait(w, BIT(7));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(8));
	sync_word_wait(w, BIT(9));
	probe_isr_run(&try_ret, &acq_ret);
	zassert_equal(try_ret, -EBUSY);
	zassert_equal(acq_ret, -EDEADLK);
	sync_word_set(w, BIT(10));
	sync_word_wait(w, BIT(11));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(12));
	/* CM4 runs its standalone lck_t06 test before lck_t07; do not
	 * acquire the lock for lck_t07 until that test has finished.
	 */
	sync_word_wait(w, BIT(13));
}

static void sync_word_clear_bit(volatile uint32_t *w, uint32_t bit)
{
	(void)__atomic_fetch_and(w, ~bit, __ATOMIC_SEQ_CST);
	__DMB();
}

/** @brief test lck t12 peer reset held 100. */
ZTEST_F(dual_n32h7, test_lck_t12_peer_reset_held_100)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(2);

	*w &= ~GENMASK(28, 24);
	__DMB();
	sync_word_set(w, BIT(24));
	for (int32_t i = 0; i < 100; i++) {
		sync_word_wait(w, BIT(25));
		n32h7_lock_dcmu_notify_peer_reset();
		sync_word_set(w, BIT(26));
		sync_word_wait(w, BIT(27));
		sync_word_clear_bit(w, BIT(27));
		sync_word_clear_bit(w, BIT(26));
	}
	sync_word_wait(w, BIT(28));
	*w &= ~GENMASK(28, 24);
	__DMB();
}

/** @brief test lck t12 t13 t15 t24 t25 reset and visibility. */
ZTEST_F(dual_n32h7, test_lck_t12_t13_t15_t24_t25_reset_and_visibility)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(2);
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	struct n32h7_lock_token tok;
	struct n32h7_lock_stats before, after;

	sync_word_clear(w);
	sync_word_set(w, BIT(17));
	sync_word_wait(w, BIT(18));

	shared->reserved4[3] = 0xA5A55A5AU;
	__DMB();
	sync_word_set(w, BIT(19));
	sync_word_wait(w, BIT(20));
	zassert_equal(shared->reserved4[4], 0x5A5AA5A5U);

	n32h7_lock_diag_get(&before);
	n32h7_lock_dcmu_notify_peer_reset();
	n32h7_lock_diag_get(&after);
	zassert_true(after.peer_reset_clear > before.peer_reset_clear);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	zassert_equal(n32h7_lock_quiesce(), 0);
	n32h7_lock_dcmu_start_manager(); /* already MANAGER: safe no-op */
	zassert_true(n32h7_lock_ready());
	sync_word_set(w, BIT(21));
	sync_word_wait(w, BIT(22));
}

/** @brief test gpio d02 d04 t23 t25 data and isr. */
ZTEST_F(dual_n32h7, test_gpio_d02_d04_t23_t25_data_and_isr)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(5);
	gpio_port_value_t val;
	struct n32h7_lock_token tok;

	sync_word_clear(w);
	sync_word_set(w, BIT(0));
	sync_word_wait(w, BIT(1));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	sync_word_set(w, BIT(2));
	sync_word_wait(w, BIT(3));

	for (int32_t i = 0; i < 300; i++) {
		zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
					      GPIO_OUTPUT |
					      ((i & 1) ? GPIO_OUTPUT_INIT_HIGH
						       : GPIO_OUTPUT_INIT_LOW)));
		zassert_equal((n32h7_gpioport_read_pod(GPIOA) & BIT(0)) != 0U,
			      (i & 1) != 0);
		zassert_ok(gpio_port_set_bits_raw(GPIOA_DEV, BIT(0)));
		zassert_ok(gpio_port_set_masked_raw(GPIOA_DEV, BIT(0), 0U));
		zassert_ok(gpio_port_toggle_bits(GPIOA_DEV, BIT(0)));
		zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(0)));
	}
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & BIT(0), 0U);
	sync_word_set(w, BIT(4));
	sync_word_wait(w, BIT(5));

	zassert_ok(n32h7_lock_acquire(&tok));
	sync_word_set(w, BIT(6));
	sync_word_wait(w, BIT(7));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(8));
	sync_word_wait(w, BIT(9));
	zassert_ok(gpio_port_get_raw(GPIOA_DEV, &val));
	zassert_equal(val & BIT(1), BIT(1));
	zassert_ok(gpio_port_clear_bits_raw(GPIOA_DEV, BIT(1)));
}

/** @brief test gpio d05 pin t19 t20 exti d02 d06. */
ZTEST_F(dual_n32h7, test_gpio_d05_pin_t19_t20_exti_d02_d06)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(2);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	pinctrl_soc_pin_t p;

	sync_word_clear(w);
	sync_word_set(w, BIT(31));
	sync_word_set(w, BIT(0));
	sync_word_wait(w, BIT(1));

	/* Shared AFIO ANAEN word: CM7 PA6, CM4 PA5. */
	p = dual_make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
			  N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);
	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	}
	sync_word_set(w, BIT(2));
	sync_word_wait(w, BIT(3));
	zassert_true((AFIO->ANAEN_CFG0 & BIT(8)) != 0U);
	zassert_true((AFIO->ANAEN_CFG0 & BIT(7)) != 0U);

	/* Shared AFIO HS/VREF/DS words: CM7 PD0, CM4 PD1. */
	p = dual_make_pin('D', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 4000U,
			  N32H7_PIN_F_HS_MODE, N32H7_SLEW_KEEP, true);
	for (int32_t i = 0; i < 200; i++) {
		zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
	}
	sync_word_set(w, BIT(4));
	sync_word_wait(w, BIT(5));
	zassert_true((AFIO->HSMODE_CFG[1] & BIT(0)) != 0U);
	zassert_true((AFIO->HSMODE_CFG[1] & BIT(1)) != 0U);
	zassert_true((AFIO->HSMODE_VREF_EN[0] & BIT(13)) != 0U);
	zassert_true((AFIO->HSMODE_VREF_EN[0] & BIT(14)) != 0U);

	/* Pin owner conflict: pinctrl on CM4 must fail while CM7 owns PA8. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 8,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
	sync_word_set(w, BIT(6));
	sync_word_wait(w, BIT(7));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 8, GPIO_DISCONNECTED));
	sync_word_set(w, BIT(8));
	sync_word_wait(w, BIT(9));

	/* EXTI-D02/D06: shared line 7, then per-core mask/disable semantics. */
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 7, GPIO_INPUT));
	zassert_ok(n32_exti_gpio_configure(7U, 0U, &cfg));
	sync_word_set(w, BIT(10));
	sync_word_wait(w, BIT(11));
	zassert_true((*n32h7_exti_imask(0) & BIT(7)) != 0U);
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) != 0U);
	sync_word_wait(w, BIT(12));
	zassert_true((*n32h7_exti_imask(0) & BIT(7)) != 0U);
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) != 0U);
	sync_word_set(w, BIT(13));
	sync_word_wait(w, BIT(14));
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) != 0U);
	zassert_ok(n32_exti_disable_line(7U));
	zassert_true((EXTI->RT_CFG[0] & BIT(7)) == 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(7)) == 0U);
	sync_word_set(w, BIT(15));
	sync_word_wait(w, BIT(16));
}

/** @brief test pm d01 d02 d03 clk d03 boot d03. */
ZTEST_F(dual_n32h7, test_pm_d01_d02_d03_clk_d03_boot_d03)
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

	/* PM-D01: lock failure must propagate and not set saved_valid. */
	zassert_ok(n32h7_lock_acquire(&tok));
	ctx.valid = true;
	zassert_equal(n32h7_gpioport_save(GPIOA, &ctx), -EDEADLK);
	zassert_false(ctx.valid);
	n32h7_lock_release(&tok);
	zassert_ok(n32h7_gpioport_save(GPIOA, &ctx));
	zassert_true(ctx.valid);
	zassert_ok(n32h7_gpioport_restore(GPIOA, &ctx));

	/* PM-D02/CLK-D03: per-core EN/LPEN refs and clock/PM concurrency. */
	zassert_ok(n32h7_gpioport_pm_get(10));
	zassert_ok(n32h7_gpioport_lp_get(10));
	zassert_true((*en_reg & BIT(en_id & 0x1FU)) != 0U);
	zassert_true((*lp_reg & BIT(lp_id & 0x1FU)) != 0U);
	sync_word_set(w, BIT(16));
	sync_word_wait(w, BIT(17));
	zassert_true((*en_reg & BIT(en_id & 0x1FU)) != 0U);
	zassert_true((*lp_reg & BIT(lp_id & 0x1FU)) != 0U);
	zassert_ok(n32h7_gpioport_lp_put(10));
	zassert_ok(n32h7_gpioport_pm_put(10));
	sync_word_set(w, BIT(18));
	sync_word_wait(w, BIT(19));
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
	sync_word_set(w, BIT(20));
	sync_word_wait(w, BIT(21));
}

/** @brief test exti d05 owner reset cleanup. */
ZTEST_F(dual_n32h7, test_exti_d05_owner_reset_cleanup)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(3);
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	uint8_t port = 0xFFU;

	sync_word_clear(w);
	sync_word_set(w, BIT(0));
	sync_word_wait(w, BIT(1));
	n32h7_lock_dcmu_notify_peer_reset();
	zassert_ok(n32_exti_gpio_configure(8U, 0U, &cfg));
	zassert_ok(n32_exti_gpio_get_source(8U, &port));
	zassert_equal(port, 0U);
	sync_word_set(w, BIT(2));
	sync_word_wait(w, BIT(3));
	zassert_ok(n32_exti_disable_line(8U));
	zassert_true((EXTI->RT_CFG[0] & BIT(8)) == 0U);
	sync_word_set(w, BIT(4));
	sync_word_wait(w, BIT(5));
}


static void cm7_isr_reconfig_fn(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	fixture_state->cm7_isr_reconfig_ret = gpio_pin_interrupt_configure(GPIOA_DEV, 2,
							    GPIO_INT_EDGE_RISING);
	k_sem_give(&fixture_state->cm7_isr_reconfig_sem);
}

/** @brief test exti d08 isr reconfigure. */
ZTEST_F(dual_n32h7, test_exti_d08_isr_reconfigure)
{
	volatile uint32_t *w = test_sync_word(5);
	struct n32h7_lock_token tok;

	zassert_ok(n32h7_lock_acquire(&tok));
	/* CM7 side: an ISR must not block on the global lock while a thread
	 * holds it; the same reconfigure succeeds once the thread releases.
	 */
	k_sem_reset(&fixture->cm7_isr_reconfig_sem);
	fixture->cm7_isr_reconfig_ret = 0x7FFFFFFF;
	k_timer_init(&fixture->cm7_isr_reconfig_timer, cm7_isr_reconfig_fn, NULL);
	k_timer_start(&fixture->cm7_isr_reconfig_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&fixture->cm7_isr_reconfig_sem, K_MSEC(1000)));
	zassert_equal(fixture->cm7_isr_reconfig_ret, -EBUSY);
	sync_word_set(w, BIT(10));
	sync_word_wait(w, BIT(11));
	n32h7_lock_release(&tok);
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2,
						GPIO_INT_EDGE_RISING));
	sync_word_set(w, BIT(12));
	sync_word_wait(w, BIT(13));
	zassert_ok(gpio_pin_interrupt_configure(GPIOA_DEV, 2, GPIO_INT_DISABLE));
}

/** @brief test exti d09 pend dual. */
ZTEST_F(dual_n32h7, test_exti_d09_pend_dual)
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

	*w &= ~GENMASK(27, 14);
	__DMB();
	irq_disable(irq);
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 5,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 6, GPIO_INPUT));
	zassert_ok(n32_exti_gpio_configure(6U, 0U, &cfg));
	zassert_ok(n32_exti_clear_pending(6U));
	zassert_true((*n32h7_exti_imask(0) & BIT(6)) != 0U);

	sync_word_set(w, BIT(14));
	sync_word_wait(w, BIT(15));

	/* SWIE is shared; both cores have line 6 unmasked. */
	zassert_ok(n32_exti_sw_interrupt(6U));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_true(pending);
	sync_word_set(w, BIT(16));
	sync_word_wait(w, BIT(17));

	zassert_ok(n32_exti_clear_pending(6U));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_false(pending);
	sync_word_set(w, BIT(18));
	sync_word_wait(w, BIT(19));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_false(pending);

	/* Real rising edge on PA6 via the PA5 loopback jumper. */
	zassert_ok(gpio_pin_set(GPIOA_DEV, 5, 1));
	k_msleep(2);
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_true(pending);
	sync_word_set(w, BIT(20));
	sync_word_wait(w, BIT(21));

	zassert_ok(n32_exti_clear_pending(6U));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_false(pending);
	sync_word_set(w, BIT(22));
	sync_word_wait(w, BIT(23));
	zassert_ok(n32_exti_is_pending(6U, &pending));
	zassert_false(pending);

	zassert_ok(n32_exti_disable_line(6U));
	sync_word_set(w, BIT(24));
	sync_word_wait(w, BIT(25));
	zassert_true((EXTI->RT_CFG[0] & BIT(6)) == 0U);
	zassert_true((EXTI->FT_CFG[0] & BIT(6)) == 0U);
	zassert_ok(n32_exti_clear_pending(6U));
	irq_enable(irq);
	zassert_ok(gpio_pin_set(GPIOA_DEV, 5, 0));
	k_msleep(2);
	zassert_ok(n32_exti_clear_pending(6U));
	sync_word_set(w, BIT(26));
	sync_word_wait(w, BIT(27));
	*w &= ~GENMASK(27, 14);
	__DMB();
}

/*
 * Additional coverage: LCK-T04/T11/T13/T15/T20/T21/T24, BOOT-D02, PM-D03.
 */

static K_THREAD_STACK_DEFINE(t04_s1, 1024);
static K_THREAD_STACK_DEFINE(t04_s2, 1024);

static void t04_worker(void *p1, void *p2, void *p3)
{
	struct n32h7_lock_token tok;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	if (n32h7_lock_acquire(&tok) == 0) {
		atomic_inc(&fixture_state->t04_done);
		n32h7_lock_release(&tok);
	}
}

/** @brief test lck t04 multi thread waiter. */
ZTEST_F(dual_n32h7, test_lck_t04_multi_thread_waiter)
{
	volatile uint32_t *w = test_sync_word(4);
	struct n32h7_lock_token tok;
	k_tid_t t1;
	k_tid_t t2;

	sync_word_clear(w);
	sync_word_set(w, BIT(16));
	sync_word_wait(w, BIT(0)); /* CM4 owns the lock */

	atomic_set(&fixture->t04_done, 0);
	t1 = k_thread_create(&fixture->t04_t1, t04_s1, K_THREAD_STACK_SIZEOF(t04_s1),
			     t04_worker, NULL, NULL, NULL,
			     K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	t2 = k_thread_create(&fixture->t04_t2, t04_s2, K_THREAD_STACK_SIZEOF(t04_s2),
			     t04_worker, NULL, NULL, NULL,
			     K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	k_msleep(20);
	zassert_equal(atomic_get(&fixture->t04_done), 0);

	sync_word_set(w, BIT(1)); /* tell CM4 to release */
	sync_word_wait(w, BIT(2));
	zassert_ok(k_thread_join(t1, K_MSEC(5000)));
	zassert_ok(k_thread_join(t2, K_MSEC(5000)));
	zassert_equal(atomic_get(&fixture->t04_done), 2);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_clear(w);
}

/** @brief test lck t11 txq backpressure. */
ZTEST_F(dual_n32h7, test_lck_t11_txq_backpressure)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	struct n32h7_lock_token tok;
	struct n32h7_lock_stats before, after;

	sync_word_clear(w);
	sync_word_set(w, BIT(17));
	sync_word_wait(w, BIT(3)); /* CM4 owns the lock */

	n32h7_lock_diag_get(&before);
	/* CM4 masks its DCMU IRQ while holding the lock, so BUSY replies
	 * cannot drain into its RX FIFO.  Inject enough REQ frames to fill
	 * the hardware RX path and overflow the depth-4 manager TXQ.
	 */
	for (uint32_t seq = 0x111U; seq <= 0x150U; seq++) {
		n32h7_lock_test_inject_rx((0U << 30) | (0U << 24) | seq);
	}
	k_msleep(20);
	n32h7_lock_diag_get(&after);
	zassert_true(after.txq_full > before.txq_full);
	zassert_true(after.protocol_errors > before.protocol_errors);
	/* With the depth-4 TXQ backed up behind a full hardware slot, the
	 * manager must enable the transmit-empty interrupt to drain the queue.
	 */
	zassert_true((DCMU->CTRL & DCMU_CTRL_TEIE3) != 0U);

	sync_word_set(w, BIT(4));
	sync_word_wait(w, BIT(5));
	for (int32_t i = 0; i < 200 && (DCMU->CTRL & DCMU_CTRL_TEIE3) != 0U; i++) {
		k_msleep(1);
	}
	zassert_equal((DCMU->CTRL & DCMU_CTRL_TEIE3), 0U);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_clear(w);
}

static K_THREAD_STACK_DEFINE(t13_s, 1024);

static void t13_waiter(void *p1, void *p2, void *p3)
{
	struct n32h7_lock_token tok;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	if (n32h7_lock_acquire(&tok) == 0) {
		atomic_inc(&fixture_state->t13_done);
		n32h7_lock_release(&tok);
	}
}

/** @brief test lck t13 t15 t24 peer reset waiter. */
ZTEST_F(dual_n32h7, test_lck_t13_t15_t24_peer_reset_waiter)
{
	volatile uint32_t *w = test_sync_word(4);
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	struct n32h7_lock_token tok;
	uint32_t generation;
	k_tid_t t1;

	sync_word_clear(w);
	sync_word_set(w, BIT(18));
	sync_word_wait(w, BIT(6)); /* CM4 owns the lock */

	atomic_set(&fixture->t13_done, 0);
	t1 = k_thread_create(&fixture->t13_t, t13_s, K_THREAD_STACK_SIZEOF(t13_s),
			     t13_waiter, NULL, NULL, NULL,
			     K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	k_msleep(20);

	generation = shared->reset_generation;
	n32h7_lock_dcmu_notify_peer_reset();
	zassert_equal(shared->reset_generation, generation + 1U);
	/* Every peer ownership/valid row must be cleared on peer reset. */
	for (uint32_t i = 0U; i < N32H7_EXTI_OWNER_ROW_WORDS; i++) {
		zassert_equal(shared->exti_owner[1][i], 0U);
	}
	for (uint32_t i = 0U; i < N32H7_EXTI_CFG_ROW_WORDS; i++) {
		zassert_equal(shared->exti_owner_cfg[1][i], 0U);
	}
	for (uint32_t i = 0U; i < N32H7_VALID_ROW_WORDS; i++) {
		zassert_equal(shared->exti_owner_valid[1][i], 0U);
		zassert_equal(shared->gpio_pin_owner_valid[1][i], 0U);
	}
	for (uint32_t i = 0U; i < N32H7_GPIO_PIN_OWNER_ROW_WORDS; i++) {
		zassert_equal(shared->gpio_pin_owner[1][i], 0U);
	}
	zassert_equal((DCMU->CTRL & DCMU_CTRL_TEIE3), 0U);

	zassert_ok(k_thread_join(t1, K_MSEC(5000)));
	zassert_equal(atomic_get(&fixture->t13_done), 1);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);

	sync_word_set(w, BIT(7)); /* let CM4 re-handshake and recover */
	sync_word_wait(w, BIT(8));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_clear(w);
}

/** @brief test boot d02 version failfast. */
ZTEST_F(dual_n32h7, test_boot_d02_version_failfast)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	uint32_t saved_version;
	uint32_t saved_state;

	sync_word_clear(w);
	sync_word_set(w, BIT(19));
	sync_word_wait(w, BIT(9));

	saved_version = shared->version;
	saved_state = shared->cm4_state;
	shared->version = 2U;
	__DMB();
	zassert_false(n32h7_shared_cm7_is_ready());
	n32h7_shared_mark_cm4_error();
	zassert_equal(shared->version, 2U);
	zassert_equal(shared->cm4_state, saved_state);
	shared->version = saved_version;
	__DMB();
	zassert_true(n32h7_shared_cm7_is_ready());

	sync_word_set(w, BIT(10));
	sync_word_wait(w, BIT(11));
	sync_word_clear(w);
}

/** @brief test pm d03 quiesce suspended clock. */
ZTEST_F(dual_n32h7, test_pm_d03_quiesce_suspended_clock)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	struct n32h7_lock_token tok;
	int32_t qret = -EBUSY;

	sync_word_clear(w);
	sync_word_set(w, BIT(20));
	sync_word_wait(w, BIT(12));

	for (int32_t i = 0; i < 100; i++) {
		qret = n32h7_lock_quiesce();
		if (qret == 0) {
			break;
		}
		k_msleep(1);
	}
	zassert_equal(qret, 0);
	zassert_ok(n32h7_lock_acquire(&tok));
	zassert_equal(n32h7_lock_quiesce(), -EBUSY);
	n32h7_lock_release(&tok);
	zassert_true((RCC->CFG4 & (RCC_CFG4_DCMUM7CLKEN |
				   RCC_CFG4_DCMUM4CLKEN)) ==
		     (RCC_CFG4_DCMUM7CLKEN | RCC_CFG4_DCMUM4CLKEN));

	n32h7_lock_dcmu_set_mgr_suspended(true);
	zassert_equal(shared->lock_mgr_suspended, 1U);
	sync_word_set(w, BIT(13));
	sync_word_wait(w, BIT(14));
	n32h7_lock_dcmu_set_mgr_suspended(false);
	zassert_equal(shared->lock_mgr_suspended, 0U);
	sync_word_set(w, BIT(15));
	sync_word_wait(w, BIT(22));
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_clear(w);
}

/** @brief test lck t21 latency. */
ZTEST_F(dual_n32h7, test_lck_t21_latency)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(4);
	struct n32h7_lock_token tok;
	uint32_t max_cycles = 0U;
	uint64_t sum_cycles = 0U;

	sync_word_clear(w);
	sync_word_set(w, BIT(21));
	sync_word_wait(w, BIT(23)); /* CM4 finished its measurement */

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
	TC_PRINT("CM7 lock latency max=%u avg=%u cycles\n", max_cycles,
		 (uint32_t)(sum_cycles / 100U));
	zassert_true(max_cycles < 4U * 1000U * 1000U);

	sync_word_set(w, BIT(24));
	sync_word_wait(w, BIT(25));
	sync_word_clear(w);
}

static K_THREAD_STACK_DEFINE(t20_s1, 1024);
static K_THREAD_STACK_DEFINE(t20_s2, 1024);

static void t20_timer_fn(struct k_timer *timer)
{
	struct n32h7_lock_token tok;

	ARG_UNUSED(timer);
	if (n32h7_lock_try_acquire(&tok) == 0) {
		n32h7_lock_release(&tok);
		atomic_inc(&fixture_state->t20_ops);
	}
}

static void t20_worker(void *p1, void *p2, void *p3)
{
	uint8_t pin = (uint8_t)(uintptr_t)p1;
	uint16_t line = (uint16_t)(uintptr_t)p2;
	struct n32_exti_line_config cfg = {
		.trigger = N32_EXTI_TRIG_RISING,
		.interrupt_enable = true,
		.event_enable = false,
	};
	struct n32h7_lock_token tok;

	ARG_UNUSED(p3);
	for (int32_t i = 0; i < 100; i++) {
		zassert_ok(gpio_pin_configure(GPIOB_DEV, pin, GPIO_INPUT));
		zassert_ok(gpio_pin_configure(GPIOB_DEV, pin,
					      GPIO_OUTPUT | GPIO_OUTPUT_INIT_HIGH));
		zassert_ok(gpio_port_set_masked_raw(GPIOB_DEV, BIT(pin), BIT(pin)));
		zassert_ok(gpio_port_toggle_bits(GPIOB_DEV, BIT(pin)));
		zassert_ok(clock_control_on(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOB));
		zassert_ok(clock_control_off(RCC_DEV,
			(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_GPIOB));
		zassert_ok(n32_exti_gpio_configure(line, 1U, &cfg));
		zassert_ok(n32_exti_disable_line(line));
		if (n32h7_lock_acquire(&tok) == 0) {
			atomic_inc(&fixture_state->t20_ops);
			n32h7_lock_release(&tok);
		}
	}
}

/** @brief test lck t20 lock order stress. */
ZTEST_F(dual_n32h7, test_lck_t20_lock_order_stress)
{
	struct n32h7_lock_token tok;
	k_tid_t t1;
	k_tid_t t2;

	atomic_set(&fixture->t20_ops, 0);
	k_timer_init(&fixture->t20_timer, t20_timer_fn, NULL);
	k_timer_start(&fixture->t20_timer, K_MSEC(1), K_MSEC(1));
	t1 = k_thread_create(&fixture->t20_t1, t20_s1, K_THREAD_STACK_SIZEOF(t20_s1),
			     t20_worker, (void *)(uintptr_t)10U,
			     (void *)(uintptr_t)10U, NULL,
			     K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	t2 = k_thread_create(&fixture->t20_t2, t20_s2, K_THREAD_STACK_SIZEOF(t20_s2),
			     t20_worker, (void *)(uintptr_t)11U,
			     (void *)(uintptr_t)11U, NULL,
			     K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	zassert_ok(k_thread_join(t1, K_MSEC(15000)));
	zassert_ok(k_thread_join(t2, K_MSEC(15000)));
	k_timer_stop(&fixture->t20_timer);
	zassert_true(atomic_get(&fixture->t20_ops) > 0);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	zassert_ok(n32_exti_disable_line(10U));
	zassert_ok(n32_exti_disable_line(11U));
}

/*
 * LCK-T20/Q-D6 long mixed-load stress: both cores run GPIO/EXTI/pinctrl
 * configure paths, clock/PM references, channel 3 lock and application mbox
 * channels 0-2 concurrently while an ISR probes try_acquire latency.
 */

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
			uint32_t payload = 0x53545200U | (i & 0xFFU);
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
ZTEST_F(dual_n32h7, test_lck_t20_long_stress)
{
	volatile uint32_t *w = test_sync();
	struct n32h7_lock_stats before, after;
	struct n32h7_lock_token tok;
	size_t unused_main = 0U;
	size_t unused_worker = 0U;
	uint32_t rx_before;
	uint32_t elapsed_ms;
	int64_t t_start;
	k_tid_t tid;
	int32_t qret = -EBUSY;

	*w &= ~GENMASK(3, 0);
	__DMB();
	for (uint32_t ch = 0U; ch < 3U; ch++) {
		int32_t ret;

		zassert_ok(mbox_register_callback(MBOX_DEV, ch, mbox_cb, NULL));
		ret = mbox_set_enabled(MBOX_DEV, ch, true);
		zassert_true(ret == 0 || ret == -EALREADY);
	}
	zassert_ok(gpio_pin_configure(GPIOA_DEV, 0,
				      GPIO_OUTPUT | GPIO_OUTPUT_INIT_LOW));

	n32h7_lock_diag_get(&before);
	rx_before = fixture->mbox_rx_count;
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

	sync_word_set(w, BIT(0));
	stress_sync_wait(w, BIT(1));

	k_timer_init(&fixture->stress_timer, stress_timer_fn, NULL);
	k_timer_start(&fixture->stress_timer, K_MSEC(5), K_MSEC(5));
	k_timer_init(&fixture->stress_hb_timer, stress_hb_fn, NULL);
	k_timer_start(&fixture->stress_hb_timer, K_MSEC(200), K_MSEC(200));
	tid = k_thread_create(&fixture->stress_thread, stress_stack,
			      K_THREAD_STACK_SIZEOF(stress_stack),
			      stress_worker, (void *)(uintptr_t)0U,
			      (void *)(uintptr_t)10U, NULL,
			      K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
	t_start = k_uptime_get();
	k_msleep(STRESS_DURATION_MS);
	fixture->stress_stop = true;
	k_timer_stop(&fixture->stress_hb_timer);
	zassert_ok(k_thread_join(tid, K_MSEC(30000)));
	k_timer_stop(&fixture->stress_timer);
	k_msleep(20);

	sync_word_set(w, BIT(2));
	stress_sync_wait(w, BIT(3));
	elapsed_ms = (uint32_t)(k_uptime_get() - t_start);

	n32h7_lock_diag_get(&after);
	zassert_ok(k_thread_stack_space_get(k_current_get(), &unused_main));
	zassert_ok(k_thread_stack_space_get(&fixture->stress_thread, &unused_worker));
	TC_PRINT("CM7 stress elapsed_ms=%u ops=%u mbox_sent=%u mbox_busy=%u acq_delta=%u "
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
		 fixture->mbox_rx_count - rx_before,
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
	zassert_true(fixture->mbox_rx_count > rx_before);
	zassert_true(unused_main > 0U && unused_worker > 0U);

	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	for (int32_t i = 0; i < 200; i++) {
		qret = n32h7_lock_quiesce();
		if (qret == 0) {
			break;
		}
		k_msleep(1);
	}
	zassert_equal(qret, 0);
	*w &= ~GENMASK(3, 0);
	__DMB();
}


/** @brief test lck t08 duplicate req and duplicate release. */
ZTEST_F(dual_n32h7, test_lck_t08_duplicate_req_release)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(0);
	volatile uint32_t *data = test_sync_word(5);
	struct n32h7_lock_stats before, after;
	struct n32h7_lock_token tok;
	uint32_t seq;
	const uint32_t mask = GENMASK(15, 8);

	*w &= ~mask;
	__DMB();
	*data = 0U;
	__DMB();
	sync_word_set(w, BIT(8));
	sync_word_wait(w, BIT(9)); /* CM4 owns the lock and published seq */

	seq = *data;
	zassert_true(seq != 0U);
	n32h7_lock_diag_get(&before);
	/* A duplicate REQ for the owned sequence is classified, not granted. */
	n32h7_lock_test_inject_rx((0U << 30) | (0U << 24) | (seq & 0xFFFFFFU));
	/* First matching RELEASE frees the owner; the duplicate is stale. */
	n32h7_lock_test_inject_rx((2U << 30) | (0U << 24) | (seq & 0xFFFFFFU));
	n32h7_lock_test_inject_rx((2U << 30) | (0U << 24) | (seq & 0xFFFFFFU));
	n32h7_lock_diag_get(&after);
	zassert_true(after.duplicate_req > before.duplicate_req);
	zassert_true(after.stale_release >= before.stale_release + 1U);

	sync_word_set(w, BIT(10)); /* let CM4 release its locally held token */
	sync_word_wait(w, BIT(11)); /* CM4 sent the real RELEASE frame */
	for (int32_t i = 0; i < 200; i++) {
		n32h7_lock_diag_get(&after);
		if (after.stale_release >= before.stale_release + 2U) {
			break;
		}
		k_msleep(1);
	}
	zassert_true(after.stale_release >= before.stale_release + 2U);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);

	sync_word_set(w, BIT(12));
	sync_word_wait(w, BIT(13)); /* CM4 reacquired and released cleanly */
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	*w &= ~mask;
	*data = 0U;
	__DMB();
}

/** @brief test lck t08 gpif3 w1c. */
ZTEST_F(dual_n32h7, test_lck_t08_gpif3_w1c)
{
	ARG_UNUSED(fixture);
	volatile uint32_t *w = test_sync_word(0);
	struct n32h7_lock_token tok;
	const uint32_t mask = GENMASK(31, 16);
	bool seen;
	bool cleared;

	*w &= ~mask;
	__DMB();
	DCMU->STS = DCMU_STS_GPIF3; /* clear any stale local GPIF3 */
	__DMB();

	zassert_ok(n32h7_lock_acquire(&tok));
	sync_word_set(w, BIT(16)); /* CM7 owns the lock */
	/* Request GPI3 on CM4; its GPIF3 must be cleared when GRANT arrives. */
	DCMU->CTRL |= DCMU_CTRL_GPIR3;
	__DMB();
	sync_word_set(w, BIT(18));
	sync_word_wait(w, BIT(19)); /* CM4 observed GPIF3 set and will acquire */
	k_msleep(20);
	n32h7_lock_release(&tok); /* GRANT frame clears CM4 GPIF3 in its ISR */
	sync_word_wait(w, BIT(20)); /* CM4 acquired and saw GPIF3 cleared */

	/* Reverse direction: CM4 requests GPI3 on CM7, then sends RELEASE. */
	sync_word_wait(w, BIT(21));
	seen = false;
	for (int32_t i = 0; i < 200; i++) {
		if ((DCMU->STS & DCMU_STS_GPIF3) != 0U) {
			seen = true;
			break;
		}
		k_msleep(1);
	}
	zassert_true(seen);
	sync_word_set(w, BIT(22));
	sync_word_wait(w, BIT(23)); /* CM4 released; RELEASE frame arrives */
	cleared = false;
	for (int32_t i = 0; i < 200; i++) {
		if ((DCMU->STS & DCMU_STS_GPIF3) == 0U) {
			cleared = true;
			break;
		}
		k_msleep(1);
	}
	zassert_true(cleared);
	zassert_ok(n32h7_lock_acquire(&tok));
	n32h7_lock_release(&tok);
	sync_word_set(w, BIT(24));
	sync_word_wait(w, BIT(25));
	*w &= ~mask;
	__DMB();
}
