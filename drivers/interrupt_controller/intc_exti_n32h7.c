/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT nsing_n32h7_exti

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>
#include <zephyr/pm/device.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/util.h>

#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_lock.h>
#include <n32h7_owner.h>
#include <n32h7_exti_bank.h>
#include <n32h7_exti_table_pure.h>
#if IS_ENABLED(CONFIG_N32H7_DUALCORE)
#include <n32h7_shared.h>
#define N32_EXTI_OWNER_CORE (IS_ENABLED(CONFIG_SOC_N32H787_CM4) ? 1U : 0U)
#endif

#define EXTI_NODE DT_INST(0, nsing_n32h7_exti)

DEVICE_MMIO_TOPLEVEL_STATIC(exti_mmio, DT_DRV_INST(0));

static inline EXTI_Module *exti_regs(void)
{
	return (EXTI_Module *)(uintptr_t)DEVICE_MMIO_TOPLEVEL_GET(exti_mmio);
}

BUILD_ASSERT(DT_NUM_IRQS(EXTI_NODE) == 7);
BUILD_ASSERT(DT_PROP_LEN(EXTI_NODE, line_ranges) == 14);
BUILD_ASSERT(DT_PROP(EXTI_NODE, num_lines) == 91);
BUILD_ASSERT(DT_PROP(EXTI_NODE, num_gpio_lines) == 16);
BUILD_ASSERT(DT_PROP_LEN(EXTI_NODE, interrupt_names) == 7);
BUILD_ASSERT(DT_CLOCKS_CELL(EXTI_NODE, clkid) == N32H7_CLOCK_EXTI);

#define N32_EXTI_CHECK_RANGE(lo, hi, first, count)				\
	BUILD_ASSERT(DT_PROP_BY_IDX(EXTI_NODE, line_ranges, lo) == (first) &&	\
		     DT_PROP_BY_IDX(EXTI_NODE, line_ranges, hi) == (count),	\
		     "EXTI line-ranges mismatch")

N32_EXTI_CHECK_RANGE(0, 1, 0, 1);
N32_EXTI_CHECK_RANGE(2, 3, 1, 1);
N32_EXTI_CHECK_RANGE(4, 5, 2, 1);
N32_EXTI_CHECK_RANGE(6, 7, 3, 1);
N32_EXTI_CHECK_RANGE(8, 9, 4, 1);
N32_EXTI_CHECK_RANGE(10, 11, 5, 5);
N32_EXTI_CHECK_RANGE(12, 13, 10, 6);

#define N32_EXTI_CHECK_IRQ(idx, val)						\
	BUILD_ASSERT(DT_IRQ_BY_IDX(EXTI_NODE, idx, irq) == (val),		\
		     "EXTI interrupt mapping mismatch")

N32_EXTI_CHECK_IRQ(0, 5);
N32_EXTI_CHECK_IRQ(1, 6);
N32_EXTI_CHECK_IRQ(2, 7);
N32_EXTI_CHECK_IRQ(3, 8);
N32_EXTI_CHECK_IRQ(4, 9);
N32_EXTI_CHECK_IRQ(5, 10);
N32_EXTI_CHECK_IRQ(6, 11);


BUILD_ASSERT(ARRAY_SIZE(n32h7_exti_line_table) == N32_EXTI_NUM_LINES);
BUILD_ASSERT(N32_EXTI_NUM_LINES == 91);
BUILD_ASSERT(N32_EXTI_NUM_GPIO_LINES == 16);
#if !IS_ENABLED(CONFIG_N32H7_DUALCORE)
BUILD_ASSERT(!IS_ENABLED(CONFIG_N32H7_LOCK));
BUILD_ASSERT(!IS_ENABLED(CONFIG_N32H7_DCMU_LOCK));
#endif


struct n32_exti_config {
	const struct device *clock_dev;
	clock_control_subsys_t clock_id;
};

struct n32_exti_data {
	const struct n32_exti_config *cfg;
	struct k_spinlock lock;
	bool clocks_on;
	bool saved_valid;
	uint32_t rt[2];
	uint32_t ft[2];
	uint32_t imask[2];
	uint32_t emask[2];
	uint32_t drc_imask[2];
	uint32_t drc_emask[2];
#if IS_ENABLED(CONFIG_N32H7_DUALCORE)
	uint32_t owner_row[N32H7_EXTI_OWNER_WORDS];
	bool owner_valid_snapshot;
#endif
};

static const struct n32_exti_line_info *line_info_get(uint16_t line)
{
	return n32h7_exti_line_info_get_pure(line);
}

static int line_bank_bit(const struct n32_exti_line_info *info,
			 uint8_t *bank, uint8_t *bit)
{
	if (info == NULL || info->kind == N32_EXTI_LINE_RESERVED ||
	    info->reg_bit == 0xFFU) {
		return -EINVAL;
	}
	*bank = info->reg_bit / 32U;
	*bit = info->reg_bit % 32U;
	if (*bank > 1U) {
		return -EINVAL;
	}
	return 0;
}

static int n32_exti_clocks_on(const struct device *dev)
{
	struct n32_exti_data *data = dev->data;
	const struct n32_exti_config *cfg = dev->config;
	k_spinlock_key_t key;
	int ret;

	key = k_spin_lock(&data->lock);
	if (data->clocks_on) {
		k_spin_unlock(&data->lock, key);
		return 0;
	}
	k_spin_unlock(&data->lock, key);
	if (!device_is_ready(cfg->clock_dev)) {
		return -ENODEV;
	}
	ret = clock_control_on(cfg->clock_dev, cfg->clock_id);
	if (ret < 0) {
		return ret;
	}
	ret = clock_control_on(cfg->clock_dev,
		(clock_control_subsys_t)(uintptr_t)N32H7_CLOCK_EXTI_LP);
	if (ret < 0) {
		return ret;
	}
	key = k_spin_lock(&data->lock);
	data->clocks_on = true;
	k_spin_unlock(&data->lock, key);
	return 0;
}

static int validate_line_cfg(uint16_t line, const struct n32_exti_line_info *info,
			     const struct n32_exti_line_config *cfg)
{
	if (cfg == NULL || info == NULL) {
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_RESERVED) {
		return -EINVAL;
	}
	if ((uint32_t)cfg->trigger > N32_EXTI_TRIG_BOTH) {
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_DIRECT) {
		if (cfg->trigger != N32_EXTI_TRIG_NONE &&
		    cfg->trigger != N32_EXTI_TRIG_RISING) {
			return -EINVAL;
		}
		if (info->nvic_connected == 0U && cfg->interrupt_enable) {
			return -ENOTSUP;
		}
	} else {
		if (cfg->event_enable && cfg->trigger == N32_EXTI_TRIG_NONE) {
			return -EINVAL;
		}
	}
	ARG_UNUSED(line);
	return 0;
}

static int exti_precheck_line(uint16_t line, bool configurable_only)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	uint8_t bank, bit;

	if (info == NULL || info->kind == N32_EXTI_LINE_RESERVED) {
		return -EINVAL;
	}
	if (configurable_only && info->kind != N32_EXTI_LINE_CONFIGURABLE) {
		return -EINVAL;
	}
	if (line_bank_bit(info, &bank, &bit) < 0) {
		return -EINVAL;
	}
	return 0;
}

static int exti_precheck_cfg(uint16_t line, uint8_t port, bool is_gpio,
			     const struct n32_exti_line_config *cfg)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	int ret = validate_line_cfg(line, info, cfg);

	if (ret < 0) {
		return ret;
	}
	{
		uint8_t bank, bit;

		if (line_bank_bit(info, &bank, &bit) < 0) {
			return -EINVAL;
		}
	}
	if (info->kind == N32_EXTI_LINE_CONFIGURABLE) {
		if (is_gpio) {
			if (line >= N32_EXTI_NUM_GPIO_LINES || port > 10U ||
			    (port == 10U && line > 7U)) {
				return -EINVAL;
			}
		} else if (line < N32_EXTI_NUM_GPIO_LINES) {
			return -EINVAL;
		}
	} else if (is_gpio) {
		return -EINVAL;
	}
	return 0;
}

static int exti_apply_locked(struct n32_exti_data *data, uint16_t line,
			     const struct n32_exti_line_info *info,
			     const struct n32_exti_line_config *cfg,
			     uint8_t port, bool is_gpio)
{
	k_spinlock_key_t key;
	uint8_t bank, bit;
	uint32_t old_imask, old_emask, old_pend, old_rt = 0U, old_ft = 0U;
	uint32_t old_afio = 0U;
	uint32_t shift = 0U;
	uint32_t code = 0U;
	int ret;

	{
		int vret = validate_line_cfg(line, info, cfg);

		if (vret < 0) {
			return vret;
		}
	}
	if (!data->clocks_on) {
		return -ENODEV;
	}
	if (line_bank_bit(info, &bank, &bit) < 0) {
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_CONFIGURABLE) {
		if (is_gpio) {
			if (line >= N32_EXTI_NUM_GPIO_LINES || port > 10U) {
				return -EINVAL;
			}
			if (port == 10U && line > 7U) {
				return -EINVAL;
			}
		} else {
			if (line < N32_EXTI_NUM_GPIO_LINES) {
				return -EINVAL;
			}
			port = N32H7_OWNER_PORT_NONE;
		}
	} else if (is_gpio) {
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_CONFIGURABLE) {
		ret = n32h7_owner_exti_peer_conflict_locked(line,
				is_gpio ? port : N32H7_OWNER_PORT_NONE,
				cfg->trigger);
		if (ret < 0) {
			return ret;
		}
	}
	key = k_spin_lock(&data->lock);
	if (info->kind == N32_EXTI_LINE_DIRECT) {
		volatile uint32_t *im = n32h7_exti_imask_drc(bank);
		volatile uint32_t *em = n32h7_exti_emask_drc(bank);

		if (cfg->interrupt_enable) {
			*im |= BIT(bit);
		} else {
			*im &= ~BIT(bit);
		}
		if (cfg->event_enable) {
			*em |= BIT(bit);
		} else {
			*em &= ~BIT(bit);
		}
		k_spin_unlock(&data->lock, key);
		return 0;
	}
	old_imask = *n32h7_exti_imask(bank);
	old_emask = *n32h7_exti_emask(bank);
	old_pend = *n32h7_exti_pend(bank);
	old_rt = exti_regs()->RT_CFG[bank];
	old_ft = exti_regs()->FT_CFG[bank];
	/* Clear the current-core masks before changing source or trigger so
	 * the reconfigured line cannot fire against the old configuration.
	 */
	*n32h7_exti_imask(bank) &= ~BIT(bit);
	*n32h7_exti_emask(bank) &= ~BIT(bit);
	if (is_gpio) {
		const uint32_t idx = line / 4U;

		shift = (line % 4U) * 8U;
		old_afio = AFIO->EXTI_CFG[idx];
		code = (uint32_t)line * 11U + port;
		AFIO->EXTI_CFG[idx] = (old_afio & ~(0xFFU << shift)) |
				      (code << shift);
		{
			uint32_t rb = (AFIO->EXTI_CFG[idx] >> shift) & 0xFFU;

			if (rb != code || (rb / 11U) != line) {
				AFIO->EXTI_CFG[idx] = old_afio;
				*n32h7_exti_imask(bank) = old_imask;
				*n32h7_exti_emask(bank) = old_emask;
				exti_regs()->RT_CFG[bank] = old_rt;
				exti_regs()->FT_CFG[bank] = old_ft;
				if ((old_pend & BIT(bit)) == 0U) {
					*n32h7_exti_pend(bank) = BIT(bit);
				}
				k_spin_unlock(&data->lock, key);
				return -EIO;
			}
		}
	}
	exti_regs()->RT_CFG[bank] &= ~BIT(bit);
	exti_regs()->FT_CFG[bank] &= ~BIT(bit);
	if (cfg->trigger == N32_EXTI_TRIG_RISING ||
	    cfg->trigger == N32_EXTI_TRIG_BOTH) {
		exti_regs()->RT_CFG[bank] |= BIT(bit);
	}
	if (cfg->trigger == N32_EXTI_TRIG_FALLING ||
	    cfg->trigger == N32_EXTI_TRIG_BOTH) {
		exti_regs()->FT_CFG[bank] |= BIT(bit);
	}
	/* Clear stale pending for this line before enabling mask. */
	*n32h7_exti_pend(bank) = BIT(bit);
	if (cfg->interrupt_enable) {
		*n32h7_exti_imask(bank) |= BIT(bit);
	}
	if (cfg->event_enable) {
		*n32h7_exti_emask(bank) |= BIT(bit);
	}
	if (info->kind == N32_EXTI_LINE_CONFIGURABLE) {
		n32h7_owner_exti_set_self_locked(line,
				is_gpio ? port : N32H7_OWNER_PORT_NONE,
				cfg->trigger);
	}
	k_spin_unlock(&data->lock, key);
	return 0;
}

int n32_exti_configure_line_locked(uint16_t line,
				   const struct n32_exti_line_config *cfg)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;

	return exti_apply_locked(data, line, info, cfg, N32H7_OWNER_PORT_NONE, false);
}

int n32_exti_gpio_configure_locked(uint16_t line, uint8_t port,
				   const struct n32_exti_line_config *cfg)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;

	return exti_apply_locked(data, line, info, cfg, port, true);
}

int n32_exti_configure_line(uint16_t line, const struct n32_exti_line_config *cfg)
{
	struct n32h7_lock_token tok;
	int ret = exti_precheck_cfg(line, N32H7_OWNER_PORT_NONE, false, cfg);

	if (ret < 0) {
		return ret;
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		return ret;
	}
	ret = n32_exti_configure_line_locked(line, cfg);
	n32h7_lock_release(&tok);
	return ret;
}

int n32_exti_gpio_configure(uint16_t line, uint8_t port,
			    const struct n32_exti_line_config *cfg)
{
	struct n32h7_lock_token tok;
	int ret = exti_precheck_cfg(line, port, true, cfg);

	if (ret < 0) {
		return ret;
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		return ret;
	}
	ret = n32_exti_gpio_configure_locked(line, port, cfg);
	n32h7_lock_release(&tok);
	return ret;
}

int n32_exti_disable_line_locked(uint16_t line)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;
	k_spinlock_key_t key;
	uint8_t bank, bit;
	int ret;

	if (info == NULL || info->kind == N32_EXTI_LINE_RESERVED) {
		return -EINVAL;
	}
	if (line_bank_bit(info, &bank, &bit) < 0) {
		return -EINVAL;
	}
	if (!data->clocks_on) {
		return -ENODEV;
	}
	key = k_spin_lock(&data->lock);
	if (info->kind == N32_EXTI_LINE_DIRECT) {
		*n32h7_exti_imask_drc(bank) &= ~BIT(bit);
		*n32h7_exti_emask_drc(bank) &= ~BIT(bit);
		k_spin_unlock(&data->lock, key);
		return 0;
	}
	*n32h7_exti_imask(bank) &= ~BIT(bit);
	*n32h7_exti_emask(bank) &= ~BIT(bit);
	*n32h7_exti_pend(bank) = BIT(bit);
	n32h7_owner_exti_clear_self_locked(line);
	if (!n32h7_owner_exti_peer_owns_locked(line)) {
		exti_regs()->RT_CFG[bank] &= ~BIT(bit);
		exti_regs()->FT_CFG[bank] &= ~BIT(bit);
	}
	k_spin_unlock(&data->lock, key);
	ret = 0;
	return ret;
}

int n32_exti_disable_line(uint16_t line)
{
	struct n32h7_lock_token tok;
	int ret = exti_precheck_line(line, false);

	if (ret < 0) {
		return ret;
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		return ret;
	}
	ret = n32_exti_disable_line_locked(line);
	n32h7_lock_release(&tok);
	return ret;
}

int n32_exti_set_interrupt_mask_locked(uint16_t line, bool enable)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;
	k_spinlock_key_t key;
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind == N32_EXTI_LINE_RESERVED || ret < 0) {
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_DIRECT && enable &&
	    info->nvic_connected == 0U) {
		return -ENOTSUP;
	}
	key = k_spin_lock(&data->lock);
	if (info->kind == N32_EXTI_LINE_DIRECT) {
		if (enable) {
			*n32h7_exti_imask_drc(bank) |= BIT(bit);
		} else {
			*n32h7_exti_imask_drc(bank) &= ~BIT(bit);
		}
	} else if (enable) {
		*n32h7_exti_imask(bank) |= BIT(bit);
	} else {
		*n32h7_exti_imask(bank) &= ~BIT(bit);
	}
	k_spin_unlock(&data->lock, key);
	return 0;
}

int n32_exti_set_interrupt_mask(uint16_t line, bool enable)
{
	return n32_exti_set_interrupt_mask_locked(line, enable);
}

int n32_exti_get_interrupt_mask(uint16_t line, bool *enable)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind == N32_EXTI_LINE_RESERVED || ret < 0 ||
	    enable == NULL) {
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_DIRECT) {
		*enable = (*n32h7_exti_imask_drc(bank) & BIT(bit)) != 0U;
	} else {
		*enable = (*n32h7_exti_imask(bank) & BIT(bit)) != 0U;
	}
	return 0;
}

int n32_exti_set_event_mask_locked(uint16_t line, bool enable)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;
	k_spinlock_key_t key;
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind == N32_EXTI_LINE_RESERVED || ret < 0) {
		return -EINVAL;
	}
	key = k_spin_lock(&data->lock);
	if (info->kind == N32_EXTI_LINE_CONFIGURABLE && enable &&
	    (((exti_regs()->RT_CFG[bank] | exti_regs()->FT_CFG[bank]) & BIT(bit)) == 0U)) {
		k_spin_unlock(&data->lock, key);
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_DIRECT) {
		if (enable) {
			*n32h7_exti_emask_drc(bank) |= BIT(bit);
		} else {
			*n32h7_exti_emask_drc(bank) &= ~BIT(bit);
		}
	} else if (enable) {
		*n32h7_exti_emask(bank) |= BIT(bit);
	} else {
		*n32h7_exti_emask(bank) &= ~BIT(bit);
	}
	k_spin_unlock(&data->lock, key);
	return 0;
}

int n32_exti_set_event_mask(uint16_t line, bool enable)
{
	struct n32h7_lock_token tok;
	int ret = exti_precheck_line(line, false);

	if (ret < 0) {
		return ret;
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		return ret;
	}
	ret = n32_exti_set_event_mask_locked(line, enable);
	n32h7_lock_release(&tok);
	return ret;
}

int n32_exti_get_event_mask(uint16_t line, bool *enable)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind == N32_EXTI_LINE_RESERVED || ret < 0 ||
	    enable == NULL) {
		return -EINVAL;
	}
	if (info->kind == N32_EXTI_LINE_DIRECT) {
		*enable = (*n32h7_exti_emask_drc(bank) & BIT(bit)) != 0U;
	} else {
		*enable = (*n32h7_exti_emask(bank) & BIT(bit)) != 0U;
	}
	return 0;
}

int n32_exti_clear_pending(uint16_t line)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind != N32_EXTI_LINE_CONFIGURABLE || ret < 0) {
		return -EINVAL;
	}
	*n32h7_exti_pend(bank) = BIT(bit);
	return 0;
}

int n32_exti_is_pending(uint16_t line, bool *pending)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind != N32_EXTI_LINE_CONFIGURABLE ||
	    ret < 0 || pending == NULL) {
		return -EINVAL;
	}
	*pending = (*n32h7_exti_pend(bank) & BIT(bit)) != 0U;
	return 0;
}

uint32_t n32_exti_get_pending_bank0(void)
{
	/* Read-only 32-bit snapshot of the current core's pending register;
	 * no read-modify-write or shared state update is performed.
	 */
	return *n32h7_exti_pend(0) & 0xFFFFU;
}

int n32_exti_sw_interrupt_locked(uint16_t line)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;
	k_spinlock_key_t key;
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind != N32_EXTI_LINE_CONFIGURABLE || ret < 0) {
		return -EINVAL;
	}
	if (!data->clocks_on) {
		return -ENODEV;
	}
	key = k_spin_lock(&data->lock);
	exti_regs()->SWIE[bank] = BIT(bit);
	k_spin_unlock(&data->lock, key);
	return 0;
}

int n32_exti_sw_interrupt(uint16_t line)
{
	struct n32h7_lock_token tok;
	int ret = exti_precheck_line(line, true);

	if (ret < 0) {
		return ret;
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		return ret;
	}
	ret = n32_exti_sw_interrupt_locked(line);
	n32h7_lock_release(&tok);
	return ret;
}

int n32_exti_drc_configure_locked(uint16_t line, bool interrupt_enable,
				  bool event_enable)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;
	k_spinlock_key_t key;
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind != N32_EXTI_LINE_DIRECT || ret < 0) {
		return -EINVAL;
	}
	if (info->nvic_connected == 0U && interrupt_enable) {
		return -ENOTSUP;
	}
	key = k_spin_lock(&data->lock);
	if (interrupt_enable) {
		*n32h7_exti_imask_drc(bank) |= BIT(bit);
	} else {
		*n32h7_exti_imask_drc(bank) &= ~BIT(bit);
	}
	if (event_enable) {
		*n32h7_exti_emask_drc(bank) |= BIT(bit);
	} else {
		*n32h7_exti_emask_drc(bank) &= ~BIT(bit);
	}
	k_spin_unlock(&data->lock, key);
	return 0;
}

int n32_exti_drc_configure(uint16_t line, bool interrupt_enable, bool event_enable)
{
	return n32_exti_drc_configure_locked(line, interrupt_enable, event_enable);
}

int n32_exti_drc_get_mask(uint16_t line, bool *interrupt_enable, bool *event_enable)
{
	const struct n32_exti_line_info *info = line_info_get(line);
	uint8_t bank, bit;
	int ret = line_bank_bit(info, &bank, &bit);

	if (info == NULL || info->kind != N32_EXTI_LINE_DIRECT || ret < 0 ||
	    interrupt_enable == NULL || event_enable == NULL) {
		return -EINVAL;
	}
	*interrupt_enable = (*n32h7_exti_imask_drc(bank) & BIT(bit)) != 0U;
	*event_enable = (*n32h7_exti_emask_drc(bank) & BIT(bit)) != 0U;
	return 0;
}

int n32_exti_tssel_select_locked(uint8_t line)
{
	const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(exti));
	struct n32_exti_data *data = dev->data;
	k_spinlock_key_t key;
	uint32_t v;

	if (line > 15U) {
		return -EINVAL;
	}
	if (!data->clocks_on) {
		return -ENODEV;
	}
	key = k_spin_lock(&data->lock);
	v = exti_regs()->TSSEL;
	v = (v & ~(0xFU << 8)) | ((uint32_t)line << 8);
	exti_regs()->TSSEL = v;
	k_spin_unlock(&data->lock, key);
	return 0;
}

int n32_exti_tssel_select(uint8_t line)
{
	struct n32h7_lock_token tok;
	int ret;

	if (line > 15U) {
		return -EINVAL;
	}
	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		return ret;
	}
	ret = n32_exti_tssel_select_locked(line);
	n32h7_lock_release(&tok);
	return ret;
}

int n32_exti_tssel_get(uint8_t *line)
{
	if (line == NULL) {
		return -EINVAL;
	}
	/* Single 32-bit read-only snapshot; writers serialize via the global
	 * lock and data->lock, so a lockless read returns a coherent value.
	 */
	*line = (uint8_t)((exti_regs()->TSSEL >> 8) & 0xFU);
	return 0;
}

int n32_exti_gpio_get_source(uint16_t line, uint8_t *port)
{
	uint32_t word;
	uint8_t code;

	if (line >= N32_EXTI_NUM_GPIO_LINES || port == NULL) {
		return -EINVAL;
	}
	/* Read-only 32-bit snapshot of the shared AFIO source register. */
	word = AFIO->EXTI_CFG[line / 4U];
	code = (uint8_t)((word >> ((line % 4U) * 8U)) & 0xFFU);
	if (code >= 0xB0U || (code / 11U) != line) {
		return -EIO;
	}
	if ((code % 11U) > 10U || ((code % 11U) == 10U && line > 7U)) {
		return -EIO;
	}
	*port = (uint8_t)(code % 11U);
	return 0;
}

int n32_exti_get_line_info(uint16_t line, struct n32_exti_line_info *info)
{
	const struct n32_exti_line_info *src = line_info_get(line);

	if (src == NULL || info == NULL) {
		return -EINVAL;
	}
	*info = *src;
	return 0;
}

static int n32_exti_pm_action(const struct device *dev,
			      enum pm_device_action action)
{
	struct n32_exti_data *data = dev->data;
	struct n32h7_lock_token tok;
	k_spinlock_key_t key;
	int ret;

	switch (action) {
	case PM_DEVICE_ACTION_TURN_ON:
	case PM_DEVICE_ACTION_TURN_OFF:
		return 0;
	case PM_DEVICE_ACTION_SUSPEND:
		ret = n32h7_lock_acquire(&tok);
		if (ret < 0) {
			return ret;
		}
		key = k_spin_lock(&data->lock);
		data->rt[0] = exti_regs()->RT_CFG[0];
		data->rt[1] = exti_regs()->RT_CFG[1];
		data->ft[0] = exti_regs()->FT_CFG[0];
		data->ft[1] = exti_regs()->FT_CFG[1];
		data->imask[0] = *n32h7_exti_imask(0);
		data->imask[1] = *n32h7_exti_imask(1);
		data->emask[0] = *n32h7_exti_emask(0);
		data->emask[1] = *n32h7_exti_emask(1);
		data->drc_imask[0] = *n32h7_exti_imask_drc(0);
		data->drc_imask[1] = *n32h7_exti_imask_drc(1);
		data->drc_emask[0] = *n32h7_exti_emask_drc(0);
		data->drc_emask[1] = *n32h7_exti_emask_drc(1);
#if IS_ENABLED(CONFIG_N32H7_DUALCORE)
		{
			volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

			data->owner_valid_snapshot =
				shared->magic == N32H7_SHARED_MAGIC &&
				shared->version == N32H7_SHARED_VERSION &&
				shared->exti_owner_valid[N32_EXTI_OWNER_CORE][0] ==
				N32H7_EXTI_OWNER_VALID_MAGIC &&
				shared->exti_owner_valid[N32_EXTI_OWNER_CORE][1] ==
				shared->reset_generation;
			for (uint8_t i = 0U; i < N32H7_EXTI_OWNER_WORDS; i++) {
				data->owner_row[i] =
					shared->exti_owner[N32_EXTI_OWNER_CORE][i];
			}
		}
#endif
		data->saved_valid = true;
		k_spin_unlock(&data->lock, key);
		n32h7_lock_release(&tok);
		return 0;
	case PM_DEVICE_ACTION_RESUME:
		ret = n32_exti_clocks_on(dev);
		if (ret < 0) {
			return ret;
		}
		ret = n32h7_lock_acquire(&tok);
		if (ret < 0) {
			return ret;
		}
		key = k_spin_lock(&data->lock);
		if (data->saved_valid) {
			*n32h7_exti_imask(0) = data->imask[0];
			*n32h7_exti_imask(1) = data->imask[1];
			*n32h7_exti_emask(0) = data->emask[0];
			*n32h7_exti_emask(1) = data->emask[1];
			*n32h7_exti_imask_drc(0) = data->drc_imask[0];
			*n32h7_exti_imask_drc(1) = data->drc_imask[1];
			*n32h7_exti_emask_drc(0) = data->drc_emask[0];
			*n32h7_exti_emask_drc(1) = data->drc_emask[1];
			for (uint16_t line = 0U; line < N32_EXTI_NUM_LINES; line++) {
				const struct n32_exti_line_info *info = line_info_get(line);
				uint8_t bank, bit;

				if (info == NULL || info->kind != N32_EXTI_LINE_CONFIGURABLE ||
				    line_bank_bit(info, &bank, &bit) < 0) {
					continue;
				}
#if IS_ENABLED(CONFIG_N32H7_DUALCORE)
				if (!data->owner_valid_snapshot ||
				    (data->owner_row[line / 32U] &
				     BIT(line % 32U)) == 0U ||
				    !n32h7_owner_exti_self_owns_locked(line) ||
				    n32h7_owner_exti_peer_owns_locked(line)) {
					continue;
				}
#endif
				if (data->rt[bank] & BIT(bit)) {
					exti_regs()->RT_CFG[bank] |= BIT(bit);
				} else {
					exti_regs()->RT_CFG[bank] &= ~BIT(bit);
				}
				if (data->ft[bank] & BIT(bit)) {
					exti_regs()->FT_CFG[bank] |= BIT(bit);
				} else {
					exti_regs()->FT_CFG[bank] &= ~BIT(bit);
				}
			}
			data->saved_valid = false;
		}
		k_spin_unlock(&data->lock, key);
		n32h7_lock_release(&tok);
		return 0;
	default:
		return -ENOTSUP;
	}
}

static int n32_exti_init(const struct device *dev)
{
	struct n32_exti_data *data = dev->data;
	struct n32h7_lock_token tok;
	k_spinlock_key_t key;
	int ret;

	DEVICE_MMIO_TOPLEVEL_MAP(exti_mmio, K_MEM_CACHE_NONE);
	data->clocks_on = false;
	data->saved_valid = false;
	ret = pm_device_driver_init(dev, n32_exti_pm_action);
	if (ret < 0) {
		return ret;
	}
	ret = n32_exti_clocks_on(dev);
	if (ret < 0) {
		return ret;
	}
	if (DT_PROP_OR(EXTI_NODE, nsing_exti_filter_bypass, 0)) {
		ret = n32h7_lock_acquire(&tok);
		if (ret < 0) {
			return ret;
		}
		key = k_spin_lock(&data->lock);
		AFIO->RMP_CFG |= BIT(30);
		if ((AFIO->RMP_CFG & BIT(30)) == 0U) {
			k_spin_unlock(&data->lock, key);
			n32h7_lock_release(&tok);
			return -EIO;
		}
		k_spin_unlock(&data->lock, key);
		n32h7_lock_release(&tok);
	}
	return 0;
}

static const struct n32_exti_config n32_exti_cfg = {
	.clock_dev = DEVICE_DT_GET(DT_INST_CLOCKS_CTLR(0)),
	.clock_id = (clock_control_subsys_t)(uintptr_t)DT_INST_CLOCKS_CELL(0, clkid),
};

static struct n32_exti_data n32_exti_dev_data;

PM_DEVICE_DT_INST_DEFINE(0, n32_exti_pm_action);
DEVICE_DT_INST_DEFINE(0, n32_exti_init, PM_DEVICE_DT_INST_GET(0),
		      &n32_exti_dev_data, &n32_exti_cfg, PRE_KERNEL_1,
		      CONFIG_INTC_INIT_PRIORITY, NULL);
