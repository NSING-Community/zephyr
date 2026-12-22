/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_PINCTRL_SOC_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_PINCTRL_SOC_H_

#include <stdint.h>
#include <zephyr/devicetree.h>
#include <zephyr/dt-bindings/pinctrl/n32h7-pinctrl.h>
#include <zephyr/sys/util.h>

#define N32H7_SLEW_KEEP 0xFFU
#define N32H7_SLEW_FAST 0U
#define N32H7_SLEW_SLOW 1U

struct n32h7_pinctrl_pin {
	uint32_t pinmux;
	uint16_t drive_ua;
	uint8_t flags;
	uint8_t slew;
};
typedef struct n32h7_pinctrl_pin pinctrl_soc_pin_t;

BUILD_ASSERT(sizeof(pinctrl_soc_pin_t) == 8U);

#define N32H7_PINCTRL_GROUP(node_id, prop, idx) \
	DT_PHANDLE_BY_IDX(node_id, prop, idx)

/* bias-high-impedance forces analog; output-high/low force output for
 * non-AF/non-analog groups. AF and analog modes are preserved.
 */
#define N32H7_PINCTRL_MODE(grp) \
	(DT_PROP(grp, bias_high_impedance) ? N32H7_GPIO_MODE_ANALOG : \
	 (((DT_PROP(grp, output_high) || DT_PROP(grp, output_low)) && \
	   (((DT_PROP(grp, pinmux) & N32H7_CFG_MODE_Msk) >> 2) == \
	    N32H7_GPIO_MODE_INPUT)) ? N32H7_GPIO_MODE_OUTPUT : \
	  ((DT_PROP(grp, pinmux) & N32H7_CFG_MODE_Msk) >> 2)))

#define N32H7_PINCTRL_IS_ANALOG(grp) \
	(N32H7_PINCTRL_MODE(grp) == N32H7_GPIO_MODE_ANALOG)

#define N32H7_PINCTRL_PULL(grp) \
	(DT_PROP(grp, bias_high_impedance) ? N32H7_PULL_NONE : \
	 DT_PROP(grp, bias_pull_up) ? N32H7_PULL_UP : \
	 DT_PROP(grp, bias_pull_down) ? N32H7_PULL_DOWN : \
	 DT_PROP(grp, bias_disable) ? N32H7_PULL_NONE : \
	 (DT_PROP(grp, pinmux) & N32H7_CFG_PULL_Msk))

#define N32H7_PINCTRL_OUT_BITS(grp) \
	(DT_PROP(grp, output_high) ? \
		(N32H7_PIN_OUTPUT_VALID | N32H7_PIN_OUTPUT_HIGH) : \
	 DT_PROP(grp, output_low) ? N32H7_PIN_OUTPUT_VALID : \
	 (DT_PROP(grp, pinmux) & \
	  (N32H7_PIN_OUTPUT_VALID | N32H7_PIN_OUTPUT_HIGH)))

#define N32H7_PINCTRL_OD_BIT(grp) \
	(DT_PROP(grp, drive_open_drain) ? N32H7_PIN_OPEN_DRAIN : \
	 DT_PROP(grp, drive_push_pull) ? 0U : \
	 (DT_PROP(grp, pinmux) & N32H7_PIN_OPEN_DRAIN))

/* bit30=1 means "write AFL/AFH". no-af and bias-high-impedance clear it. */
#define N32H7_PINCTRL_AF_BITS(grp) \
	((DT_PROP(grp, nsing_no_af) || DT_PROP(grp, bias_high_impedance)) ? 0U : \
	 (DT_PROP(grp, pinmux) & N32H7_PIN_AF_EN))

#define N32H7_PINCTRL_PINMUX(grp) \
	((DT_PROP(grp, pinmux) & \
	  ~(N32H7_CFG_PULL_Msk | N32H7_CFG_MODE_Msk | \
	    N32H7_PIN_OPEN_DRAIN | N32H7_PIN_OUTPUT_VALID | \
	    N32H7_PIN_OUTPUT_HIGH | N32H7_PIN_AF_EN)) | \
	 ((N32H7_PINCTRL_MODE(grp) << 2) & N32H7_CFG_MODE_Msk) | \
	 N32H7_PINCTRL_PULL(grp) | N32H7_PINCTRL_OD_BIT(grp) | \
	 N32H7_PINCTRL_OUT_BITS(grp) | N32H7_PINCTRL_AF_BITS(grp))

#define N32H7_PINCTRL_DRIVE_UA(grp) \
	(DT_PROP_OR(grp, drive_strength_microamp, 0) + \
	 (DT_PROP_OR(grp, drive_strength, 0) * 1000U))

#define N32H7_PINCTRL_SLEW(grp) \
	DT_PROP_OR(grp, slew_rate, N32H7_SLEW_KEEP)

#define N32H7_PINCTRL_DRIVE_CONFLICT(grp) \
	(((DT_PROP_OR(grp, drive_strength, 0) != 0) && \
	  (DT_PROP_OR(grp, drive_strength_microamp, 0) != 0)) ? \
	 N32H7_PIN_F_DRIVE_CONFLICT : 0U)

#define N32H7_PINCTRL_FLAGS(grp) \
	(N32H7_PINCTRL_DRIVE_CONFLICT(grp) | \
	 (DT_PROP(grp, nsing_hs_mode) ? N32H7_PIN_F_HS_MODE : 0U) | \
	 (DT_PROP(grp, nsing_hs_vref_disable) ? N32H7_PIN_F_HS_VREF_DIS : 0U) | \
	 (DT_PROP(grp, nsing_hs_mode_disable) ? N32H7_PIN_F_HS_MODE_DIS : 0U) | \
	 ((N32H7_PINCTRL_IS_ANALOG(grp) && \
	   !DT_PROP(grp, bias_high_impedance) && \
	   !DT_PROP(grp, nsing_analog_channel_disable)) ? \
		N32H7_PIN_F_ANALOG_CH : 0U) | \
	 (DT_PROP(grp, nsing_analog_channel_c) ? N32H7_PIN_F_ANALOG_CH_C : 0U) | \
	 (DT_PROP(grp, nsing_analog_channel_disable) ? \
		N32H7_PIN_F_ANALOG_CH_DIS : 0U))

#define Z_PINCTRL_STATE_PIN_INIT(node_id, prop, idx) \
	((pinctrl_soc_pin_t){ \
		.pinmux = N32H7_PINCTRL_PINMUX( \
			N32H7_PINCTRL_GROUP(node_id, prop, idx)), \
		.drive_ua = N32H7_PINCTRL_DRIVE_UA( \
			N32H7_PINCTRL_GROUP(node_id, prop, idx)), \
		.flags = N32H7_PINCTRL_FLAGS( \
			N32H7_PINCTRL_GROUP(node_id, prop, idx)), \
		.slew = N32H7_PINCTRL_SLEW( \
			N32H7_PINCTRL_GROUP(node_id, prop, idx)), \
	}),

#define Z_PINCTRL_STATE_PINS_INIT(node_id, prop) \
	{ DT_FOREACH_PROP_ELEM(node_id, prop, Z_PINCTRL_STATE_PIN_INIT) }

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_PINCTRL_SOC_H_ */
