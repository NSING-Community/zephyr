/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/ztest.h>

#include <soc.h>
#include <n32h7_gpioport.h>

static pinctrl_soc_pin_t make_pin(char port, uint8_t pin, uint8_t mode,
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

struct gpio_reg_snap {
	uint32_t pmode;
	uint32_t potype;
	uint32_t pupd;
	uint32_t afl;
	uint32_t afh;
	uint32_t ds;
	uint16_t sr;
	uint16_t pod;
};

static void snap_gpio(GPIO_Module *g, struct gpio_reg_snap *s)
{
	s->pmode = g->PMODE;
	s->potype = g->POTYPE;
	s->pupd = g->PUPD;
	s->afl = g->AFL;
	s->afh = g->AFH;
	s->ds = g->DS;
	s->sr = n32h7_gpioport_read_sr(g);
	s->pod = n32h7_gpioport_read_pod(g);
}

static void restore_gpio(GPIO_Module *g, const struct gpio_reg_snap *s)
{
	g->POTYPE = s->potype;
	g->PUPD = s->pupd;
	g->AFL = s->afl;
	g->AFH = s->afh;
	g->DS = s->ds;
	n32h7_gpioport_write_sr(g, s->sr);
	n32h7_gpioport_write_pod(g, s->pod);
	g->PMODE = s->pmode;
}

static void snap_afio(uint32_t anaen[7], uint32_t hsmode[5],
		      uint32_t vref[3], uint32_t dsn[3], uint32_t dsp[3],
		      uint32_t *rmp)
{
	for (uint32_t i = 0U; i < 7U; i++) {
		anaen[i] = *n32h7_gpioport_anaen_reg(i);
	}
	for (uint32_t i = 0U; i < 5U; i++) {
		hsmode[i] = AFIO->HSMODE_CFG[i];
	}
	for (uint32_t i = 0U; i < 3U; i++) {
		vref[i] = AFIO->HSMODE_VREF_EN[i];
		dsn[i] = AFIO->HS_DSN_CFG[i];
		dsp[i] = AFIO->HS_DSP_CFG[i];
	}
	*rmp = AFIO->RMP_CFG;
}

static void restore_afio(const uint32_t anaen[7], const uint32_t hsmode[5],
			 const uint32_t vref[3], const uint32_t dsn[3],
			 const uint32_t dsp[3], uint32_t rmp)
{
	for (uint32_t i = 0U; i < 7U; i++) {
		*n32h7_gpioport_anaen_reg(i) = anaen[i];
	}
	for (uint32_t i = 0U; i < 5U; i++) {
		AFIO->HSMODE_CFG[i] = hsmode[i];
	}
	for (uint32_t i = 0U; i < 3U; i++) {
		AFIO->HSMODE_VREF_EN[i] = vref[i];
		AFIO->HS_DSN_CFG[i] = dsn[i];
		AFIO->HS_DSP_CFG[i] = dsp[i];
	}
	AFIO->RMP_CFG = rmp;
}

ZTEST_SUITE(pinctrl_n32h7, NULL, NULL, NULL, NULL, NULL);

/** @brief test anaen four states. */
ZTEST(pinctrl_n32h7, test_anaen_four_states)
{
	pinctrl_soc_pin_t p;
	uint32_t mask = BIT(8);

	/* PA6 analog default: base=1, C=0. */
	p = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & mask) != 0U);

	/* Output clears ANAEN. */
	p = make_pin('A', 6, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 0U, 0U,
		     N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & mask) == 0U);

	/* Analog + -disable keeps both clear. */
	p = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_ANALOG_CH_DIS, N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & mask) == 0U);

	/* Analog default restores base=1. */
	p = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & mask) != 0U);

	/* PA0 _C channel: base + C. */
	p = make_pin('A', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_ANALOG_CH | N32H7_PIN_F_ANALOG_CH_C,
		     N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 0, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & (BIT(0) | BIT(1))) == (BIT(0) | BIT(1)));

	/* Back to output clears both base and C. */
	p = make_pin('A', 0, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 0U, 0U,
		     N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 0, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & (BIT(0) | BIT(1))) == 0U);
}

/** @brief test hs and ds. */
ZTEST(pinctrl_n32h7, test_hs_and_ds)
{
	pinctrl_soc_pin_t p;
	uint8_t ds;
	bool dsn, dsp;

	zassert_equal(n32h7_gpioport_hs_index(3, 0), 13);
	zassert_equal(n32h7_gpioport_hs_index(8, 10), 72);
	zassert_equal(n32h7_gpioport_hs_index(0, 0), -1);
	zassert_equal(n32h7_gpioport_hs_index(0, 3), -1);

	/* 3.3V: 2k=00, 8k=01, 4k=10, 12k=11. */
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_3V3, 2000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 0U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_3V3, 8000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 1U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_3V3, 4000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 2U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_3V3, 12000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 3U);
	zassert_equal(n32h7_gpioport_ds_encode(N32H7_PAD_3V3, 7000U, &ds, &dsn, &dsp),
		      -EINVAL);

	/* 5V: 1k=00, 4k=01, 2k=10, 6k=11. */
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_5V, 1000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 0U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_5V, 4000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 1U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_5V, 2000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 2U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_5V, 6000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 3U);

	/* HS six legal combinations. */
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS, 1000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 0U);
	zassert_false(dsn);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS, 2000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 0U);
	zassert_true(dsn && dsp);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS, 4000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 2U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS, 5000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 2U);
	zassert_true(dsn && dsp);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS, 8000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 1U);
	zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS, 12000U, &ds, &dsn, &dsp));
	zassert_equal(ds, 3U);

	/* PD0 HS mode + VREF default. */
	p = make_pin('D', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_HS_MODE, N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
	zassert_true((AFIO->HSMODE_CFG[1] & BIT(0)) != 0U);
	zassert_true((AFIO->HSMODE_VREF_EN[0] & BIT(13)) != 0U);

	/* HS mode + vref disable. */
	p.flags = N32H7_PIN_F_HS_MODE | N32H7_PIN_F_HS_VREF_DIS;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
	zassert_true((AFIO->HSMODE_CFG[1] & BIT(0)) != 0U);
	zassert_true((AFIO->HSMODE_VREF_EN[0] & BIT(13)) == 0U);

	/* HS mode disable clears both. */
	p.flags = N32H7_PIN_F_HS_MODE_DIS;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
	zassert_true((AFIO->HSMODE_CFG[1] & BIT(0)) == 0U);
	zassert_true((AFIO->HSMODE_VREF_EN[0] & BIT(13)) == 0U);

	/* Non-HS pin with HS flag fails validation. */
	p = make_pin('D', 3, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_HS_MODE, N32H7_SLEW_KEEP, true);
	zassert_equal(n32h7_gpioport_validate_pin(3, 3, &p), -EINVAL);
}

/** @brief test validate errors. */
ZTEST(pinctrl_n32h7, test_validate_errors)
{
	pinctrl_soc_pin_t p;

	/* Analog + pull is invalid; reserved PUPD=11 encoding is not used. */
	p = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_UP, 0U,
		     N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);
	zassert_equal(n32h7_gpioport_validate_pin(0, 6, &p), -EINVAL);

	/* GPIO output with AF_EN=1 is invalid. */
	p = make_pin('A', 6, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 0U, 0U,
		     N32H7_SLEW_KEEP, false);
	zassert_equal(n32h7_gpioport_validate_pin(0, 6, &p), -EINVAL);

	/* Open-drain only on output/AF. */
	p = make_pin('A', 6, N32H7_PIN_INPUT, N32H7_PULL_NONE, 0U, 0U,
		     N32H7_SLEW_KEEP, true);
	p.pinmux |= N32H7_PIN_OPEN_DRAIN;
	zassert_equal(n32h7_gpioport_validate_pin(0, 6, &p), -EINVAL);

	/* HS mode and disable are mutually exclusive. */
	p = make_pin('D', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_HS_MODE | N32H7_PIN_F_HS_MODE_DIS,
		     N32H7_SLEW_KEEP, true);
	zassert_equal(n32h7_gpioport_validate_pin(3, 0, &p), -EINVAL);

	/* analog-channel-disable conflicts with analog-channel. */
	p = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_ANALOG_CH | N32H7_PIN_F_ANALOG_CH_DIS,
		     N32H7_SLEW_KEEP, true);
	zassert_equal(n32h7_gpioport_validate_pin(0, 6, &p), -EINVAL);

	/* GPIO_DISCONNECTED only allows analog/no pull/no AF. */
	p = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
		     N32H7_PIN_F_DISCONNECTED, N32H7_SLEW_KEEP, true);
	zassert_ok(n32h7_gpioport_validate_pin(0, 6, &p));
	p.flags |= N32H7_PIN_F_ANALOG_CH;
	zassert_equal(n32h7_gpioport_validate_pin(0, 6, &p), -EINVAL);

	/* K8-15 are outside the port mask. */
	p = make_pin('K', 8, N32H7_PIN_INPUT, N32H7_PULL_NONE, 0U, 0U,
		     N32H7_SLEW_KEEP, true);
	zassert_equal(n32h7_gpioport_validate_pin(10, 8, &p), -EINVAL);
}

/** @brief test pad tables. */
ZTEST(pinctrl_n32h7, test_pad_tables)
{
	int32_t five_v = 0, three_v3 = 0, hs = 0;

	for (uint8_t port = 0U; port < 11U; port++) {
		uint8_t pins = (port == 10U) ? 8U : 16U;

		for (uint8_t pin = 0U; pin < pins; pin++) {
			switch (n32h7_gpioport_pad_type(port, pin)) {
			case N32H7_PAD_5V:
				five_v++;
				break;
			case N32H7_PAD_3V3:
				three_v3++;
				break;
			case N32H7_PAD_HS:
				hs++;
				break;
			default:
				zassert_unreachable();
				break;
			}
		}
	}
	zassert_equal(five_v, 42);
	zassert_equal(three_v3, 53);
	zassert_equal(hs, 73);
	zassert_equal(five_v + three_v3 + hs, 168);
}

/** @brief test pinctrl configure pins api. */
ZTEST(pinctrl_n32h7, test_pinctrl_configure_pins_api)
{
	pinctrl_soc_pin_t pins[2];

	/* PA1 output 4mA, PA6 analog default. */
	pins[0] = make_pin('A', 1, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 4000U,
			   0U, N32H7_SLEW_KEEP, true);
	pins[0].pinmux |= N32H7_PIN_OUTPUT_VALID;
	pins[1] = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
			   N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);
	zassert_ok(pinctrl_configure_pins(pins, 2U, 0U));
	zassert_equal((GPIOA->DS >> 2) & 0x3U, 2U);
	zassert_true((AFIO->ANAEN_CFG0 & BIT(8)) != 0U);
	zassert_equal((GPIOA->PMODE >> 2) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
	zassert_equal((GPIOA->PMODE >> 12) & 0x3U, N32H7_GPIO_MODE_ANALOG);

	/* Pre-validation fails before any register write. */
	pins[0].flags = N32H7_PIN_F_HS_MODE; /* PA1 is not HS */
	zassert_equal(pinctrl_configure_pins(pins, 2U, 0U), -EINVAL);
}

/** @brief test pin t03 analog no anaen pin. */
ZTEST(pinctrl_n32h7, test_pin_t03_analog_no_anaen_pin)
{
	pinctrl_soc_pin_t p = make_pin('D', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE,
				       0U, N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);
	uint32_t before = AFIO->ANAEN_CFG0;

	zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
	zassert_equal((GPIOD->PMODE >> 0) & 0x3U, N32H7_GPIO_MODE_ANALOG);
	/* PD0 has no ANAEN bit: applying analog channel must be a no-op. */
	zassert_equal(AFIO->ANAEN_CFG0, before);
}

/** @brief test pin t08 microamp and conflict. */
ZTEST(pinctrl_n32h7, test_pin_t08_microamp_and_conflict)
{
	pinctrl_soc_pin_t p = make_pin('A', 1, N32H7_PIN_OUTPUT, N32H7_PULL_NONE,
				       8000U, 0U, N32H7_SLEW_KEEP, true);
	uint32_t ds;

	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 1, p, true));
	ds = (GPIOA->DS >> 2) & 0x3U;
	zassert_equal(ds, 1U);

	p.drive_ua = 7000U;
	zassert_equal(n32h7_gpioport_validate_pin(0, 1, &p), -EINVAL);

	/* drive-strength and drive-strength-microamp together are rejected. */
	p.drive_ua = 4000U;
	p.flags = N32H7_PIN_F_DRIVE_CONFLICT;
	zassert_equal(n32h7_gpioport_validate_pin(0, 1, &p), -EINVAL);
}

/** @brief test pin t09 hs ds all values. */
ZTEST(pinctrl_n32h7, test_pin_t09_hs_ds_all_values)
{
	static const uint16_t legal[] = {1000U, 2000U, 4000U, 5000U, 8000U, 12000U};
	static const uint16_t illegal[] = {3000U, 7000U, 9000U, 10000U, 11000U};
	pinctrl_soc_pin_t p = make_pin('D', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE,
				       0U, 0U, N32H7_SLEW_KEEP, true);
	uint8_t ds;
	bool dsn, dsp;

	for (size_t i = 0; i < ARRAY_SIZE(legal); i++) {
		zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS, legal[i],
						    &ds, &dsn, &dsp));
		p.drive_ua = legal[i];
		zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
		zassert_equal((GPIOD->DS >> 0) & 0x3U, ds);
		zassert_equal((AFIO->HS_DSN_CFG[0] & BIT(13)) != 0U, dsn);
		zassert_equal((AFIO->HS_DSP_CFG[0] & BIT(13)) != 0U, dsp);
	}
	for (size_t i = 0; i < ARRAY_SIZE(illegal); i++) {
		zassert_equal(n32h7_gpioport_ds_encode(N32H7_PAD_HS, illegal[i],
						       &ds, &dsn, &dsp), -EINVAL);
	}
	/* Transition back to 1 mA must clear both DSN/DSP. */
	p.drive_ua = 1000U;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOD, 0, p, true));
	zassert_true((AFIO->HS_DSN_CFG[0] & BIT(13)) == 0U);
	zassert_true((AFIO->HS_DSP_CFG[0] & BIT(13)) == 0U);
}

/** @brief test pin t11 analog to disconnected. */
ZTEST(pinctrl_n32h7, test_pin_t11_analog_to_disconnected)
{
	pinctrl_soc_pin_t p = make_pin('A', 6, N32H7_PIN_ANALOG, N32H7_PULL_NONE,
				       0U, N32H7_PIN_F_ANALOG_CH, N32H7_SLEW_KEEP, true);

	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & BIT(8)) != 0U);
	p.flags = N32H7_PIN_F_DISCONNECTED;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 6, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & BIT(8)) == 0U);
	zassert_equal((GPIOA->PMODE >> 12) & 0x3U, N32H7_GPIO_MODE_ANALOG);
}

/** @brief test pin t13 af and no af. */
ZTEST(pinctrl_n32h7, test_pin_t13_af_and_no_af)
{
	pinctrl_soc_pin_t p = {
		.pinmux = N32H7_PINMUX('A', 1, 5, N32H7_PIN_AF, N32H7_PULL_NONE),
		.drive_ua = 0U, .flags = 0U, .slew = N32H7_SLEW_KEEP,
	};
	uint32_t afl;

	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 1, p, true));
	afl = GPIOA->AFL;
	zassert_equal((afl >> 4) & 0xFU, 5U);

	p.pinmux = N32H7_PINMUX_NO_AF('A', 1, N32H7_PIN_OUTPUT, N32H7_PULL_NONE);
	p.pinmux |= N32H7_PIN_OUTPUT_VALID;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 1, p, true));
	zassert_equal((GPIOA->AFL >> 4) & 0xFU, 5U);
}

/** @brief test pin t15 pinctrl then gpio reconfig. */
ZTEST(pinctrl_n32h7, test_pin_t15_pinctrl_then_gpio_reconfig)
{
	pinctrl_soc_pin_t p = make_pin('A', 1, N32H7_PIN_OUTPUT, N32H7_PULL_NONE,
				       8000U, 0U, N32H7_SLEW_SLOW, true);
	uint32_t ds_before, sr_before, afl_before;
	const struct device *gpioa = DEVICE_DT_GET(DT_NODELABEL(gpioa));

	p.pinmux |= N32H7_PIN_OPEN_DRAIN | N32H7_PIN_OUTPUT_VALID;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 1, p, true));
	ds_before = (GPIOA->DS >> 2) & 0x3U;
	sr_before = sys_read16((mm_reg_t)(uintptr_t)&GPIOA->SR) & BIT(1);
	afl_before = (GPIOA->AFL >> 4) & 0xFU;

	zassert_ok(gpio_pin_configure(gpioa, 1, GPIO_OUTPUT | GPIO_PULL_UP));
	zassert_equal((GPIOA->DS >> 2) & 0x3U, ds_before);
	zassert_equal(sys_read16((mm_reg_t)(uintptr_t)&GPIOA->SR) & BIT(1), sr_before);
	zassert_equal((GPIOA->AFL >> 4) & 0xFU, afl_before);
	zassert_equal((GPIOA->PUPD >> 2) & 0x3U, N32H7_GPIO_PULL_UP);
	zassert_equal((GPIOA->PMODE >> 2) & 0x3U, N32H7_GPIO_MODE_OUTPUT);
}

#define VALIDATE_DT_GROUP(lbl) do {						\
	pinctrl_soc_pin_t gp = {						\
		.pinmux = N32H7_PINCTRL_PINMUX(DT_NODELABEL(lbl)),		\
		.drive_ua = N32H7_PINCTRL_DRIVE_UA(DT_NODELABEL(lbl)),		\
		.flags = N32H7_PINCTRL_FLAGS(DT_NODELABEL(lbl)),		\
		.slew = N32H7_PINCTRL_SLEW(DT_NODELABEL(lbl)),			\
	};									\
	uint8_t port = (uint8_t)((gp.pinmux >> 16) & 0xFFU);			\
	uint8_t pin = (uint8_t)((gp.pinmux >> 8) & 0xFFU);			\
	zassert_ok(n32h7_gpioport_validate_pin(port, pin, &gp));		\
} while (0)

/** @brief test pin t14 dt groups validate. */
ZTEST(pinctrl_n32h7, test_pin_t14_dt_groups_validate)
{
	VALIDATE_DT_GROUP(usart1_tx);
	VALIDATE_DT_GROUP(usart1_rx);
	VALIDATE_DT_GROUP(usart2_tx);
	VALIDATE_DT_GROUP(usart2_rx);
	VALIDATE_DT_GROUP(usart3_tx);
	VALIDATE_DT_GROUP(usart3_rx);
}

/** @brief test slew and open drain. */
ZTEST(pinctrl_n32h7, test_slew_and_open_drain)
{
	pinctrl_soc_pin_t p;

	p = make_pin('C', 6, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 6000U, 0U,
		     N32H7_SLEW_SLOW, true);
	p.pinmux |= N32H7_PIN_OPEN_DRAIN | N32H7_PIN_OUTPUT_VALID;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOC, 6, p, true));
	zassert_true((sys_read16((mm_reg_t)(uintptr_t)&GPIOC->SR) & BIT(6)) != 0U);
	zassert_true((GPIOC->POTYPE & BIT(6)) != 0U);
	zassert_equal((GPIOC->DS >> 12) & 0x3U, 3U);

	p.slew = N32H7_SLEW_FAST;
	p.pinmux &= ~N32H7_PIN_OPEN_DRAIN;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOC, 6, p, true));
	zassert_true((sys_read16((mm_reg_t)(uintptr_t)&GPIOC->SR) & BIT(6)) == 0U);
	zassert_true((GPIOC->POTYPE & BIT(6)) == 0U);
}

/** @brief test pin t02 pa0 c and t12 analog pull. */
ZTEST(pinctrl_n32h7, test_pin_t02_pa0_c_and_t12_analog_pull)
{
	pinctrl_soc_pin_t p = make_pin('A', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE, 0U,
				       N32H7_PIN_F_ANALOG_CH | N32H7_PIN_F_ANALOG_CH_C,
				       N32H7_SLEW_KEEP, true);
	uint32_t pupd_before;

	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 0, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & (BIT(0) | BIT(1))) == (BIT(0) | BIT(1)));
	p.flags = N32H7_PIN_F_ANALOG_CH_DIS;
	p.pinmux = N32H7_PINMUX_NO_AF('A', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 0, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & (BIT(0) | BIT(1))) == 0U);
	p.flags = N32H7_PIN_F_ANALOG_CH;
	p.pinmux = N32H7_PINMUX_NO_AF('A', 0, N32H7_PIN_ANALOG, N32H7_PULL_NONE);
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 0, p, true));
	zassert_true((AFIO->ANAEN_CFG0 & BIT(1)) != 0U);
	zassert_true((AFIO->ANAEN_CFG0 & BIT(0)) == 0U);

	/* PIN-T12: analog + pull-up is rejected before touching PUPD. */
	pupd_before = GPIOA->PUPD;
	p.pinmux = N32H7_PINMUX_NO_AF('A', 0, N32H7_PIN_ANALOG, N32H7_PULL_UP);
	zassert_equal(n32h7_gpioport_configure_pin(GPIOA, 0, p, true), -EINVAL);
	zassert_equal(GPIOA->PUPD, pupd_before);
}

/** @brief test anaen c four states all. */
ZTEST(pinctrl_n32h7, test_anaen_c_four_states_all)
{
	static const struct {
		char port;
		uint8_t pin;
	} c_pins[] = {
		{'A', 0}, {'A', 1}, {'C', 2}, {'C', 3},
	};
	pinctrl_soc_pin_t p;

	for (size_t i = 0U; i < ARRAY_SIZE(c_pins); i++) {
		const uint8_t port = (uint8_t)(c_pins[i].port - 'A');
		const uint8_t pin = c_pins[i].pin;
		GPIO_Module *g = n32h7_gpioport_get_base(port);
		const struct n32h7_anaen_desc *d = n32h7_gpioport_anaen(port, pin);
		volatile uint32_t *reg;
		uint32_t base_bit, c_bit, mask, before, orig;

		zassert_not_null(g);
		zassert_not_null(d);
		zassert_not_equal(d->cbit_plus1, 0U);
		reg = n32h7_gpioport_anaen_reg(d->reg_plus1 - 1U);
		zassert_not_null(reg);
		base_bit = BIT(d->bit);
		c_bit = BIT(d->cbit_plus1 - 1U);
		mask = base_bit | c_bit;
		orig = *reg;
		before = orig & ~mask;

		/*
		 * Exercise all four (base, _C) register states, including the
		 * externally-visible C-only state (0,1), and verify each driver
		 * transition leaves every unrelated ANAEN bit untouched.
		 */
		*reg = before | c_bit;
		zassert_equal(*reg & mask, c_bit);

		/* analog default: (1,0) from C-only */
		p = make_pin(c_pins[i].port, pin, N32H7_PIN_ANALOG,
			     N32H7_PULL_NONE, 0U, N32H7_PIN_F_ANALOG_CH,
			     N32H7_SLEW_KEEP, true);
		zassert_ok(n32h7_gpioport_configure_pin(g, pin, p, true));
		zassert_equal(*reg & mask, base_bit);
		zassert_equal(*reg & ~mask, before);

		/* analog + _C: (1,1) */
		p.flags = N32H7_PIN_F_ANALOG_CH | N32H7_PIN_F_ANALOG_CH_C;
		zassert_ok(n32h7_gpioport_configure_pin(g, pin, p, true));
		zassert_equal(*reg & mask, base_bit | c_bit);
		zassert_equal(*reg & ~mask, before);

		/* analog + channel disable: (0,0) from (1,1) */
		p.flags = N32H7_PIN_F_ANALOG_CH_DIS;
		zassert_ok(n32h7_gpioport_configure_pin(g, pin, p, true));
		zassert_equal(*reg & mask, 0U);
		zassert_equal(*reg & ~mask, before);

		/* non-analog: (0,0) from C-only (0,1) */
		*reg = before | c_bit;
		p = make_pin(c_pins[i].port, pin, N32H7_PIN_OUTPUT,
			     N32H7_PULL_NONE, 0U, 0U, N32H7_SLEW_KEEP, true);
		zassert_ok(n32h7_gpioport_configure_pin(g, pin, p, true));
		zassert_equal(*reg & mask, 0U);
		zassert_equal(*reg & ~mask, before);

		/* Restore the original register contents. */
		*reg = orig;
	}
}

/** @brief test pin t07 t10 ds slew pad encodings. */
ZTEST(pinctrl_n32h7, test_pin_t07_t10_ds_slew_pad_encodings)
{
	pinctrl_soc_pin_t p;

	p = make_pin('A', 1, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 4000U, 0U,
		     N32H7_SLEW_KEEP, true);
	p.pinmux |= N32H7_PIN_OUTPUT_VALID;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 1, p, true));
	zassert_equal((GPIOA->DS >> 2) & 0x3U, 2U);
	p.drive_ua = 8000U;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOA, 1, p, true));
	zassert_equal((GPIOA->DS >> 2) & 0x3U, 1U);

	p = make_pin('C', 6, N32H7_PIN_OUTPUT, N32H7_PULL_NONE, 6000U, 0U,
		     N32H7_SLEW_SLOW, true);
	p.pinmux |= N32H7_PIN_OUTPUT_VALID;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOC, 6, p, true));
	zassert_equal((GPIOC->DS >> 12) & 0x3U, 3U);
	zassert_true((sys_read16((mm_reg_t)(uintptr_t)&GPIOC->SR) & BIT(6)) != 0U);
	p.slew = N32H7_SLEW_FAST;
	zassert_ok(n32h7_gpioport_configure_pin(GPIOC, 6, p, true));
	zassert_true((sys_read16((mm_reg_t)(uintptr_t)&GPIOC->SR) & BIT(6)) == 0U);
}

/** @brief test pin t16 t17 full pad and hs tables. */
ZTEST(pinctrl_n32h7, test_pin_t16_t17_full_pad_and_hs_tables)
{
	static const uint16_t exp_5v[11] = {
	[0] = 0xFD00, [1] = 0x0218, [2] = 0xE1C0, [3] = 0x0008,
	[4] = 0x0050, [6] = 0x0008, [7] = 0x0013, [8] = 0x8100,
	[9] = 0xFFF9, [10] = 0x0007,
};
	static const struct { uint8_t port; uint8_t pin; } exp_hs[] = {
		{0, 4}, /* AFIO_HIGH_SPEED_IO_PA4 */
		{0, 5}, /* AFIO_HIGH_SPEED_IO_PA5 */
		{0, 7}, /* AFIO_HIGH_SPEED_IO_PA7 */
		{1, 5}, /* AFIO_HIGH_SPEED_IO_PB5 */
		{1, 6}, /* AFIO_HIGH_SPEED_IO_PB6 */
		{1, 14}, /* AFIO_HIGH_SPEED_IO_PB14 */
		{1, 15}, /* AFIO_HIGH_SPEED_IO_PB15 */
		{2, 0}, /* AFIO_HIGH_SPEED_IO_PC0 */
		{2, 2}, /* AFIO_HIGH_SPEED_IO_PC2 */
		{2, 3}, /* AFIO_HIGH_SPEED_IO_PC3 */
		{2, 4}, /* AFIO_HIGH_SPEED_IO_PC4 */
		{2, 5}, /* AFIO_HIGH_SPEED_IO_PC5 */
		{2, 12}, /* AFIO_HIGH_SPEED_IO_PC12 */
		{3, 0}, /* AFIO_HIGH_SPEED_IO_PD0 */
		{3, 1}, /* AFIO_HIGH_SPEED_IO_PD1 */
		{3, 2}, /* AFIO_HIGH_SPEED_IO_PD2 */
		{3, 8}, /* AFIO_HIGH_SPEED_IO_PD8 */
		{3, 9}, /* AFIO_HIGH_SPEED_IO_PD9 */
		{3, 10}, /* AFIO_HIGH_SPEED_IO_PD10 */
		{3, 14}, /* AFIO_HIGH_SPEED_IO_PD14 */
		{3, 15}, /* AFIO_HIGH_SPEED_IO_PD15 */
		{4, 0}, /* AFIO_HIGH_SPEED_IO_PE0 */
		{4, 1}, /* AFIO_HIGH_SPEED_IO_PE1 */
		{4, 7}, /* AFIO_HIGH_SPEED_IO_PE7 */
		{4, 8}, /* AFIO_HIGH_SPEED_IO_PE8 */
		{4, 9}, /* AFIO_HIGH_SPEED_IO_PE9 */
		{4, 10}, /* AFIO_HIGH_SPEED_IO_PE10 */
		{4, 11}, /* AFIO_HIGH_SPEED_IO_PE11 */
		{4, 12}, /* AFIO_HIGH_SPEED_IO_PE12 */
		{4, 13}, /* AFIO_HIGH_SPEED_IO_PE13 */
		{4, 14}, /* AFIO_HIGH_SPEED_IO_PE14 */
		{4, 15}, /* AFIO_HIGH_SPEED_IO_PE15 */
		{5, 0}, /* AFIO_HIGH_SPEED_IO_PF0 */
		{5, 1}, /* AFIO_HIGH_SPEED_IO_PF1 */
		{5, 2}, /* AFIO_HIGH_SPEED_IO_PF2 */
		{5, 3}, /* AFIO_HIGH_SPEED_IO_PF3 */
		{5, 4}, /* AFIO_HIGH_SPEED_IO_PF4 */
		{5, 5}, /* AFIO_HIGH_SPEED_IO_PF5 */
		{5, 11}, /* AFIO_HIGH_SPEED_IO_PF11 */
		{5, 12}, /* AFIO_HIGH_SPEED_IO_PF12 */
		{5, 13}, /* AFIO_HIGH_SPEED_IO_PF13 */
		{5, 14}, /* AFIO_HIGH_SPEED_IO_PF14 */
		{5, 15}, /* AFIO_HIGH_SPEED_IO_PF15 */
		{6, 0}, /* AFIO_HIGH_SPEED_IO_PG0 */
		{6, 1}, /* AFIO_HIGH_SPEED_IO_PG1 */
		{6, 2}, /* AFIO_HIGH_SPEED_IO_PG2 */
		{6, 4}, /* AFIO_HIGH_SPEED_IO_PG4 */
		{6, 5}, /* AFIO_HIGH_SPEED_IO_PG5 */
		{6, 8}, /* AFIO_HIGH_SPEED_IO_PG8 */
		{6, 15}, /* AFIO_HIGH_SPEED_IO_PG15 */
		{7, 2}, /* AFIO_HIGH_SPEED_IO_PH2 */
		{7, 3}, /* AFIO_HIGH_SPEED_IO_PH3 */
		{7, 5}, /* AFIO_HIGH_SPEED_IO_PH5 */
		{7, 6}, /* AFIO_HIGH_SPEED_IO_PH6 */
		{7, 7}, /* AFIO_HIGH_SPEED_IO_PH7 */
		{7, 8}, /* AFIO_HIGH_SPEED_IO_PH8 */
		{7, 9}, /* AFIO_HIGH_SPEED_IO_PH9 */
		{7, 10}, /* AFIO_HIGH_SPEED_IO_PH10 */
		{7, 11}, /* AFIO_HIGH_SPEED_IO_PH11 */
		{7, 12}, /* AFIO_HIGH_SPEED_IO_PH12 */
		{7, 13}, /* AFIO_HIGH_SPEED_IO_PH13 */
		{7, 14}, /* AFIO_HIGH_SPEED_IO_PH14 */
		{7, 15}, /* AFIO_HIGH_SPEED_IO_PH15 */
		{8, 0}, /* AFIO_HIGH_SPEED_IO_PI0 */
		{8, 1}, /* AFIO_HIGH_SPEED_IO_PI1 */
		{8, 2}, /* AFIO_HIGH_SPEED_IO_PI2 */
		{8, 3}, /* AFIO_HIGH_SPEED_IO_PI3 */
		{8, 4}, /* AFIO_HIGH_SPEED_IO_PI4 */
		{8, 5}, /* AFIO_HIGH_SPEED_IO_PI5 */
		{8, 6}, /* AFIO_HIGH_SPEED_IO_PI6 */
		{8, 7}, /* AFIO_HIGH_SPEED_IO_PI7 */
		{8, 9}, /* AFIO_HIGH_SPEED_IO_PI9 */
		{8, 10}, /* AFIO_HIGH_SPEED_IO_PI10 */
	};
	bool seen[73] = {0};
	int32_t hs_count = 0;
	int32_t five_v = 0;
	int32_t three_v3 = 0;

	zassert_equal(ARRAY_SIZE(exp_hs), 73);
	for (uint8_t port = 0U; port < 11U; port++) {
		uint8_t pins = (port == 10U) ? 8U : 16U;

		for (uint8_t pin = 0U; pin < pins; pin++) {
			enum n32h7_pad_type pt = n32h7_gpioport_pad_type(port, pin);
			int32_t idx = n32h7_gpioport_hs_index(port, pin);

			if ((exp_5v[port] & BIT(pin)) != 0U) {
				zassert_equal(pt, N32H7_PAD_5V, "P%c%u", 'A' + port, pin);
				zassert_equal(idx, -1);
				five_v++;
			} else if (idx >= 0) {
				zassert_equal(pt, N32H7_PAD_HS, "P%c%u", 'A' + port, pin);
				zassert_true(idx >= 0 && idx < 73);
				zassert_false(seen[idx], "duplicate HS idx %d", idx);
				seen[idx] = true;
				hs_count++;
			} else {
				zassert_equal(pt, N32H7_PAD_3V3, "P%c%u", 'A' + port, pin);
				three_v3++;
			}
		}
	}
	zassert_equal(five_v, 42);
	zassert_equal(three_v3, 53);
	zassert_equal(hs_count, 73);
	for (size_t i = 0; i < ARRAY_SIZE(exp_hs); i++) {
		zassert_equal(n32h7_gpioport_hs_index(exp_hs[i].port, exp_hs[i].pin),
			      (int32_t)i, "HS order mismatch at %u", (uint32_t)i);
	}
}

/** @brief test z anaen full map. */
ZTEST(pinctrl_n32h7, test_z_anaen_full_map)
{
	GPIO_Module * const ports[11] = {
		GPIOA, GPIOB, GPIOC, GPIOD, GPIOE, GPIOF,
		GPIOG, GPIOH, GPIOI, GPIOJ, GPIOK,
	};
	int32_t entries = 0;

	for (uint8_t port = 0U; port < 11U; port++) {
		uint8_t pins = (port == 10U) ? 8U : 16U;

		zassert_ok(n32h7_gpioport_pm_get(port));
		zassert_ok(n32h7_gpioport_lp_get(port));
		for (uint8_t pin = 0U; pin < pins; pin++) {
			const struct n32h7_anaen_desc *d = n32h7_gpioport_anaen(port, pin);
			uint32_t before[7];
			uint32_t mask;
			uint32_t base_bit;
			uint32_t c_bit = 0U;
			pinctrl_soc_pin_t p;

			if (d == NULL) {
				continue;
			}
			entries++;
			zassert_true(d->reg_plus1 >= 1U && d->reg_plus1 <= 7U);
			for (uint32_t i = 0U; i < 7U; i++) {
				before[i] = *n32h7_gpioport_anaen_reg(i);
			}
			base_bit = BIT(d->bit);
			mask = base_bit;
			if (d->cbit_plus1 != 0U) {
				c_bit = BIT(d->cbit_plus1 - 1U);
				mask |= c_bit;
			}

			p = make_pin((char)('A' + port), pin, N32H7_PIN_ANALOG,
				     N32H7_PULL_NONE, 0U, N32H7_PIN_F_ANALOG_CH,
				     N32H7_SLEW_KEEP, true);
			zassert_ok(n32h7_gpioport_configure_pin(ports[port], pin, p, true));
			for (uint32_t i = 0U; i < 7U; i++) {
				uint32_t expected = before[i];

				if (i == d->reg_plus1 - 1U) {
					expected = (expected & ~mask) | base_bit;
				}
				zassert_equal(*n32h7_gpioport_anaen_reg(i), expected,
					      "port %u pin %u base reg %u", port, pin, i);
			}

			if (c_bit != 0U) {
				p.flags |= N32H7_PIN_F_ANALOG_CH_C;
				zassert_ok(n32h7_gpioport_configure_pin(ports[port], pin,
								       p, true));
				for (uint32_t i = 0U; i < 7U; i++) {
					uint32_t expected = before[i];

					if (i == d->reg_plus1 - 1U) {
						expected = (expected & ~mask) | base_bit | c_bit;
					}
					zassert_equal(*n32h7_gpioport_anaen_reg(i), expected,
						      "port %u pin %u C reg %u", port, pin, i);
				}
			}

			/* Non-analog clears both base and C bits. */
			p = make_pin((char)('A' + port), pin, N32H7_PIN_OUTPUT,
				     N32H7_PULL_NONE, 0U, 0U, N32H7_SLEW_KEEP, true);
			zassert_ok(n32h7_gpioport_configure_pin(ports[port], pin, p, true));
			for (uint32_t i = 0U; i < 7U; i++) {
				uint32_t expected = before[i];

				if (i == d->reg_plus1 - 1U) {
					expected &= ~mask;
				}
				zassert_equal(*n32h7_gpioport_anaen_reg(i), expected,
					      "port %u pin %u clear reg %u", port, pin, i);
			}
		}
		zassert_ok(n32h7_gpioport_lp_put(port));
		zassert_ok(n32h7_gpioport_pm_put(port));
	}
	zassert_equal(entries, 43);
}

/** @brief test z hs ds full runtime. */
ZTEST(pinctrl_n32h7, test_z_hs_ds_full_runtime)
{
	GPIO_Module * const ports[11] = {
		GPIOA, GPIOB, GPIOC, GPIOD, GPIOE, GPIOF,
		GPIOG, GPIOH, GPIOI, GPIOJ, GPIOK,
	};
	static const uint16_t legal_hs[] = {1000U, 2000U, 4000U, 5000U, 8000U, 12000U};
	static const uint16_t legal_3v3[] = {2000U, 8000U, 4000U, 12000U};
	static const uint16_t legal_5v[] = {1000U, 4000U, 2000U, 6000U};
	struct gpio_reg_snap snaps[11];
	uint32_t anaen[7], hsmode[5], vref[3], dsn[3], dsp[3], rmp;
	int32_t seen_hs = 0;
	int32_t seen_ds = 0;

	snap_afio(anaen, hsmode, vref, dsn, dsp, &rmp);
	for (uint8_t port = 0U; port < 11U; port++) {
		snap_gpio(ports[port], &snaps[port]);
	}

	for (uint8_t port = 0U; port < 11U; port++) {
		uint8_t pins = (port == 10U) ? 8U : 16U;

		zassert_ok(n32h7_gpioport_pm_get(port));
		zassert_ok(n32h7_gpioport_lp_get(port));
		for (uint8_t pin = 0U; pin < pins; pin++) {
			int32_t idx = n32h7_gpioport_hs_index(port, pin);
			pinctrl_soc_pin_t p;

			if (idx >= 0) {
				uint32_t hbit = BIT((uint32_t)pin + 16U * ((port + 1U) & 1U));
				uint32_t hreg = port / 2U;
				uint32_t vbit = BIT((uint32_t)idx % 32U);
				uint32_t vreg = (uint32_t)idx / 32U;

				seen_hs++;
				zassert_equal(n32h7_gpioport_pad_type(port, pin), N32H7_PAD_HS);
				for (size_t i = 0U; i < ARRAY_SIZE(legal_hs); i++) {
					uint8_t ds;
					bool dsn_bit;
					bool dsp_bit;
					uint32_t actual_ds;

					zassert_ok(n32h7_gpioport_ds_encode(N32H7_PAD_HS,
									    legal_hs[i], &ds,
									    &dsn_bit, &dsp_bit));
					p = make_pin((char)('A' + port), pin, N32H7_PIN_ANALOG,
						     N32H7_PULL_NONE, legal_hs[i],
						     N32H7_PIN_F_HS_MODE,
						     N32H7_SLEW_KEEP, true);
					zassert_ok(n32h7_gpioport_configure_pin(ports[port],
									       pin, p, true));
					zassert_true((AFIO->HSMODE_CFG[hreg] & hbit) != 0U);
					zassert_true((AFIO->HSMODE_VREF_EN[vreg] & vbit) != 0U);
					actual_ds = (ports[port]->DS >> (pin * 2U)) & 0x3U;
					zassert_equal(actual_ds, ds,
						      "port %u pin %u legal %u actual %u expect %u",
						      port, pin, legal_hs[i], actual_ds, ds);
					zassert_equal((AFIO->HS_DSN_CFG[vreg] & vbit) != 0U,
						      dsn_bit);
					zassert_equal((AFIO->HS_DSP_CFG[vreg] & vbit) != 0U,
						      dsp_bit);
				}

				{
					static const uint16_t bad_hs[] = {
						0U, 3000U, 6000U, 7000U,
						9000U, 16000U, 65535U,
					};
					uint8_t bad_ds = 0U;
					bool bad_dsn = false;
					bool bad_dsp = false;

					for (size_t b = 0U;
					     b < ARRAY_SIZE(bad_hs); b++) {
						zassert_equal(
							n32h7_gpioport_ds_encode(
								N32H7_PAD_HS,
								bad_hs[b],
								&bad_ds,
								&bad_dsn,
								&bad_dsp),
							-EINVAL);
					}
				}

				/* VREF disable keeps HSEN and clears VREF. */
				p = make_pin((char)('A' + port), pin, N32H7_PIN_ANALOG,
					     N32H7_PULL_NONE, 0U,
					     N32H7_PIN_F_HS_MODE | N32H7_PIN_F_HS_VREF_DIS,
					     N32H7_SLEW_KEEP, true);
				zassert_ok(n32h7_gpioport_configure_pin(ports[port], pin,
								       p, true));
				zassert_true((AFIO->HSMODE_CFG[hreg] & hbit) != 0U);
				zassert_true((AFIO->HSMODE_VREF_EN[vreg] & vbit) == 0U);

				/* Explicit disable clears HSEN/VREF and DSN/DSP. */
				p = make_pin((char)('A' + port), pin, N32H7_PIN_ANALOG,
					     N32H7_PULL_NONE, 1000U,
					     N32H7_PIN_F_HS_MODE_DIS,
					     N32H7_SLEW_KEEP, true);
				zassert_ok(n32h7_gpioport_configure_pin(ports[port], pin,
								       p, true));
				zassert_true((AFIO->HSMODE_CFG[hreg] & hbit) == 0U);
				zassert_true((AFIO->HSMODE_VREF_EN[vreg] & vbit) == 0U);
				zassert_true((AFIO->HS_DSN_CFG[vreg] & vbit) == 0U);
				zassert_true((AFIO->HS_DSP_CFG[vreg] & vbit) == 0U);
			} else {
				enum n32h7_pad_type pad =
					n32h7_gpioport_pad_type(port, pin);
				const uint16_t *legal = NULL;
				size_t nlegal = 0U;

				zassert_not_equal(pad, N32H7_PAD_HS);
				if (pad == N32H7_PAD_3V3) {
					legal = legal_3v3;
					nlegal = ARRAY_SIZE(legal_3v3);
				} else {
					legal = legal_5v;
					nlegal = ARRAY_SIZE(legal_5v);
				}
				seen_ds++;
				for (size_t i = 0U; i < nlegal; i++) {
					uint8_t ds;
					bool dsn_bit;
					bool dsp_bit;
					uint32_t actual_ds;

					zassert_ok(n32h7_gpioport_ds_encode(
							   pad, legal[i], &ds,
							   &dsn_bit, &dsp_bit));
					zassert_false(dsn_bit);
					zassert_false(dsp_bit);
					p = make_pin((char)('A' + port), pin, N32H7_PIN_OUTPUT,
						     N32H7_PULL_NONE, legal[i], 0U,
						     N32H7_SLEW_KEEP, true);
					zassert_ok(n32h7_gpioport_configure_pin(ports[port],
									       pin, p, true));
					actual_ds = (ports[port]->DS >> (pin * 2U)) & 0x3U;
					zassert_equal(actual_ds, ds,
						      "port %u pin %u pad %d legal %u actual %u expect %u",
						      port, pin, pad, legal[i], actual_ds, ds);
				}
				{
					static const uint16_t bad_ds_vals[] = {
						0U, 1500U, 3000U, 7000U,
						9000U, 20000U, 65535U,
					};
					uint8_t bad_ds = 0U;
					bool bad_dsn = false;
					bool bad_dsp = false;

					for (size_t b = 0U;
					     b < ARRAY_SIZE(bad_ds_vals); b++) {
						zassert_equal(n32h7_gpioport_ds_encode(
								      pad,
								      bad_ds_vals[b],
								      &bad_ds,
								      &bad_dsn,
								      &bad_dsp),
							      -EINVAL);
					}
				}
			}

			/* Restore the whole port and AFIO state after every pin so
			 * critical console/SWD/key/LED pins are never left
			 * reconditioned if a later assertion fails.
			 */
			restore_gpio(ports[port], &snaps[port]);
			restore_afio(anaen, hsmode, vref, dsn, dsp, rmp);
		}
		zassert_ok(n32h7_gpioport_lp_put(port));
		zassert_ok(n32h7_gpioport_pm_put(port));
	}
	zassert_equal(seen_hs, 73);
	zassert_equal(seen_ds, 168 - 73);

	for (uint8_t port = 0U; port < 11U; port++) {
		zassert_equal(ports[port]->PMODE, snaps[port].pmode);
		zassert_equal(ports[port]->POTYPE, snaps[port].potype);
		zassert_equal(ports[port]->PUPD, snaps[port].pupd);
		zassert_equal(ports[port]->AFL, snaps[port].afl);
		zassert_equal(ports[port]->AFH, snaps[port].afh);
		zassert_equal(ports[port]->DS, snaps[port].ds);
		zassert_equal(n32h7_gpioport_read_sr(ports[port]), snaps[port].sr);
		zassert_equal(n32h7_gpioport_read_pod(ports[port]), snaps[port].pod);
	}
	for (uint32_t i = 0U; i < 7U; i++) {
		zassert_equal(*n32h7_gpioport_anaen_reg(i), anaen[i]);
	}
	for (uint32_t i = 0U; i < 5U; i++) {
		zassert_equal(AFIO->HSMODE_CFG[i], hsmode[i]);
	}
	for (uint32_t i = 0U; i < 3U; i++) {
		zassert_equal(AFIO->HSMODE_VREF_EN[i], vref[i]);
		zassert_equal(AFIO->HS_DSN_CFG[i], dsn[i]);
		zassert_equal(AFIO->HS_DSP_CFG[i], dsp[i]);
	}
	zassert_equal(AFIO->RMP_CFG, rmp);

	/* Critical console, SWD, key and LED pins must be restored exactly. */
	{
		static const struct {
			uint8_t port;
			uint8_t pin;
		} critical[] = {
			{0, 2}, {0, 3}, {0, 4}, {5, 10}, /* LED2/LED3/LED1(PA4/PF10) */
			{0, 9}, {0, 10},        /* USART1 TX/RX */
			{0, 13}, {0, 14},       /* SWDIO/SWCLK */
			{2, 0}, {2, 1}, {2, 2}, /* KEY1..KEY3 */
			{3, 8}, {3, 9},         /* CM4 USART3 TX/RX */
		};

		for (size_t i = 0U; i < ARRAY_SIZE(critical); i++) {
			uint8_t port = critical[i].port;
			uint8_t pin = critical[i].pin;
			uint32_t shift = (uint32_t)pin * 2U;

			zassert_equal((ports[port]->PMODE >> shift) & 0x3U,
				      (snaps[port].pmode >> shift) & 0x3U,
				      "PMODE P%c%u", 'A' + port, pin);
			zassert_equal((ports[port]->POTYPE >> pin) & 0x1U,
				      (snaps[port].potype >> pin) & 0x1U,
				      "POTYPE P%c%u", 'A' + port, pin);
			zassert_equal((ports[port]->PUPD >> shift) & 0x3U,
				      (snaps[port].pupd >> shift) & 0x3U,
				      "PUPD P%c%u", 'A' + port, pin);
			zassert_equal((ports[port]->DS >> shift) & 0x3U,
				      (snaps[port].ds >> shift) & 0x3U,
				      "DS P%c%u", 'A' + port, pin);
			zassert_equal((ports[port]->AFL >> pin) & 0x1U,
				      (snaps[port].afl >> pin) & 0x1U,
				      "AFL P%c%u", 'A' + port, pin);
			zassert_equal((ports[port]->AFH >> pin) & 0x7U,
				      (snaps[port].afh >> pin) & 0x7U,
				      "AFH P%c%u", 'A' + port, pin);
		}
	}
}
