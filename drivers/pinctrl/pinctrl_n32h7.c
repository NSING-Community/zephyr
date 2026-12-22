/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdint.h>

#include <zephyr/devicetree.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/dt-bindings/pinctrl/n32h7-pinctrl.h>
#include <zephyr/sys/util.h>
#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_gpioport.h>

#define DT_DRV_COMPAT nsing_n32h7_pinctrl

#define N32H7_PINCTRL_NODE DT_INST(0, nsing_n32h7_pinctrl)

BUILD_ASSERT(DT_CLOCKS_CELL(N32H7_PINCTRL_NODE, clkid) == N32H7_CLOCK_AFIO,
	     "pinctrl controller must use the current-core AFIO gate");

#define N32H7_PINCTRL_CHILD_CHECK(grp)						\
	BUILD_ASSERT(!(DT_PROP_OR(grp, drive_strength, 0) != 0 &&		\
		       DT_PROP_OR(grp, drive_strength_microamp, 0) != 0),	\
		     "drive-strength and drive-strength-microamp conflict");	\
	BUILD_ASSERT(!(DT_PROP_OR(grp, bias_pull_up, 0) &&			\
		       DT_PROP_OR(grp, bias_pull_down, 0)),			\
		     "bias-pull-up/down conflict");				\
	BUILD_ASSERT(!(DT_PROP_OR(grp, output_high, 0) &&			\
		       DT_PROP_OR(grp, output_low, 0)),				\
		     "output-high/low conflict");				\
	BUILD_ASSERT(!(DT_PROP_OR(grp, drive_open_drain, 0) &&			\
		       DT_PROP_OR(grp, drive_push_pull, 0)),			\
		     "drive-open-drain/push-pull conflict");			\
	BUILD_ASSERT(!(DT_PROP_OR(grp, nsing_hs_mode, 0) &&			\
		       DT_PROP_OR(grp, nsing_hs_mode_disable, 0)),		\
		     "hs-mode/hs-mode-disable conflict");			\
	BUILD_ASSERT(!(DT_PROP_OR(grp, nsing_hs_vref_disable, 0) &&		\
		       !DT_PROP_OR(grp, nsing_hs_mode, 0)),			\
		     "hs-vref-disable requires hs-mode");			\
	BUILD_ASSERT(!(DT_PROP_OR(grp, nsing_analog_channel_c, 0) &&		\
		       DT_PROP_OR(grp, nsing_analog_channel_disable, 0)),	\
		     "analog-channel-c/-disable conflict");			\
	BUILD_ASSERT(!(DT_PROP_OR(grp, bias_high_impedance, 0) &&		\
		       (DT_PROP_OR(grp, output_high, 0) ||			\
			DT_PROP_OR(grp, output_low, 0) ||			\
			DT_PROP_OR(grp, drive_open_drain, 0) ||			\
			DT_PROP_OR(grp, bias_pull_up, 0) ||			\
			DT_PROP_OR(grp, bias_pull_down, 0))),			\
		     "bias-high-impedance conflicts with drive/bias");		\
	BUILD_ASSERT(!(DT_PROP_OR(grp, bias_disable, 0) &&			\
		       (DT_PROP_OR(grp, bias_pull_up, 0) ||			\
			DT_PROP_OR(grp, bias_pull_down, 0))),			\
		     "bias-disable conflicts with pull");			\
	BUILD_ASSERT(!(DT_PROP_OR(grp, nsing_no_af, 0) &&			\
		       (((DT_PROP(grp, pinmux) & N32H7_CFG_MODE_Msk) >> 2) ==	\
			N32H7_GPIO_MODE_AF)),					\
		     "nsing,no-af conflicts with mode 2 (AF)");

DT_FOREACH_CHILD_STATUS_OKAY(N32H7_PINCTRL_NODE, N32H7_PINCTRL_CHILD_CHECK)

/*
 * Contract: the validation pass rejects every malformed pin before any
 * register is written.  A runtime failure during the apply pass (PM/clock
 * acquisition, lock timeout or peer-owner conflict) unwinds the PM holds of
 * already configured pins but cannot undo their electrical state; callers
 * must treat a non-zero return as a partially applied group and reconfigure
 * the pins from a known state.
 */
int pinctrl_configure_pins(const pinctrl_soc_pin_t *pins, uint8_t pin_cnt,
			   uintptr_t reg)
{
	uint8_t done = 0U;
	int ret = 0;

	ARG_UNUSED(reg);

	if (pins == NULL || pin_cnt == 0U) {
		return -EINVAL;
	}
	for (uint8_t i = 0U; i < pin_cnt; i++) {
		const uint8_t port = (uint8_t)((pins[i].pinmux >> 16) & 0xFFU);
		const uint8_t pin = (uint8_t)((pins[i].pinmux >> 8) & 0xFFU);

		ret = n32h7_gpioport_validate_pin(port, pin, &pins[i]);
		if (ret < 0) {
			return ret;
		}
		if (n32h7_gpioport_get_base(port) == NULL) {
			return -EINVAL;
		}
	}
	for (uint8_t i = 0U; i < pin_cnt; i++) {
		const uint8_t port = (uint8_t)((pins[i].pinmux >> 16) & 0xFFU);
		const uint8_t pin = (uint8_t)((pins[i].pinmux >> 8) & 0xFFU);
		GPIO_Module *gpio = n32h7_gpioport_get_base(port);

		ret = n32h7_gpioport_pm_hold(port);
		if (ret < 0) {
			goto unwind;
		}
		ret = n32h7_gpioport_lp_get(port);
		if (ret < 0) {
			(void)n32h7_gpioport_pm_unhold(port);
			goto unwind;
		}
		ret = n32h7_gpioport_configure_pin(gpio, pin, pins[i], true);
		if (ret < 0) {
			(void)n32h7_gpioport_lp_put(port);
			(void)n32h7_gpioport_pm_unhold(port);
			goto unwind;
		}
		done++;
	}
	return 0;

unwind:
	for (uint8_t j = 0U; j < done; j++) {
		const uint8_t port = (uint8_t)((pins[j].pinmux >> 16) & 0xFFU);

		(void)n32h7_gpioport_lp_put(port);
		(void)n32h7_gpioport_pm_unhold(port);
	}
	return ret;
}
