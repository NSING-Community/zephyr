/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/*
 * SoC infrastructure without a struct device or MMU mapping window: the
 * Cortex-M address space is identity-mapped, so peripheral register blocks
 * are accessed through the HAL/DT physical addresses directly.  There is no
 * device_map() operation and no static MMU region entry is required.
 */

#define DT_DRV_COMPAT nsing_n32h7_rcc

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/util.h>
#include <n32h7_hal.h>
#include <n32h7_lock.h>
#include <n32h7xx_rcc.h>

#define N32H7_GATE_TABLE_SIZE 128U

struct n32h7_gate_entry {
	uint16_t id; /* encoded gate id + 1; 0 = free */
	uint16_t refs;
};

static struct n32h7_gate_entry gate_table[N32H7_GATE_TABLE_SIZE];
static struct k_spinlock gate_lock;

static bool n32h7_gate_offset_valid(uint32_t offset)
{
	switch (offset) {
	case N32H7_RCC_AHB1EN1: case N32H7_RCC_AHB1EN2:
	case N32H7_RCC_AHB1EN3: case N32H7_RCC_AHB1EN4:
	case N32H7_RCC_AHB2EN1: case N32H7_RCC_AHB2EN2:
	case N32H7_RCC_AHB5EN1: case N32H7_RCC_AHB5EN2:
	case N32H7_RCC_AHB9EN1:
	case N32H7_RCC_APB1EN1: case N32H7_RCC_APB1EN2:
	case N32H7_RCC_APB1EN3: case N32H7_RCC_APB1EN4:
	case N32H7_RCC_APB1EN5:
	case N32H7_RCC_APB2EN1: case N32H7_RCC_APB2EN2:
	case N32H7_RCC_APB2EN3: case N32H7_RCC_APB2EN4:
	case N32H7_RCC_APB5EN1: case N32H7_RCC_APB5EN2:
	case N32H7_RCC_RDEN2:
	case N32H7_RCC_AXIEN1: case N32H7_RCC_AXIEN2:
	case N32H7_RCC_AXIEN3: case N32H7_RCC_AXIEN4:
		return true;
	default:
		return false;
	}
}

static bool n32h7_gate_is_permanent(uintptr_t raw)
{
	switch (raw) {
	case (uintptr_t)N32H7_CLOCK_EXTI:
	case (uintptr_t)N32H7_CLOCK_EXTI_LP:
	case (uintptr_t)N32H7_CLOCK_AFIO:
	case (uintptr_t)N32H7_CLOCK_AFIO_LP:
	case (uintptr_t)N32H7_CLOCK_IWDG1:
	case (uintptr_t)N32H7_CLOCK_IWDG2:
		return true;
	default:
		return false;
	}
}

static int n32h7_gate(clock_control_subsys_t sys, bool enable)
{
	uintptr_t raw = (uintptr_t)sys;
	uint32_t offset = (uint32_t)(raw >> 6);
	uint32_t bit = (uint32_t)(raw & 0x1FU);
	uint16_t id = (uint16_t)(((offset >> 2U) << 5U) | bit);
	struct n32h7_gate_entry *entry = NULL;
	unsigned int free_idx = N32H7_GATE_TABLE_SIZE;
	struct n32h7_lock_token tok;
	volatile uint32_t *reg;
	k_spinlock_key_t key;
	int ret = 0;

	if (!n32h7_gate_offset_valid(offset)) {
		return -EINVAL;
	}
	if (!enable && n32h7_gate_is_permanent(raw)) {
		return 0;
	}
	reg = (volatile uint32_t *)((uintptr_t)RCC + offset);

	ret = n32h7_lock_acquire_auto(&tok);
	if (ret < 0) {
		return ret;
	}
	key = k_spin_lock(&gate_lock);
	for (unsigned int i = 0U; i < N32H7_GATE_TABLE_SIZE; i++) {
		if (gate_table[i].id == (uint16_t)(id + 1U)) {
			entry = &gate_table[i];
			break;
		}
		if (gate_table[i].id == 0U && free_idx == N32H7_GATE_TABLE_SIZE) {
			free_idx = i;
		}
	}
	if (entry == NULL) {
		if (!enable) {
			goto out;
		}
		if (free_idx == N32H7_GATE_TABLE_SIZE) {
			ret = -ENOSPC;
			goto out;
		}
		entry = &gate_table[free_idx];
		entry->id = (uint16_t)(id + 1U);
		entry->refs = 0U;
	}
	if (enable) {
		if (n32h7_gate_is_permanent(raw)) {
			if (entry->refs == 0U) {
				*reg |= BIT(bit);
			}
			entry->refs = 1U;
		} else {
			if (entry->refs == UINT16_MAX) {
				ret = -EOVERFLOW;
				goto out;
			}
			if (entry->refs++ == 0U) {
				*reg |= BIT(bit);
			}
		}
	} else {
		if (entry->refs == 0U) {
			goto out;
		}
		if (--entry->refs == 0U) {
			*reg &= ~BIT(bit);
			entry->id = 0U;
		}
	}
out:
	k_spin_unlock(&gate_lock, key);
	n32h7_lock_release(&tok);
	return ret;
}

static int n32h7_clock_on(const struct device *dev, clock_control_subsys_t sys)
{
	ARG_UNUSED(dev);
	return n32h7_gate(sys, true);
}

static int n32h7_clock_off(const struct device *dev, clock_control_subsys_t sys)
{
	ARG_UNUSED(dev);
	return n32h7_gate(sys, false);
}

struct n32h7_clock_freqs {
	uint32_t sysbus;
	uint32_t axi;
	uint32_t apb1;
	uint32_t apb2;
	uint32_t apb5;
};

static uint32_t n32h7_pll_a_clock(uint32_t src, uint32_t ctrl2,
				  uint32_t clkr_mask, uint32_t clkf_mask,
				  uint32_t div_cfg, uint32_t adiv_mask)
{
	uint32_t ref;
	uint32_t clkr;
	uint32_t clkf;
	uint32_t pll;
	uint32_t adiv;

	if (src == RCC_PLL_SRC_HSE) {
		ref = HSE_VALUE;
	} else if (src == RCC_PLL_SRC_MSI) {
		ref = MSI_VALUE;
	} else {
		ref = HSI_VALUE;
	}
	clkr = ((ctrl2 & clkr_mask) >> 26) + 1U;
	clkf = ctrl2 & clkf_mask;
	pll = (uint32_t)((((uint64_t)ref * (uint64_t)clkf) >> 14) / clkr);
	adiv = div_cfg & adiv_mask;
	return (adiv > 0U) ? (pll / adiv) : 0U;
}

/* Compute the bus clocks directly from the RCC registers (no HAL call). */
static void n32h7_get_clock_freqs(struct n32h7_clock_freqs *c)
{
	static const uint8_t syspres[16] = {
		0, 1, 2, 2, 3, 3, 3, 4, 5, 6, 7, 8, 9, 9, 9, 9
	};
	static const uint8_t apbpres[8] = { 0, 0, 0, 0, 1, 2, 3, 4 };
	uint32_t hsi;
	uint32_t msi;
	uint32_t pll1a;
	uint32_t pll2a;
	uint32_t sysclk;
	uint32_t sysdiv;
	uint32_t hyper;
	uint32_t sts;

	hsi = HSI_VALUE >>
	      syspres[(RCC->SYSBUSDIV1 & RCC_SYSBUSDIV1_HSIDIV) >> 20];
	msi = MSI_VALUE >>
	      syspres[(RCC->SYSBUSDIV1 & RCC_SYSBUSDIV1_MSIDIV) >> 4];
	pll1a = n32h7_pll_a_clock(RCC->PLL1CTRL1 & RCC_PLL1CTRL1_PLL1SRC,
				  RCC->PLL1CTRL2, RCC_PLL1CTRL2_PLL1CLKR,
				  RCC_PLL1CTRL2_PLL1CLKF, RCC->PLL1DIV,
				  RCC_PLL1DIV_PLL1ADIV);
	pll2a = n32h7_pll_a_clock(RCC->PLL2CTRL1 & RCC_PLL2CTRL1_PLL2SRC,
				  RCC->PLL2CTRL2, RCC_PLL2CTRL2_PLL2CLKR,
				  RCC_PLL2CTRL2_PLL2CLKF, RCC->PLL2DIV,
				  RCC_PLL2DIV_PLL2ADIV);

	sts = RCC->SRCCTRL1 & RCC_SRCCTRL1_SCLKSTS;
	if (sts == RCC_SYSCLK_STS_HSE) {
		sysclk = HSE_VALUE;
	} else if (sts == RCC_SYSCLK_STS_MSI) {
		sysclk = msi;
	} else if (sts == RCC_SYSCLK_STS_PLL1A) {
		sysclk = pll1a;
	} else {
		sysclk = hsi;
	}

	sysdiv = sysclk >> syspres[RCC->SYSBUSDIV1 & RCC_SYSBUSDIV1_SCLKDIV];
	hyper = pll2a >>
		syspres[(RCC->SYSBUSDIV1 & RCC_SYSBUSDIV1_M7HYPDIV) >> 16];
	c->sysbus = sysdiv >>
		    syspres[(RCC->SYSBUSDIV1 & RCC_SYSBUSDIV1_BUSDIV) >> 8];
	if ((RCC->SRCCTRL2 & RCC_SRCCTRL2_AXIHYPSEL) ==
	    RCC_AXIHYPERCLK_SRC_PLL2A) {
		c->axi = hyper >>
			 syspres[(RCC->SYSBUSDIV1 & RCC_SYSBUSDIV1_AXIHYPDIV) >> 24];
	} else {
		c->axi = sysdiv >>
			 syspres[(RCC->SYSBUSDIV1 & RCC_SYSBUSDIV1_AXIDIV) >> 12];
	}
	c->apb1 = c->sysbus >>
		  apbpres[RCC->SYSBUSDIV2 & RCC_SYSBUSDIV2_APB1DIV];
	c->apb2 = c->sysbus >>
		  apbpres[(RCC->SYSBUSDIV2 & RCC_SYSBUSDIV2_APB2DIV) >> 8];
	c->apb5 = c->sysbus >>
		  apbpres[(RCC->SYSBUSDIV2 & RCC_SYSBUSDIV2_APB5DIV) >> 16];
}

static int n32h7_clock_rate(const struct device *dev, clock_control_subsys_t sys,
			    uint32_t *rate)
{
	static const uint8_t apbpres[8] = { 0, 0, 0, 0, 1, 2, 3, 4 };
	uintptr_t id = (uintptr_t)sys;
	uint32_t offset = (uint32_t)(id >> 6);
	uint32_t bit = (uint32_t)(id & 0x1FU);
	struct n32h7_clock_freqs c;

	ARG_UNUSED(dev);
	if (rate == NULL) {
		return -EINVAL;
	}
	n32h7_get_clock_freqs(&c);
	/* USART1/2 (APB1EN3 bits 31/27 on M7, 30/26 on M4) are clocked from
	 * AHB1 divided by APB1USARTDIV, not from raw PCLK1.
	 */
	if (offset == N32H7_RCC_APB1EN3 &&
	    (bit == 31U || bit == 27U || bit == 30U || bit == 26U)) {
		*rate = c.sysbus >>
			apbpres[(RCC->APB1DIV1 & RCC_APB1DIV1_APB1USARTDIV) >> 28];
		return 0;
	}
	/* WWDG1 (AXIEN2 bit 3 on M7, bit 2 on M4) counts PCLK1/4096; its gate
	 * lives in AXIEN2 but the clock source is APB1.
	 */
	if (offset == N32H7_RCC_AXIEN2 && (bit == 3U || bit == 2U)) {
		*rate = c.apb1;
		return 0;
	}
	switch (offset) {
	case N32H7_RCC_AHB1EN1: case N32H7_RCC_AHB1EN2:
	case N32H7_RCC_AHB1EN3: case N32H7_RCC_AHB1EN4:
		*rate = c.sysbus;
		break;
	case N32H7_RCC_AHB2EN1: case N32H7_RCC_AHB2EN2:
		*rate = c.sysbus;
		break;
	case N32H7_RCC_APB1EN1: case N32H7_RCC_APB1EN2:
	case N32H7_RCC_APB1EN3: case N32H7_RCC_APB1EN4:
	case N32H7_RCC_APB1EN5:
		*rate = c.apb1;
		break;
	case N32H7_RCC_APB2EN1: case N32H7_RCC_APB2EN2:
	case N32H7_RCC_APB2EN3: case N32H7_RCC_APB2EN4:
		*rate = c.apb2;
		break;
	case N32H7_RCC_AHB5EN1: case N32H7_RCC_AHB5EN2:
		*rate = c.sysbus;
		break;
	case N32H7_RCC_APB5EN1: case N32H7_RCC_APB5EN2:
		*rate = c.apb5;
		break;
	case N32H7_RCC_AXIEN1: case N32H7_RCC_AXIEN2:
	case N32H7_RCC_AXIEN3: case N32H7_RCC_AXIEN4:
		*rate = c.axi;
		break;
	case N32H7_RCC_AHB9EN1:
		*rate = c.sysbus;
		break;
	case N32H7_RCC_RDEN2: {
		uint32_t compdiv;

		switch (RCC->RDDIV1 & RCC_RDDIV1_COMPDIV) {
		case RCC_RDDIV1_COMPDIV_DIV1:
			compdiv = 1U;
			break;
		case RCC_RDDIV1_COMPDIV_DIV2:
			compdiv = 2U;
			break;
		case RCC_RDDIV1_COMPDIV_DIV4:
			compdiv = 4U;
			break;
		case RCC_RDDIV1_COMPDIV_DIV8:
			compdiv = 8U;
			break;
		case RCC_RDDIV1_COMPDIV_DIV16:
			compdiv = 16U;
			break;
		default:
			return -EINVAL;
		}
		*rate = c.apb5 / compdiv;
		break;
	}
	default:
		return -EINVAL;
	}
	return 0;
}

static int n32h7_clock_init(const struct device *dev)
{
	ARG_UNUSED(dev);
	/* gate_table/gate_lock are zero-initialized in BSS; no global lock or
	 * DCMU access is performed here (CM4 first lock is at AFIO init 31).
	 */
	return 0;
}

static DEVICE_API(clock_control, n32h7_clock_api) = {
	.on = n32h7_clock_on,
	.off = n32h7_clock_off,
	.get_rate = n32h7_clock_rate,
};

DEVICE_DT_DEFINE(DT_NODELABEL(rcc), n32h7_clock_init, NULL, NULL, NULL,
		 PRE_KERNEL_1, CONFIG_CLOCK_CONTROL_INIT_PRIORITY, &n32h7_clock_api);
