/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief N32H76x/N32H78x pinctrl pinmux encoding and flags.
 *
 * @defgroup n32h7_pinctrl N32H76x/N32H78x pinctrl pinmux encoding and flags.
 * @since 4.6
 * @{
 */

#ifndef ZEPHYR_INCLUDE_DT_BINDINGS_PINCTRL_N32H7_PINCTRL_H_
#define ZEPHYR_INCLUDE_DT_BINDINGS_PINCTRL_N32H7_PINCTRL_H_

#define N32H7_PIN_INPUT  0U
#define N32H7_PIN_OUTPUT 1U
#define N32H7_PIN_AF     2U
#define N32H7_PIN_ANALOG 3U

#define N32H7_PULL_NONE 0U
#define N32H7_PULL_UP   1U
#define N32H7_PULL_DOWN 2U

#define N32H7_GPIO_MODE_INPUT  N32H7_PIN_INPUT
#define N32H7_GPIO_MODE_OUTPUT N32H7_PIN_OUTPUT
#define N32H7_GPIO_MODE_AF     N32H7_PIN_AF
#define N32H7_GPIO_MODE_ANALOG N32H7_PIN_ANALOG

#define N32H7_PIN_OPEN_DRAIN   (1U << 24)
#define N32H7_PIN_OUTPUT_HIGH  (1U << 25)
#define N32H7_PIN_OUTPUT_VALID (1U << 26)
#define N32H7_PIN_AF_EN        (1U << 30) /* 1 = write AFL/AFH */

#define N32H7_CFG_PULL_Msk (0x3U << 0)
#define N32H7_CFG_MODE_Msk (0x3U << 2)
#define N32H7_CFG_AF_Msk   (0xFU << 4)
#define N32H7_CFG_PIN_Msk  (0xFFU << 8)
#define N32H7_CFG_PORT_Msk (0xFFU << 16)

#define N32H7_PINMUX(port, pin, af, mode, pull) \
	((((port) - 'A') << 16) | ((pin) << 8) | ((af) << 4) | \
	 (((mode) << 2) & N32H7_CFG_MODE_Msk) | ((pull) & N32H7_CFG_PULL_Msk) | \
	 N32H7_PIN_AF_EN)

#define N32H7_PINMUX_NO_AF(port, pin, mode, pull) \
	(N32H7_PINMUX(port, pin, 0, mode, pull) & ~N32H7_PIN_AF_EN)

#define N32H7_PINMUX_OD(port, pin, af, mode, pull) \
	(N32H7_PINMUX(port, pin, af, mode, pull) | N32H7_PIN_OPEN_DRAIN)

/* pinctrl_soc_pin_t.flags bits (internal to the shared GPIO/pinctrl layer) */
#define N32H7_PIN_F_HS_MODE        BIT(0)
#define N32H7_PIN_F_HS_VREF_DIS    BIT(1)
#define N32H7_PIN_F_HS_MODE_DIS    BIT(2)
#define N32H7_PIN_F_ANALOG_CH      BIT(3)
#define N32H7_PIN_F_ANALOG_CH_C    BIT(4)
#define N32H7_PIN_F_ANALOG_CH_DIS  BIT(5)
#define N32H7_PIN_F_DISCONNECTED   BIT(6) /* internal: GPIO_DISCONNECTED -> release pin owner */
#define N32H7_PIN_F_DRIVE_CONFLICT BIT(7) /* drive-strength and drive-strength-microamp both set */
#define N32H7_PIN_F_VALID_MASK     (BIT(0) | BIT(1) | BIT(2) | BIT(3) | \
				    BIT(4) | BIT(5) | BIT(6) | BIT(7))

/** @} */

#endif /* ZEPHYR_INCLUDE_DT_BINDINGS_PINCTRL_N32H7_PINCTRL_H_ */
