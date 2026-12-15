/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 *
 * N32H7 comparator (COMP) driver.
 *
 * Four comparators share the APB5 COMP block.  Each Zephyr comparator
 * device points at its COMPx_CTRL register; the shared status and interrupt
 * registers are addressed through the COMP module.
 */

#define DT_DRV_COMPAT nsing_n32h7_comp

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/comparator.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/util_macro.h>

#include <n32h7xx_comp.h>

LOG_MODULE_REGISTER(comp_n32h7, CONFIG_COMPARATOR_LOG_LEVEL);

#define N32H7_COMP_BASE_ADDR 0x58004800U
#define N32H7_COMP_STRIDE    0x10U

#define N32H7_COMP_SEL_INVALID 0xFFFFFFFFU
#define N32H7_COMP_INVALID     0xFFU

/* Keep this order in sync with the enum list in nsing,n32h7-comp.yaml. */
enum n32h7_comp_input {
	N32H7_COMP_IN_PB0,
	N32H7_COMP_IN_PB1,
	N32H7_COMP_IN_PB2,
	N32H7_COMP_IN_PC4,
	N32H7_COMP_IN_PE7,
	N32H7_COMP_IN_PE9,
	N32H7_COMP_IN_PE10,
	N32H7_COMP_IN_PE11,
	N32H7_COMP_IN_PF1,
	N32H7_COMP_IN_PF2,
	N32H7_COMP_IN_PF3,
	N32H7_COMP_IN_PF5,
	N32H7_COMP_IN_PF6,
	N32H7_COMP_IN_PF7,
	N32H7_COMP_IN_PF8,
	N32H7_COMP_IN_PF10,
	N32H7_COMP_IN_PF14,
	N32H7_COMP_IN_PF15,
	N32H7_COMP_IN_PH6,
	N32H7_COMP_IN_PH7,
	N32H7_COMP_IN_PH9,
	N32H7_COMP_IN_PH10,
	N32H7_COMP_IN_VREF1,
	N32H7_COMP_IN_VREF2,
	N32H7_COMP_IN_DAC1,
	N32H7_COMP_IN_DAC2,
	N32H7_COMP_IN_DAC3,
	N32H7_COMP_IN_DAC4,
	N32H7_COMP_IN_DAC5,
	N32H7_COMP_IN_DAC6,
	N32H7_COMP_IN_COUNT,
};

struct n32h7_comp_config {
	uint8_t idx;
	const struct device *clk;
	clock_control_subsys_t clk_id;
	uint8_t vp_idx;
	uint8_t vm_idx;
	uint8_t hyst_idx;
	bool invert;
	uint32_t irq_nr;
	void (*irq_init)(void);
};

struct n32h7_comp_data {
	comparator_callback_t callback;
	void *user_data;
};

static const uint32_t n32h7_comp_hyst[] = {
	COMP_CTRL_HYST_NO,
	COMP_CTRL_HYST_LOW,
	COMP_CTRL_HYST_MID,
	COMP_CTRL_HYST_HIGH,
};

static uint32_t n32h7_comp_input_sel(uint8_t idx, bool positive, uint8_t input)
{
	switch (input) {
	case N32H7_COMP_IN_PB0:
		if (idx == 0U && positive) {
			return COMP1_CTRL_INPSEL_PB0;
		}
		break;
	case N32H7_COMP_IN_PB1:
		if (idx == 0U && !positive) {
			return COMP1_CTRL_INMSEL_PB1;
		}
		break;
	case N32H7_COMP_IN_PB2:
		if (idx == 0U && positive) {
			return COMP1_CTRL_INPSEL_PB2;
		}
		if (idx == 1U && positive) {
			return COMP2_CTRL_INPSEL_PB2;
		}
		break;
	case N32H7_COMP_IN_PC4:
		if (idx == 0U && !positive) {
			return COMP1_CTRL_INMSEL_PC4;
		}
		break;
	case N32H7_COMP_IN_PE7:
		if (idx == 1U && !positive) {
			return COMP2_CTRL_INMSEL_PE7;
		}
		break;
	case N32H7_COMP_IN_PE9:
		if (idx == 1U && positive) {
			return COMP2_CTRL_INPSEL_PE9;
		}
		break;
	case N32H7_COMP_IN_PE10:
		if (idx == 1U && !positive) {
			return COMP2_CTRL_INMSEL_PE10;
		}
		break;
	case N32H7_COMP_IN_PE11:
		if (idx == 1U && positive) {
			return COMP2_CTRL_INPSEL_PE11;
		}
		break;
	case N32H7_COMP_IN_PF1:
		if (idx == 2U && !positive) {
			return COMP3_CTRL_INMSEL_PF1;
		}
		break;
	case N32H7_COMP_IN_PF2:
		if (idx == 2U && positive) {
			return COMP3_CTRL_INPSEL_PF2;
		}
		break;
	case N32H7_COMP_IN_PF3:
		if (idx == 0U && !positive) {
			return COMP1_CTRL_INMSEL_PF3;
		}
		break;
	case N32H7_COMP_IN_PF5:
		if (idx == 0U && positive) {
			return COMP1_CTRL_INPSEL_PF5;
		}
		break;
	case N32H7_COMP_IN_PF6:
		if (idx == 1U && !positive) {
			return COMP2_CTRL_INMSEL_PF6;
		}
		break;
	case N32H7_COMP_IN_PF7:
		if (idx == 1U && positive) {
			return COMP2_CTRL_INPSEL_PF7;
		}
		break;
	case N32H7_COMP_IN_PF8:
		if (idx == 3U && !positive) {
			return COMP4_CTRL_INMSEL_PF8;
		}
		break;
	case N32H7_COMP_IN_PF10:
		if (idx == 3U && positive) {
			return COMP4_CTRL_INPSEL_PF10;
		}
		break;
	case N32H7_COMP_IN_PF14:
		if (idx == 2U && !positive) {
			return COMP3_CTRL_INMSEL_PF14;
		}
		break;
	case N32H7_COMP_IN_PF15:
		if (idx == 2U && positive) {
			return COMP3_CTRL_INPSEL_PF15;
		}
		if (idx == 3U && positive) {
			return COMP4_CTRL_INPSEL_PF15;
		}
		break;
	case N32H7_COMP_IN_PH6:
		if (idx == 3U && !positive) {
			return COMP4_CTRL_INMSEL_PH6;
		}
		break;
	case N32H7_COMP_IN_PH7:
		if (idx == 3U && positive) {
			return COMP4_CTRL_INPSEL_PH7;
		}
		break;
	case N32H7_COMP_IN_PH9:
		if (idx == 3U && !positive) {
			return COMP4_CTRL_INMSEL_PH9;
		}
		break;
	case N32H7_COMP_IN_PH10:
		if (idx == 3U && positive) {
			return COMP4_CTRL_INPSEL_PH10;
		}
		break;
	case N32H7_COMP_IN_VREF1:
		if (idx == 0U) {
			return positive ? COMP1_CTRL_INPSEL_VREF1 : COMP1_CTRL_INMSEL_VREF1;
		}
		break;
	case N32H7_COMP_IN_VREF2:
		if (idx == 1U) {
			return positive ? COMP2_CTRL_INPSEL_VREF2 : COMP2_CTRL_INMSEL_VREF2;
		}
		break;
	case N32H7_COMP_IN_DAC1:
		return positive ? COMP1_CTRL_INPSEL_DAC1_IOUT : COMP1_CTRL_INMSEL_DAC1_IOUT;
	case N32H7_COMP_IN_DAC2:
		return positive ? COMP1_CTRL_INPSEL_DAC2_IOUT : COMP1_CTRL_INMSEL_DAC2_IOUT;
	case N32H7_COMP_IN_DAC3:
		return positive ? COMP1_CTRL_INPSEL_DAC3_IOUT : COMP1_CTRL_INMSEL_DAC3_IOUT;
	case N32H7_COMP_IN_DAC4:
		return positive ? COMP1_CTRL_INPSEL_DAC4_IOUT : COMP1_CTRL_INMSEL_DAC4_IOUT;
	case N32H7_COMP_IN_DAC5:
		return positive ? COMP1_CTRL_INPSEL_DAC5_IOUT : COMP1_CTRL_INMSEL_DAC5_IOUT;
	case N32H7_COMP_IN_DAC6:
		return positive ? COMP1_CTRL_INPSEL_DAC6_IOUT : COMP1_CTRL_INMSEL_DAC6_IOUT;
	default:
		break;
	}

	return N32H7_COMP_SEL_INVALID;
}

static int n32h7_comp_get_output(const struct device *dev)
{
	const struct n32h7_comp_config *cfg = dev->config;

	return COMP_GetOutStatus((COMPX)cfg->idx) == SET ? 1 : 0;
}

static int n32h7_comp_set_trigger(const struct device *dev, enum comparator_trigger trigger)
{
	const struct n32h7_comp_config *cfg = dev->config;
	struct n32h7_comp_data *data = dev->data;
	uint32_t bit = BIT(cfg->idx);

	switch (trigger) {
	case COMPARATOR_TRIGGER_NONE:
		COMP->INTEN &= ~bit;
		if (cfg->irq_nr != 0U) {
			irq_disable(cfg->irq_nr);
		}
		return 0;
	case COMPARATOR_TRIGGER_RISING_EDGE:
		if (cfg->irq_nr == 0U) {
			return -ENOTSUP;
		}
		COMP->INTEN |= bit;
		COMP->INTSTS &= ~bit;
		if (data->callback != NULL) {
			irq_enable(cfg->irq_nr);
		}
		return 0;
	case COMPARATOR_TRIGGER_FALLING_EDGE:
	case COMPARATOR_TRIGGER_BOTH_EDGES:
		return -ENOTSUP;
	default:
		return -EINVAL;
	}
}

static int n32h7_comp_set_trigger_callback(const struct device *dev,
					    comparator_callback_t callback, void *user_data)
{
	const struct n32h7_comp_config *cfg = dev->config;
	struct n32h7_comp_data *data = dev->data;

	if (callback != NULL && cfg->irq_nr == 0U) {
		return -ENOTSUP;
	}

	data->callback = callback;
	data->user_data = user_data;

	if (cfg->irq_nr != 0U) {
		if (callback != NULL) {
			COMP->INTSTS &= ~BIT(cfg->idx);
			irq_enable(cfg->irq_nr);
		} else {
			irq_disable(cfg->irq_nr);
		}
	}

	return 0;
}

static int n32h7_comp_trigger_is_pending(const struct device *dev)
{
	const struct n32h7_comp_config *cfg = dev->config;

	if (COMP_GetIntStsOneComp((COMPX)cfg->idx) == SET) {
		COMP->INTSTS &= ~BIT(cfg->idx);
		return 1;
	}

	return 0;
}

static void n32h7_comp_isr(const struct device *dev)
{
	const struct n32h7_comp_config *cfg = dev->config;
	struct n32h7_comp_data *data = dev->data;

	if (COMP_GetIntStsOneComp((COMPX)cfg->idx) == RESET) {
		return;
	}

	COMP->INTSTS &= ~BIT(cfg->idx);

	if (data->callback != NULL) {
		data->callback(dev, data->user_data);
	}
}

static int n32h7_comp_init(const struct device *dev)
{
	const struct n32h7_comp_config *cfg = dev->config;
	uint32_t vp;
	uint32_t vm;
	COMP_InitType init;
	int ret;

	if (cfg->vp_idx >= N32H7_COMP_IN_COUNT || cfg->vm_idx >= N32H7_COMP_IN_COUNT ||
	    cfg->hyst_idx >= ARRAY_SIZE(n32h7_comp_hyst)) {
		LOG_ERR("%s: invalid devicetree input or hysteresis", dev->name);
		return -EINVAL;
	}

	vp = n32h7_comp_input_sel(cfg->idx, true, cfg->vp_idx);
	vm = n32h7_comp_input_sel(cfg->idx, false, cfg->vm_idx);
	if (vp == N32H7_COMP_SEL_INVALID || vm == N32H7_COMP_SEL_INVALID) {
		LOG_ERR("%s: input not reachable for COMP%u", dev->name, cfg->idx + 1U);
		return -EINVAL;
	}

	ret = clock_control_on(cfg->clk, cfg->clk_id);
	if (ret != 0) {
		LOG_ERR("%s: failed to enable clock (%d)", dev->name, ret);
		return ret;
	}

	COMP_StructInit(&init);
	init.Hyst = (COMP_CTRL_HYST)n32h7_comp_hyst[cfg->hyst_idx];
	init.PolRev = cfg->invert ? ENABLE : DISABLE;
	init.InpSel = (COMP_CTRL_INPSEL)vp;
	init.InmSel = (COMP_CTRL_INMSEL)vm;
	init.FilterEn = DISABLE;
	init.En = ENABLE;
	COMP_Init((COMPX)cfg->idx, &init);
	COMP_Enable((COMPX)cfg->idx, ENABLE);

	if (cfg->irq_init != NULL) {
		cfg->irq_init();
	}

	LOG_INF("%s: COMP%u ready", dev->name, cfg->idx + 1U);

	return 0;
}

static DEVICE_API(comparator, n32h7_comp_api) = {
	.get_output = n32h7_comp_get_output,
	.set_trigger = n32h7_comp_set_trigger,
	.set_trigger_callback = n32h7_comp_set_trigger_callback,
	.trigger_is_pending = n32h7_comp_trigger_is_pending,
};

#define N32H7_COMP_IRQ_FN(inst) n32h7_comp_irq_init_##inst

#define N32H7_COMP_IRQ_DEFINE(inst)								\
	static void N32H7_COMP_IRQ_FN(inst)(void)						\
	{											\
		IRQ_CONNECT(DT_INST_IRQN(inst), DT_INST_IRQ(inst, priority),			\
			    n32h7_comp_isr, DEVICE_DT_INST_GET(inst), 0);			\
	}

#define N32H7_COMP_IRQ_NR(inst)									\
	COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, interrupts), (DT_INST_IRQN(inst)), (0U))

#define N32H7_COMP_IDX(inst)									\
	((uint8_t)((DT_INST_REG_ADDR(inst) - N32H7_COMP_BASE_ADDR) / N32H7_COMP_STRIDE - 1U))

#define N32H7_COMP_ENUM_OR_INVALID(inst, prop)							\
	COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, prop), (DT_INST_ENUM_IDX(inst, prop)),		\
		    (N32H7_COMP_INVALID))

#define N32H7_COMP_HYST_OR_DEFAULT(inst)							\
	COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, hysteresis),					\
		    (DT_INST_ENUM_IDX(inst, hysteresis)), (0U))

#define N32H7_COMP_INVERT(inst)									\
	(COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, invert_output),				\
		     (DT_INST_ENUM_IDX(inst, invert_output)), (0U)) != 0U)

#define N32H7_COMP_DEVICE(inst)									\
	IF_ENABLED(DT_INST_NODE_HAS_PROP(inst, interrupts), (N32H7_COMP_IRQ_DEFINE(inst)))	\
												\
	static struct n32h7_comp_data n32h7_comp_data_##inst;					\
												\
	static const struct n32h7_comp_config n32h7_comp_config_##inst = {			\
		.idx = N32H7_COMP_IDX(inst),							\
		.clk = DEVICE_DT_GET(DT_INST_CLOCKS_CTLR(inst)),				\
		.clk_id = (clock_control_subsys_t)(uintptr_t)DT_INST_CLOCKS_CELL(inst, clkid),	\
		.vp_idx = N32H7_COMP_ENUM_OR_INVALID(inst, positive_input),			\
		.vm_idx = N32H7_COMP_ENUM_OR_INVALID(inst, negative_input),			\
		.hyst_idx = N32H7_COMP_HYST_OR_DEFAULT(inst),					\
		.invert = N32H7_COMP_INVERT(inst),						\
		.irq_nr = N32H7_COMP_IRQ_NR(inst),						\
		.irq_init = COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, interrupts),		\
					(N32H7_COMP_IRQ_FN(inst)), (NULL)),			\
	};											\
												\
	DEVICE_DT_INST_DEFINE(inst, n32h7_comp_init, NULL,					\
			      &n32h7_comp_data_##inst, &n32h7_comp_config_##inst,		\
			      POST_KERNEL, CONFIG_COMPARATOR_INIT_PRIORITY,			\
			      &n32h7_comp_api);

DT_INST_FOREACH_STATUS_OKAY(N32H7_COMP_DEVICE)
