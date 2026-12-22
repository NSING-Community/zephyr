/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_GPIOPORT_PURE_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_GPIOPORT_PURE_H_

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/dt-bindings/pinctrl/n32h7-pinctrl.h>
#include <zephyr/sys/util.h>

#define N32H7_GPIO_PORT_COUNT 11U
#define N32H7_GPIO_PINS_MAX   16U
#define N32H7_GPIO_PULL_NONE  0U
#define N32H7_GPIO_PULL_UP    1U
#define N32H7_GPIO_PULL_DOWN  2U

#define N32H7_PURE_BIT(n) (1UL << (n))

#ifndef N32H7_SLEW_KEEP
#define N32H7_SLEW_KEEP 0xFFU
#define N32H7_SLEW_FAST 0U
#define N32H7_SLEW_SLOW 1U
#endif

enum n32h7_pad_type {
	N32H7_PAD_3V3 = 0,
	N32H7_PAD_5V,
	N32H7_PAD_HS,
};

struct n32h7_anaen_desc {
	uint8_t reg_plus1;
	uint8_t bit;
	uint8_t cbit_plus1;
};

struct n32h7_hs_pin {
	uint8_t port;
	uint8_t pin;
	uint8_t idx;
};

static inline uint8_t n32h7_gpioport_pin_count_pure(uint8_t port)
{
	static const uint8_t pin_counts[N32H7_GPIO_PORT_COUNT] = {
		16U, 16U, 16U, 16U, 16U, 16U, 16U, 16U, 16U, 16U, 8U,
	};

	return (port < N32H7_GPIO_PORT_COUNT) ? pin_counts[port] : 0U;
}

static const struct n32h7_anaen_desc anaen_map[11][16] = {
	[0] = { [0] = {1, 1, 1}, [1] = {1, 3, 3}, [2] = {1, 4, 0},
		[3] = {1, 5, 0}, [4] = {1, 6, 0}, [5] = {1, 7, 0},
		[6] = {1, 8, 0}, [7] = {1, 9, 0} },
	[1] = { [0] = {2, 0, 0}, [1] = {2, 1, 0} },
	[2] = { [0] = {3, 0, 0}, [1] = {3, 1, 0}, [2] = {3, 2, 4},
		[3] = {3, 4, 6}, [4] = {3, 6, 0}, [5] = {3, 7, 0},
		[6] = {3, 8, 0}, [8] = {3, 9, 0}, [13] = {3, 10, 0} },
	[5] = { [3] = {4, 0, 0}, [4] = {4, 1, 0}, [5] = {4, 2, 0},
		[6] = {4, 3, 0}, [7] = {4, 4, 0}, [8] = {4, 5, 0},
		[9] = {4, 6, 0}, [10] = {4, 7, 0}, [11] = {4, 8, 0},
		[12] = {4, 9, 0}, [13] = {4, 10, 0}, [14] = {4, 11, 0} },
	[7] = { [2] = {5, 0, 0}, [3] = {5, 1, 0}, [4] = {5, 2, 0},
		[5] = {5, 3, 0} },
	[8] = { [8] = {6, 0, 0}, [15] = {6, 1, 0} },
	[9] = { [0] = {7, 0, 0}, [3] = {7, 1, 0}, [4] = {7, 2, 0},
		[5] = {7, 3, 0}, [6] = {7, 4, 0}, [7] = {7, 5, 0} },
};



static const struct n32h7_hs_pin hs_pins[] = {
	{0, 4, 0}, {0, 5, 1}, {0, 7, 2},
	{1, 5, 3}, {1, 6, 4}, {1, 14, 5}, {1, 15, 6},
	{2, 0, 7}, {2, 2, 8}, {2, 3, 9}, {2, 4, 10}, {2, 5, 11}, {2, 12, 12},
	{3, 0, 13}, {3, 1, 14}, {3, 2, 15}, {3, 8, 16}, {3, 9, 17},
	{3, 10, 18}, {3, 14, 19}, {3, 15, 20},
	{4, 0, 21}, {4, 1, 22}, {4, 7, 23}, {4, 8, 24}, {4, 9, 25},
	{4, 10, 26}, {4, 11, 27}, {4, 12, 28}, {4, 13, 29},
	{4, 14, 30}, {4, 15, 31},
	{5, 0, 32}, {5, 1, 33}, {5, 2, 34}, {5, 3, 35}, {5, 4, 36},
	{5, 5, 37}, {5, 11, 38}, {5, 12, 39}, {5, 13, 40},
	{5, 14, 41}, {5, 15, 42},
	{6, 0, 43}, {6, 1, 44}, {6, 2, 45}, {6, 4, 46}, {6, 5, 47},
	{6, 8, 48}, {6, 15, 49},
	{7, 2, 50}, {7, 3, 51}, {7, 5, 52}, {7, 6, 53}, {7, 7, 54},
	{7, 8, 55}, {7, 9, 56}, {7, 10, 57}, {7, 11, 58}, {7, 12, 59},
	{7, 13, 60}, {7, 14, 61}, {7, 15, 62},
	{8, 0, 63}, {8, 1, 64}, {8, 2, 65}, {8, 3, 66}, {8, 4, 67},
	{8, 5, 68}, {8, 6, 69}, {8, 7, 70}, {8, 9, 71}, {8, 10, 72},
};

static const uint16_t pad_5v[11] = {
	[0] = 0xFD00, [1] = 0x0218, [2] = 0xE1C0, [3] = 0x0008,
	[4] = 0x0050, [6] = 0x0008, [7] = 0x0013, [8] = 0x8100,
	[9] = 0xFFF9, [10] = 0x0007,
};

static inline const struct n32h7_anaen_desc *
n32h7_gpioport_anaen_pure(uint8_t port, uint8_t pin)
{
	if (port >= N32H7_GPIO_PORT_COUNT || pin >= N32H7_GPIO_PINS_MAX) {
		return NULL;
	}
	if (anaen_map[port][pin].reg_plus1 == 0U) {
		return NULL;
	}
	return &anaen_map[port][pin];
}

static inline int n32h7_gpioport_hs_index_pure(uint8_t port, uint8_t pin)
{
	for (size_t i = 0U; i < ARRAY_SIZE(hs_pins); i++) {
		if (hs_pins[i].port == port && hs_pins[i].pin == pin) {
			return (int)hs_pins[i].idx;
		}
	}
	return -1;
}

static inline enum n32h7_pad_type n32h7_gpioport_pad_type_pure(uint8_t port, uint8_t pin)
{
	if (port >= N32H7_GPIO_PORT_COUNT || pin >= N32H7_GPIO_PINS_MAX) {
		return N32H7_PAD_3V3;
	}
	if (n32h7_gpioport_hs_index_pure(port, pin) >= 0) {
		return N32H7_PAD_HS;
	}
	if ((pad_5v[port] & N32H7_PURE_BIT(pin)) != 0U) {
		return N32H7_PAD_5V;
	}
	return N32H7_PAD_3V3;
}

static inline int n32h7_gpioport_ds_encode_pure(enum n32h7_pad_type pad,
						uint16_t drive_ua, uint8_t *ds,
						bool *dsn, bool *dsp)
{
	if (ds == NULL || dsn == NULL || dsp == NULL) {
		return -EINVAL;
	}
	*dsn = false;
	*dsp = false;
	switch (pad) {
	case N32H7_PAD_3V3:
		switch (drive_ua) {
		case 2000U:
			*ds = 0U;
			return 0;
		case 8000U:
			*ds = 1U;
			return 0;
		case 4000U:
			*ds = 2U;
			return 0;
		case 12000U:
			*ds = 3U;
			return 0;
		default:
			return -EINVAL;
		}
	case N32H7_PAD_5V:
		switch (drive_ua) {
		case 1000U:
			*ds = 0U;
			return 0;
		case 4000U:
			*ds = 1U;
			return 0;
		case 2000U:
			*ds = 2U;
			return 0;
		case 6000U:
			*ds = 3U;
			return 0;
		default:
			return -EINVAL;
		}
	case N32H7_PAD_HS:
		switch (drive_ua) {
		case 1000U:
			*ds = 0U;
			return 0;
		case 2000U:
			*ds = 0U;
			*dsn = true;
			*dsp = true;
			return 0;
		case 8000U:
			*ds = 1U;
			return 0;
		case 4000U:
			*ds = 2U;
			return 0;
		case 5000U:
			*ds = 2U;
			*dsn = true;
			*dsp = true;
			return 0;
		case 12000U:
			*ds = 3U;
			return 0;
		default:
			return -EINVAL;
		}
	default:
		return -EINVAL;
	}
}


static inline int n32h7_gpioport_validate_pin_pure(uint8_t port, uint8_t pin,
						   uint32_t v, uint16_t drive_ua,
						   uint8_t flags, uint8_t slew)
{
	const uint32_t mode = (v & N32H7_CFG_MODE_Msk) >> 2;
	const uint32_t pull = v & N32H7_CFG_PULL_Msk;
	const bool af_en = (v & N32H7_PIN_AF_EN) != 0U;
	const bool od = (v & N32H7_PIN_OPEN_DRAIN) != 0U;
	const bool out_valid = (v & N32H7_PIN_OUTPUT_VALID) != 0U;
	const bool out_high = (v & N32H7_PIN_OUTPUT_HIGH) != 0U;
	enum n32h7_pad_type pad;
	uint8_t ds;
	bool dsn;
	bool dsp;

	if (port >= N32H7_GPIO_PORT_COUNT ||
	    pin >= n32h7_gpioport_pin_count_pure(port)) {
		return -EINVAL;
	}
	if ((v & (N32H7_PURE_BIT(27) | N32H7_PURE_BIT(28) |
		  N32H7_PURE_BIT(29) | N32H7_PURE_BIT(31))) != 0U) {
		return -EINVAL;
	}
	if ((flags & ~N32H7_PIN_F_VALID_MASK) != 0U) {
		return -EINVAL;
	}
	if ((flags & N32H7_PIN_F_DRIVE_CONFLICT) != 0U) {
		return -EINVAL;
	}
	if (mode > N32H7_GPIO_MODE_ANALOG || pull == 3U) {
		return -EINVAL;
	}
	if (mode == N32H7_GPIO_MODE_ANALOG) {
		if (pull != N32H7_GPIO_PULL_NONE || od || out_valid || af_en) {
			return -EINVAL;
		}
	}
	if (mode == N32H7_GPIO_MODE_AF && !af_en) {
		return -EINVAL;
	}
	if (af_en && mode != N32H7_GPIO_MODE_AF &&
	    mode != N32H7_GPIO_MODE_INPUT) {
		return -EINVAL;
	}
	if (out_valid && mode != N32H7_GPIO_MODE_OUTPUT &&
	    mode != N32H7_GPIO_MODE_AF) {
		return -EINVAL;
	}
	if (out_high && !out_valid) {
		return -EINVAL;
	}
	if (od && mode != N32H7_GPIO_MODE_OUTPUT &&
	    mode != N32H7_GPIO_MODE_AF) {
		return -EINVAL;
	}
	pad = n32h7_gpioport_pad_type_pure(port, pin);
	if ((flags & (N32H7_PIN_F_HS_MODE | N32H7_PIN_F_HS_MODE_DIS |
			    N32H7_PIN_F_HS_VREF_DIS)) != 0U) {
		if (pad != N32H7_PAD_HS) {
			return -EINVAL;
		}
		if ((flags & N32H7_PIN_F_HS_MODE) &&
		    (flags & N32H7_PIN_F_HS_MODE_DIS)) {
			return -EINVAL;
		}
		if ((flags & N32H7_PIN_F_HS_VREF_DIS) &&
		    !(flags & N32H7_PIN_F_HS_MODE)) {
			return -EINVAL;
		}
	}
	if ((flags & (N32H7_PIN_F_ANALOG_CH |
			    N32H7_PIN_F_ANALOG_CH_C |
			    N32H7_PIN_F_ANALOG_CH_DIS)) != 0U) {
		if (mode != N32H7_GPIO_MODE_ANALOG) {
			return -EINVAL;
		}
		if ((flags & N32H7_PIN_F_ANALOG_CH_DIS) &&
		    (flags & (N32H7_PIN_F_ANALOG_CH |
				    N32H7_PIN_F_ANALOG_CH_C))) {
			return -EINVAL;
		}
		if ((flags & N32H7_PIN_F_ANALOG_CH_C) &&
		    !((port == 0U && (pin == 0U || pin == 1U)) ||
		      (port == 2U && (pin == 2U || pin == 3U)))) {
			return -EINVAL;
		}
	}
	if (drive_ua != 0U) {
		if (n32h7_gpioport_ds_encode_pure(pad, drive_ua, &ds, &dsn,
						 &dsp) < 0) {
			return -EINVAL;
		}
	}
	if (slew != N32H7_SLEW_KEEP && slew != N32H7_SLEW_FAST &&
	    slew != N32H7_SLEW_SLOW) {
		return -EINVAL;
	}
	if ((flags & N32H7_PIN_F_DISCONNECTED) != 0U) {
		if (mode != N32H7_GPIO_MODE_ANALOG ||
		    pull != N32H7_GPIO_PULL_NONE || od || out_valid || af_en ||
		    drive_ua != 0U || slew != N32H7_SLEW_KEEP ||
		    (flags & (N32H7_PIN_F_ANALOG_CH |
				    N32H7_PIN_F_ANALOG_CH_C |
				    N32H7_PIN_F_ANALOG_CH_DIS |
				    N32H7_PIN_F_HS_MODE |
				    N32H7_PIN_F_HS_VREF_DIS |
				    N32H7_PIN_F_HS_MODE_DIS)) != 0U) {
			return -EINVAL;
		}
	}
	return 0;
}


#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_GPIOPORT_PURE_H_ */
