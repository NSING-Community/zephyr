/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/ztest.h>
#include <n32h7_gpioport_pure.h>
#include <n32h7_exti_table_pure.h>
#include <n32h7_lock_pure.h>

#define PINMUX_INPUT(pin) N32H7_PINMUX_NO_AF('A', (pin), N32H7_PIN_INPUT, N32H7_PULL_NONE)

/** @brief ANAEN descriptor table count and _C pin entries. */
ZTEST(n32h7_gpio_exti, test_anaen_table)
{
	const struct n32h7_anaen_desc *d;
	uint32_t count = 0U;

	for (uint8_t port = 0U; port < N32H7_GPIO_PORT_COUNT; port++) {
		for (uint8_t pin = 0U; pin < N32H7_GPIO_PINS_MAX; pin++) {
			d = n32h7_gpioport_anaen_pure(port, pin);
			if (d != NULL) {
				count++;
				zassert_true(d->reg_plus1 >= 1U && d->reg_plus1 <= 7U);
				zassert_true(d->bit < 32U);
			}
		}
	}
	zassert_equal(count, 43U);

	d = n32h7_gpioport_anaen_pure(0U, 0U);
	zassert_not_null(d);
	zassert_equal(d->reg_plus1, 1U);
	zassert_equal(d->bit, 1U);
	zassert_equal(d->cbit_plus1, 1U);

	d = n32h7_gpioport_anaen_pure(0U, 1U);
	zassert_not_null(d);
	zassert_equal(d->reg_plus1, 1U);
	zassert_equal(d->bit, 3U);
	zassert_equal(d->cbit_plus1, 3U);

	d = n32h7_gpioport_anaen_pure(2U, 2U);
	zassert_not_null(d);
	zassert_equal(d->reg_plus1, 3U);
	zassert_equal(d->bit, 2U);
	zassert_equal(d->cbit_plus1, 4U);

	d = n32h7_gpioport_anaen_pure(2U, 3U);
	zassert_not_null(d);
	zassert_equal(d->reg_plus1, 3U);
	zassert_equal(d->bit, 4U);
	zassert_equal(d->cbit_plus1, 6U);

	zassert_is_null(n32h7_gpioport_anaen_pure(0U, 8U));
	zassert_is_null(n32h7_gpioport_anaen_pure(11U, 0U));
	zassert_is_null(n32h7_gpioport_anaen_pure(0U, 16U));
}

/** @brief HS pad index table ordering and range. */
ZTEST(n32h7_gpio_exti, test_hs_table)
{
	uint32_t count = 0U;
	bool seen[73] = { false };

	for (uint8_t port = 0U; port < N32H7_GPIO_PORT_COUNT; port++) {
		for (uint8_t pin = 0U; pin < N32H7_GPIO_PINS_MAX; pin++) {
			int32_t idx = n32h7_gpioport_hs_index_pure(port, pin);

			if (idx >= 0) {
				zassert_true(idx >= 0 && idx < 73);
				zassert_false(seen[idx]);
				seen[idx] = true;
				count++;
			}
		}
	}
	zassert_equal(count, 73U);
	for (size_t i = 0U; i < ARRAY_SIZE(seen); i++) {
		zassert_true(seen[i]);
	}
	zassert_equal(n32h7_gpioport_hs_index_pure(0U, 4U), 0);
	zassert_equal(n32h7_gpioport_hs_index_pure(0U, 5U), 1);
	zassert_equal(n32h7_gpioport_hs_index_pure(1U, 5U), 3);
	zassert_equal(n32h7_gpioport_hs_index_pure(2U, 0U), 7);
	zassert_equal(n32h7_gpioport_hs_index_pure(3U, 0U), 13);
	zassert_equal(n32h7_gpioport_hs_index_pure(8U, 10U), 72);
	zassert_equal(n32h7_gpioport_hs_index_pure(0U, 0U), -1);
	zassert_equal(n32h7_gpioport_hs_index_pure(10U, 7U), -1);
}

/** @brief HS, 5 V and 3.3 V pad classification counts. */
ZTEST(n32h7_gpio_exti, test_pad_type_counts)
{
	uint32_t hs = 0U;
	uint32_t v5 = 0U;
	uint32_t v33 = 0U;

	for (uint8_t port = 0U; port < N32H7_GPIO_PORT_COUNT; port++) {
		for (uint8_t pin = 0U; pin < n32h7_gpioport_pin_count_pure(port); pin++) {
			switch (n32h7_gpioport_pad_type_pure(port, pin)) {
			case N32H7_PAD_HS:
				hs++;
				break;
			case N32H7_PAD_5V:
				v5++;
				break;
			case N32H7_PAD_3V3:
				v33++;
				break;
			default:
				zassert_unreachable("invalid pad type");
			}
		}
	}
	zassert_equal(hs, 73U);
	zassert_equal(v5, 42U);
	zassert_equal(v33, 53U);
	zassert_equal(n32h7_gpioport_pad_type_pure(0U, 4U), N32H7_PAD_HS);
	zassert_equal(n32h7_gpioport_pad_type_pure(1U, 3U), N32H7_PAD_5V);
	zassert_equal(n32h7_gpioport_pad_type_pure(0U, 0U), N32H7_PAD_3V3);
	zassert_equal(n32h7_gpioport_pad_type_pure(10U, 7U), N32H7_PAD_3V3);
	zassert_equal(n32h7_gpioport_pad_type_pure(11U, 0U), N32H7_PAD_3V3);
	zassert_equal(n32h7_gpioport_pad_type_pure(0U, 16U), N32H7_PAD_3V3);
}

/** @brief Drive-strength encoding matrix and invalid values. */
ZTEST(n32h7_gpio_exti, test_ds_encode_matrix)
{
	static const struct {
		enum n32h7_pad_type pad;
		uint16_t ua;
		uint8_t ds;
		bool dsn;
		bool dsp;
	} legal[] = {
		{ N32H7_PAD_3V3, 2000U, 0U, false, false },
		{ N32H7_PAD_3V3, 8000U, 1U, false, false },
		{ N32H7_PAD_3V3, 4000U, 2U, false, false },
		{ N32H7_PAD_3V3, 12000U, 3U, false, false },
		{ N32H7_PAD_5V, 1000U, 0U, false, false },
		{ N32H7_PAD_5V, 4000U, 1U, false, false },
		{ N32H7_PAD_5V, 2000U, 2U, false, false },
		{ N32H7_PAD_5V, 6000U, 3U, false, false },
		{ N32H7_PAD_HS, 1000U, 0U, false, false },
		{ N32H7_PAD_HS, 2000U, 0U, true, true },
		{ N32H7_PAD_HS, 8000U, 1U, false, false },
		{ N32H7_PAD_HS, 4000U, 2U, false, false },
		{ N32H7_PAD_HS, 5000U, 2U, true, true },
		{ N32H7_PAD_HS, 12000U, 3U, false, false },
	};
	uint8_t ds = 0U;
	bool dsn = false;
	bool dsp = false;

	for (size_t i = 0U; i < ARRAY_SIZE(legal); i++) {
		zassert_ok(n32h7_gpioport_ds_encode_pure(legal[i].pad, legal[i].ua,
							 &ds, &dsn, &dsp));
		zassert_equal(ds, legal[i].ds);
		zassert_equal(dsn, legal[i].dsn);
		zassert_equal(dsp, legal[i].dsp);
	}
	zassert_equal(n32h7_gpioport_ds_encode_pure(N32H7_PAD_3V3, 7000U, &ds, &dsn, &dsp),
		      -EINVAL);
	zassert_equal(n32h7_gpioport_ds_encode_pure(N32H7_PAD_5V, 8000U, &ds, &dsn, &dsp),
		      -EINVAL);
	zassert_equal(n32h7_gpioport_ds_encode_pure(N32H7_PAD_HS, 6000U, &ds, &dsn, &dsp),
		      -EINVAL);
	zassert_equal(n32h7_gpioport_ds_encode_pure(N32H7_PAD_HS, 1000U, NULL, &dsn, &dsp),
		      -EINVAL);
	zassert_equal(n32h7_gpioport_ds_encode_pure((enum n32h7_pad_type)99, 1000U,
						   &ds, &dsn, &dsp), -EINVAL);
}

/** @brief Pin configuration validation range, flags and errors. */
ZTEST(n32h7_gpio_exti, test_validate_pin_pure)
{
	uint32_t in = N32H7_PINMUX_NO_AF('A', 0U, N32H7_PIN_INPUT, N32H7_PULL_NONE);
	uint32_t out = N32H7_PINMUX_NO_AF('A', 0U, N32H7_PIN_OUTPUT, N32H7_PULL_NONE) |
		       N32H7_PIN_OUTPUT_VALID | N32H7_PIN_OUTPUT_HIGH;
	uint32_t af = N32H7_PINMUX('A', 0U, 1U, N32H7_PIN_AF, N32H7_PULL_NONE);
	uint32_t analog = N32H7_PINMUX_NO_AF('A', 0U, N32H7_PIN_ANALOG, N32H7_PULL_NONE);

	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, in, 0U, 0U, N32H7_SLEW_KEEP));
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, out, 4000U, 0U, N32H7_SLEW_FAST));
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, af, 0U, 0U, N32H7_SLEW_SLOW));
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 0U, 0U, N32H7_SLEW_KEEP));
	zassert_ok(n32h7_gpioport_validate_pin_pure(10U, 7U,
						    N32H7_PINMUX_NO_AF('K', 7U, N32H7_PIN_INPUT,
								       N32H7_PULL_NONE),
						    0U, 0U, N32H7_SLEW_KEEP));

	/* Range and reserved bit checks. */
	zassert_equal(n32h7_gpioport_validate_pin_pure(11U, 0U, in, 0U, 0U, N32H7_SLEW_KEEP),
		      -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(10U, 8U, in, 0U, 0U, N32H7_SLEW_KEEP),
		      -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 16U, in, 0U, 0U, N32H7_SLEW_KEEP),
		      -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in | BIT(27), 0U, 0U,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in | BIT(31), 0U, 0U,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in, 0U,
						       N32H7_PIN_F_DRIVE_CONFLICT,
						       N32H7_SLEW_KEEP), -EINVAL);

	/* Mode/pull/flag combinations. */
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U,
						       N32H7_PINMUX_NO_AF('A', 0U,
									  N32H7_PIN_INPUT, 3U),
						       0U, 0U, N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, analog | N32H7_PIN_AF_EN,
						       0U, 0U, N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U,
						       N32H7_PINMUX_NO_AF('A', 0U,
									  N32H7_PIN_AF,
									  N32H7_PULL_NONE),
						       0U, 0U, N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in | N32H7_PIN_OUTPUT_VALID,
						       0U, 0U, N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U,
						       N32H7_PINMUX_NO_AF('A', 0U,
									  N32H7_PIN_OUTPUT,
									  N32H7_PULL_NONE) |
						       N32H7_PIN_OUTPUT_HIGH,
						       0U, 0U, N32H7_SLEW_KEEP), -EINVAL);
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, in | N32H7_PIN_AF_EN,
						    0U, 0U, N32H7_SLEW_KEEP));
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, out | N32H7_PIN_AF_EN,
						       0U, 0U, N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in | N32H7_PIN_OPEN_DRAIN,
						       0U, 0U, N32H7_SLEW_KEEP), -EINVAL);
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, out | N32H7_PIN_OPEN_DRAIN,
						    0U, 0U, N32H7_SLEW_KEEP));

	/* HS flags: only HS pads; HS_VREF_DIS needs HS_MODE; mutually exclusive. */
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in, 0U,
						       N32H7_PIN_F_HS_MODE,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 4U,
						    N32H7_PINMUX_NO_AF('A', 4U,
								       N32H7_PIN_INPUT,
								       N32H7_PULL_NONE),
						    0U, N32H7_PIN_F_HS_MODE,
						    N32H7_SLEW_KEEP));
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 4U,
						    N32H7_PINMUX_NO_AF('A', 4U,
								       N32H7_PIN_INPUT,
								       N32H7_PULL_NONE),
						    0U, N32H7_PIN_F_HS_MODE |
						    N32H7_PIN_F_HS_VREF_DIS,
						    N32H7_SLEW_KEEP));
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 4U,
						       N32H7_PINMUX_NO_AF('A', 4U,
									  N32H7_PIN_INPUT,
									  N32H7_PULL_NONE),
						       0U, N32H7_PIN_F_HS_VREF_DIS,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 4U,
						       N32H7_PINMUX_NO_AF('A', 4U,
									  N32H7_PIN_INPUT,
									  N32H7_PULL_NONE),
						       0U, N32H7_PIN_F_HS_MODE |
						       N32H7_PIN_F_HS_MODE_DIS,
						       N32H7_SLEW_KEEP), -EINVAL);

	/* ANAEN flags: analog only, _C only on PA0/PA1/PC2/PC3. */
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in, 0U,
						       N32H7_PIN_F_ANALOG_CH,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 0U,
						    N32H7_PIN_F_ANALOG_CH,
						    N32H7_SLEW_KEEP));
	zassert_ok(n32h7_gpioport_validate_pin_pure(2U, 2U,
						    N32H7_PINMUX_NO_AF('C', 2U,
								       N32H7_PIN_ANALOG,
								       N32H7_PULL_NONE),
						    0U, N32H7_PIN_F_ANALOG_CH |
						    N32H7_PIN_F_ANALOG_CH_C,
						    N32H7_SLEW_KEEP));
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 2U, analog, 0U,
						       N32H7_PIN_F_ANALOG_CH_C,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 0U,
						       N32H7_PIN_F_ANALOG_CH_DIS |
						       N32H7_PIN_F_ANALOG_CH,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 0U,
						    N32H7_PIN_F_ANALOG_CH_DIS,
						    N32H7_SLEW_KEEP));

	/* Drive strength and slew validation. */
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in, 7000U, 0U,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 4U, in, 6000U, 0U,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 4U, in, 5000U, 0U,
						    N32H7_SLEW_KEEP));
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in, 0U, 0U, 2U),
		      -EINVAL);

	/* DISCONNECTED requires analog/no pull/no drive/no flags. */
	zassert_ok(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 0U,
						    N32H7_PIN_F_DISCONNECTED,
						    N32H7_SLEW_KEEP));
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, in, 0U,
						       N32H7_PIN_F_DISCONNECTED,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 2000U,
						       N32H7_PIN_F_DISCONNECTED,
						       N32H7_SLEW_KEEP), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 0U,
						       N32H7_PIN_F_DISCONNECTED,
						       N32H7_SLEW_FAST), -EINVAL);
	zassert_equal(n32h7_gpioport_validate_pin_pure(0U, 0U, analog, 0U,
						       N32H7_PIN_F_DISCONNECTED |
						       N32H7_PIN_F_ANALOG_CH,
						       N32H7_SLEW_KEEP), -EINVAL);
}

/** @brief EXTI line table counts, kinds and representative entries. */
ZTEST(n32h7_gpio_exti, test_exti_line_table)
{
	const struct n32_exti_line_info *info;
	uint32_t cfg = 0U;
	uint32_t dir = 0U;
	uint32_t rsv = 0U;

	for (uint16_t line = 0U; line < N32_EXTI_NUM_LINES; line++) {
		info = n32h7_exti_line_info_get_pure(line);
		zassert_not_null(info);
		switch (info->kind) {
		case N32_EXTI_LINE_CONFIGURABLE:
			cfg++;
			zassert_true(info->reg_bit < 64U);
			break;
		case N32_EXTI_LINE_DIRECT:
			dir++;
			zassert_true(info->reg_bit < 64U);
			break;
		case N32_EXTI_LINE_RESERVED:
			rsv++;
			zassert_equal(info->reg_bit, 0xFFU);
			break;
		default:
			zassert_unreachable("invalid EXTI line kind");
		}
		zassert_not_null(info->name);
	}
	zassert_equal(cfg, 46U);
	zassert_equal(dir, 14U);
	zassert_equal(rsv, 31U);
	zassert_is_null(n32h7_exti_line_info_get_pure(N32_EXTI_NUM_LINES));

	info = n32h7_exti_line_info_get_pure(0U);
	zassert_equal(info->kind, N32_EXTI_LINE_CONFIGURABLE);
	zassert_equal(info->reg_bit, 0U);
	zassert_equal(info->gpio, 1U);
	zassert_equal(info->nvic_connected, 1U);
	zassert_equal(info->irq, 5);
	zassert_str_equal(info->name, "EXTI0");
	zassert_equal(info->irq_core, N32_EXTI_CORE_EITHER);

	info = n32h7_exti_line_info_get_pure(16U);
	zassert_equal(info->kind, N32_EXTI_LINE_CONFIGURABLE);
	zassert_equal(info->gpio, 0U);
	zassert_equal(info->irq, 1);
	zassert_str_equal(info->name, "PVD");

	info = n32h7_exti_line_info_get_pure(24U);
	zassert_equal(info->kind, N32_EXTI_LINE_DIRECT);
	zassert_equal(info->reg_bit, 0U);
	zassert_equal(info->irq, 135);
	zassert_str_equal(info->name, "SDMMC1");

	info = n32h7_exti_line_info_get_pure(26U);
	zassert_equal(info->kind, N32_EXTI_LINE_RESERVED);
	zassert_equal(info->irq, -1);
	zassert_str_equal(info->name, "reserved");

	info = n32h7_exti_line_info_get_pure(51U);
	zassert_equal(info->kind, N32_EXTI_LINE_DIRECT);
	zassert_equal(info->wakeup, N32_EXTI_WAKE_CM7);
	zassert_equal(info->irq_core, N32_EXTI_CORE_CM7);
	zassert_equal(info->irq, 177);
	zassert_str_equal(info->name, "DCMUA");

	info = n32h7_exti_line_info_get_pure(54U);
	zassert_equal(info->wakeup, N32_EXTI_WAKE_CM4);
	zassert_equal(info->irq_core, N32_EXTI_CORE_CM4);
	zassert_str_equal(info->name, "DCMUB");

	info = n32h7_exti_line_info_get_pure(90U);
	zassert_equal(info->kind, N32_EXTI_LINE_RESERVED);
}


/** @brief Lock message packing and TXQ queue operations. */
ZTEST(n32h7_gpio_exti, test_lock_msg_and_txq)
{
	struct n32h7_lock_txq q = {0};
	uint32_t m;

	zassert_equal(n32h7_lock_msg_pack(N32H7_LOCK_MSG_REQ, 0U, 0x123456U),
		      (0U << 30) | (0U << 24) | 0x123456U);
	zassert_equal(n32h7_lock_msg_pack(N32H7_LOCK_MSG_GRANT, 0U, 0xABCDEFU),
		      (1U << 30) | 0xABCDEFU);
	zassert_equal(n32h7_lock_msg_pack(N32H7_LOCK_MSG_REL, 0U, 0x42U),
		      (2U << 30) | 0x42U);
	zassert_equal(n32h7_lock_msg_pack(N32H7_LOCK_MSG_BUSY, 0U, 0xFFFFFFU),
		      (3U << 30) | 0xFFFFFFU);
	m = n32h7_lock_msg_pack(N32H7_LOCK_MSG_REQ, 0U, 0x123456U);
	zassert_equal(n32h7_lock_msg_type(m), N32H7_LOCK_MSG_REQ);
	zassert_equal(n32h7_lock_msg_lock(m), 0U);
	zassert_equal(n32h7_lock_msg_seq(m), 0x123456U);
	m = n32h7_lock_msg_pack(N32H7_LOCK_MSG_BUSY, 0x3FU, 0U);
	zassert_equal(n32h7_lock_msg_lock(m), 0x3FU);
	zassert_equal(n32h7_lock_msg_seq(m), 0U);

	n32h7_lock_txq_clear_pure(&q);
	zassert_equal(q.count, 0U);
	for (uint32_t i = 0U; i < N32H7_LOCK_TXQ_DEPTH; i++) {
		zassert_true(n32h7_lock_txq_push_pure(
			&q, n32h7_lock_msg_pack(N32H7_LOCK_MSG_BUSY, 0U,
						0x100U + i)));
	}
	zassert_equal(q.count, N32H7_LOCK_TXQ_DEPTH);
	zassert_false(n32h7_lock_txq_push_pure(&q, 0xDEADBEEFU));
	n32h7_lock_txq_pop_pure(&q);
	zassert_equal(q.count, N32H7_LOCK_TXQ_DEPTH - 1U);
	zassert_true(n32h7_lock_txq_push_pure(
		&q, n32h7_lock_msg_pack(N32H7_LOCK_MSG_BUSY, 0U, 0x1FFU)));
	/* Removing a sequence removes only matching GRANT/BUSY entries. */
	zassert_equal(n32h7_lock_txq_remove_seq_pure(&q, 0x101U), 1U);
	zassert_equal(q.count, N32H7_LOCK_TXQ_DEPTH - 1U);
	zassert_equal(n32h7_lock_txq_remove_seq_pure(&q, 0x777U), 0U);
	n32h7_lock_txq_clear_pure(&q);
	zassert_equal(q.count, 0U);
	n32h7_lock_txq_pop_pure(&q);
	zassert_equal(q.count, 0U);
}

/** @brief Lock sequence allocation wrap and skip rules. */
ZTEST(n32h7_gpio_exti, test_lock_seq_wrap)
{
	uint32_t s;

	zassert_equal(n32h7_lock_next_seq_pure(0U, 0U, 0U, 0U), 1U);
	zassert_equal(n32h7_lock_next_seq_pure(0xFFFFFFU, 0U, 0U, 0U), 1U);
	zassert_equal(n32h7_lock_next_seq_pure(5U, 6U, 0U, 0U), 7U);
	zassert_equal(n32h7_lock_next_seq_pure(5U, 0U, 6U, 0U), 7U);
	zassert_equal(n32h7_lock_next_seq_pure(5U, 0U, 0U, 6U), 7U);
	zassert_equal(n32h7_lock_next_seq_pure(0xFFFFFFU, 1U, 0U, 0U), 2U);
	s = n32h7_lock_next_seq_pure(0xFFFFFEU, 0xFFFFFFU, 0U, 0U);
	zassert_true(s != 0U && s != 0xFFFFFFU);
}


/** @brief Lock session handshake and generation state machine. */
ZTEST(n32h7_gpio_exti, test_lock_session_state_machine)
{
	struct n32h7_lock_session s;

	/* Init and handshake transitions. */
	n32h7_lock_session_init_pure(&s, 0xFFFFFFFFU);
	zassert_equal(s.generation, 0xFFFFFFFFU);
	zassert_equal(s.handshake, N32H7_LOCK_HS_NONE);
	zassert_false(s.ready);
	zassert_false(s.revoked);

	n32h7_lock_session_start_handshake_pure(&s, 0xFFFFFFFFU);
	zassert_equal(s.handshake, N32H7_LOCK_HS_QUEUED);
	zassert_false(s.ready);
	zassert_false(s.revoked);
	zassert_equal(n32h7_lock_session_progress_pure(&s, true,
						      0xFFFFFFFFU, false),
		      N32H7_LOCK_SESSION_EVT_NONE);

	n32h7_lock_session_mark_sent_pure(&s);
	zassert_equal(s.handshake, N32H7_LOCK_HS_SENT);
	n32h7_lock_session_mark_sent_pure(&s);
	zassert_equal(s.handshake, N32H7_LOCK_HS_SENT);

	/* Shared block not ready while waiting for RELEASE(0) completion. */
	zassert_equal(n32h7_lock_session_progress_pure(&s, false,
						      0xFFFFFFFFU, true),
		      N32H7_LOCK_SESSION_EVT_LOST);
	zassert_true(s.revoked);
	zassert_false(s.ready);
	zassert_equal(s.handshake, N32H7_LOCK_HS_NONE);

	/* Reset generation wrap (0xFFFFFFFF -> 0) revokes the old session. */
	n32h7_lock_session_start_handshake_pure(&s, 0xFFFFFFFFU);
	n32h7_lock_session_mark_sent_pure(&s);
	zassert_equal(n32h7_lock_session_progress_pure(&s, true, 0U, true),
		      N32H7_LOCK_SESSION_EVT_GEN_CHANGED);
	zassert_true(s.revoked);
	zassert_false(s.ready);
	zassert_equal(s.handshake, N32H7_LOCK_HS_NONE);

	/* Matching generation completes the session. */
	n32h7_lock_session_start_handshake_pure(&s, 0U);
	n32h7_lock_session_mark_sent_pure(&s);
	zassert_equal(n32h7_lock_session_progress_pure(&s, true, 0U, true),
		      N32H7_LOCK_SESSION_EVT_READY);
	zassert_equal(s.handshake, N32H7_LOCK_HS_DONE);
	zassert_true(s.ready);
	zassert_true(s.revoked);

	/* Session check decision matrix. */
	n32h7_lock_session_init_pure(&s, 7U);
	zassert_equal(n32h7_lock_session_check_pure(&s, false, 7U, false,
						    false),
		      N32H7_LOCK_SESSION_CHECK_NOT_READY);
	zassert_false(s.revoked);

	zassert_equal(n32h7_lock_session_check_pure(&s, false, 7U, false,
						    true),
		      N32H7_LOCK_SESSION_CHECK_NOT_READY_ACTIVE);
	zassert_true(s.revoked);
	zassert_equal(s.handshake, N32H7_LOCK_HS_NONE);

	n32h7_lock_session_init_pure(&s, 7U);
	n32h7_lock_session_start_handshake_pure(&s, 7U);
	zassert_equal(n32h7_lock_session_check_pure(&s, false, 7U, false,
						    false),
		      N32H7_LOCK_SESSION_CHECK_NOT_READY_ACTIVE);
	zassert_true(s.revoked);

	n32h7_lock_session_init_pure(&s, 7U);
	n32h7_lock_session_start_handshake_pure(&s, 7U);
	n32h7_lock_session_mark_sent_pure(&s);
	zassert_equal(n32h7_lock_session_check_pure(&s, false, 7U, false,
						    false),
		      N32H7_LOCK_SESSION_CHECK_NOT_READY_ACTIVE);
	zassert_true(s.revoked);

	n32h7_lock_session_init_pure(&s, 7U);
	zassert_equal(n32h7_lock_session_check_pure(&s, true, 8U, false,
						    false),
		      N32H7_LOCK_SESSION_CHECK_GEN_CHANGED);
	zassert_true(s.revoked);

	n32h7_lock_session_init_pure(&s, 7U);
	zassert_equal(n32h7_lock_session_check_pure(&s, true, 7U, true,
						    false),
		      N32H7_LOCK_SESSION_CHECK_SUSPENDED);
	zassert_false(s.revoked);

	n32h7_lock_session_start_handshake_pure(&s, 7U);
	n32h7_lock_session_mark_sent_pure(&s);
	zassert_equal(n32h7_lock_session_progress_pure(&s, true, 7U, true),
		      N32H7_LOCK_SESSION_EVT_READY);
	zassert_equal(n32h7_lock_session_check_pure(&s, true, 7U, true, true),
		      N32H7_LOCK_SESSION_CHECK_SUSPENDED);
	zassert_true(s.ready);
	zassert_equal(n32h7_lock_session_check_pure(&s, true, 7U, false,
						    true),
		      N32H7_LOCK_SESSION_CHECK_OK);

	n32h7_lock_session_lost_pure(&s);
	zassert_true(s.revoked);
	zassert_false(s.ready);
	zassert_equal(s.handshake, N32H7_LOCK_HS_NONE);
}


/** @brief Lock token magic, context and sequence validation. */
ZTEST(n32h7_gpio_exti, test_lock_token_state_machine)
{
	uint8_t ctx;

	zassert_false(n32h7_lock_token_valid_pure(0U, N32H7_LOCK_CTX_LOCAL));
	zassert_false(n32h7_lock_token_valid_pure(N32H7_LOCK_TOKEN_MAGIC, 0U));
	zassert_false(n32h7_lock_token_valid_pure(N32H7_LOCK_TOKEN_MAGIC, 0xFFU));
	for (ctx = N32H7_LOCK_CTX_LOCAL; ctx <= N32H7_LOCK_CTX_CLIENT_POLL; ctx++) {
		zassert_true(n32h7_lock_token_valid_pure(N32H7_LOCK_TOKEN_MAGIC, ctx));
		zassert_equal(n32h7_lock_token_is_manager_pure(ctx),
			      ctx == N32H7_LOCK_CTX_MANAGER ||
			      ctx == N32H7_LOCK_CTX_MANAGER_TRY);
		zassert_equal(n32h7_lock_token_is_client_pure(ctx),
			      ctx == N32H7_LOCK_CTX_CLIENT ||
			      ctx == N32H7_LOCK_CTX_CLIENT_TRY ||
			      ctx == N32H7_LOCK_CTX_CLIENT_POLL);
	}
	zassert_true(n32h7_lock_token_seq_matches_pure(0x1234U, 0x1234U));
	zassert_false(n32h7_lock_token_seq_matches_pure(0U, 0U));
	zassert_false(n32h7_lock_token_seq_matches_pure(0x1234U, 0x1235U));

	/* Simulated acquire -> release lifecycle: cleared magic is stale. */
	{
		uint32_t magic = N32H7_LOCK_TOKEN_MAGIC;
		uint8_t ctx_local = N32H7_LOCK_CTX_LOCAL;
		uint32_t seq = 0x42U;

		zassert_true(n32h7_lock_token_valid_pure(magic, ctx_local));
		zassert_true(n32h7_lock_token_seq_matches_pure(seq, 0x42U));
		magic = 0U; /* release clears the magic */
		zassert_false(n32h7_lock_token_valid_pure(magic, ctx_local));
		zassert_false(n32h7_lock_token_seq_matches_pure(seq, 0x43U));
	}
}

ZTEST_SUITE(n32h7_gpio_exti, NULL, NULL, NULL, NULL, NULL);
