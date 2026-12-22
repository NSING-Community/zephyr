/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 *
 * Auto-generated from the N32H7 EXTI line table.
 */
#include <stdint.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include <zephyr/drivers/interrupt_controller/intc_exti_n32h7.h>

struct exti_row { uint8_t kind, reg_bit, nvic, gpio, wake, core; int16_t irq; const char *name; };

#define EXTI_CFG N32_EXTI_LINE_CONFIGURABLE
#define EXTI_DIR N32_EXTI_LINE_DIRECT
#define EXTI_RSV N32_EXTI_LINE_RESERVED
#define EXTI_WAKE_ANY N32_EXTI_WAKE_ANY
#define EXTI_WAKE_CM7 N32_EXTI_WAKE_CM7
#define EXTI_WAKE_CM4 N32_EXTI_WAKE_CM4
#define EXTI_WAKE_NONE N32_EXTI_WAKE_NONE
#define EXTI_CORE_EITHER N32_EXTI_CORE_EITHER
#define EXTI_CORE_CM7 N32_EXTI_CORE_CM7
#define EXTI_CORE_CM4 N32_EXTI_CORE_CM4
static const struct exti_row expected[91] = {
	{ EXTI_CFG, 0, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 5, "EXTI0" }, /* 0 */
	{ EXTI_CFG, 1, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 6, "EXTI1" }, /* 1 */
	{ EXTI_CFG, 2, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 7, "EXTI2" }, /* 2 */
	{ EXTI_CFG, 3, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 8, "EXTI3" }, /* 3 */
	{ EXTI_CFG, 4, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 9, "EXTI4" }, /* 4 */
	{ EXTI_CFG, 5, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 10, "EXTI9_5" }, /* 5 */
	{ EXTI_CFG, 6, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 10, "EXTI9_5" }, /* 6 */
	{ EXTI_CFG, 7, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 10, "EXTI9_5" }, /* 7 */
	{ EXTI_CFG, 8, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 10, "EXTI9_5" }, /* 8 */
	{ EXTI_CFG, 9, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 10, "EXTI9_5" }, /* 9 */
	{ EXTI_CFG, 10, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 11, "EXTI15_10" }, /* 10 */
	{ EXTI_CFG, 11, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 11, "EXTI15_10" }, /* 11 */
	{ EXTI_CFG, 12, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 11, "EXTI15_10" }, /* 12 */
	{ EXTI_CFG, 13, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 11, "EXTI15_10" }, /* 13 */
	{ EXTI_CFG, 14, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 11, "EXTI15_10" }, /* 14 */
	{ EXTI_CFG, 15, 1, 1, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 11, "EXTI15_10" }, /* 15 */
	{ EXTI_CFG, 16, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 1, "PVD" }, /* 16 */
	{ EXTI_CFG, 17, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 57, "RTC_ALARM" }, /* 17 */
	{ EXTI_CFG, 18, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 2, "RTC_TAMPER" }, /* 18 */
	{ EXTI_CFG, 19, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 3, "RTC_WKUP" }, /* 19 */
	{ EXTI_CFG, 20, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 140, "COMP1_2" }, /* 20 */
	{ EXTI_CFG, 21, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 140, "COMP1_2" }, /* 21 */
	{ EXTI_CFG, 22, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 141, "COMP3_4" }, /* 22 */
	{ EXTI_CFG, 23, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 141, "COMP3_4" }, /* 23 */
	{ EXTI_DIR, 0, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 135, "SDMMC1" }, /* 24 */
	{ EXTI_DIR, 1, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 136, "SDMMC2" }, /* 25 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 26 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 27 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 28 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 29 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 30 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 31 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 32 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 33 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 34 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 35 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 36 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 37 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 38 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 39 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 40 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 41 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 42 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 43 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 44 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 45 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 46 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 47 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 48 */
	{ EXTI_CFG, 42, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 131, "LPUART1" }, /* 49 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 50 */
	{ EXTI_DIR, 27, 0, 0, EXTI_WAKE_CM7, EXTI_CORE_CM7, 177, "DCMUA" }, /* 51 */
	{ EXTI_CFG, 43, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 132, "LPUART2" }, /* 52 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 53 */
	{ EXTI_DIR, 30, 0, 0, EXTI_WAKE_CM4, EXTI_CORE_CM4, 177, "DCMUB" }, /* 54 */
	{ EXTI_DIR, 39, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 180, "MDMA_AHBS_ER" }, /* 55 */
	{ EXTI_DIR, 38, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 180, "MDMA_AHBS_ER" }, /* 56 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 57 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 58 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 59 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 60 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 61 */
	{ EXTI_CFG, 48, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 98, "USB1_HS_WKUP" }, /* 62 */
	{ EXTI_CFG, 49, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 102, "USB2_HS_WKUP" }, /* 63 */
	{ EXTI_CFG, 44, 1, 0, EXTI_WAKE_CM4, EXTI_CORE_EITHER, 181, "CM7_CACHE_READ_ER" }, /* 64 */
	{ EXTI_CFG, 45, 1, 0, EXTI_WAKE_CM4, EXTI_CORE_EITHER, 181, "CM7_CACHE_READ_ER" }, /* 65 */
	{ EXTI_CFG, 37, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 222, "LPTIM1_WKUP" }, /* 66 */
	{ EXTI_CFG, 38, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 223, "LPTIM2_WKUP" }, /* 67 */
	{ EXTI_CFG, 39, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 224, "LPTIM3_WKUP" }, /* 68 */
	{ EXTI_CFG, 40, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 225, "LPTIM4_WKUP" }, /* 69 */
	{ EXTI_CFG, 31, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 171, "WAKEUP_IO" }, /* 70 */
	{ EXTI_CFG, 32, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 171, "WAKEUP_IO" }, /* 71 */
	{ EXTI_CFG, 33, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 171, "WAKEUP_IO" }, /* 72 */
	{ EXTI_CFG, 34, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 171, "WAKEUP_IO" }, /* 73 */
	{ EXTI_CFG, 35, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 171, "WAKEUP_IO" }, /* 74 */
	{ EXTI_CFG, 36, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 171, "WAKEUP_IO" }, /* 75 */
	{ EXTI_DIR, 52, 0, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 4, "RCC" }, /* 76 */
	{ EXTI_DIR, 53, 0, 0, EXTI_WAKE_CM7, EXTI_CORE_CM7, 172, "SEMA1" }, /* 77 */
	{ EXTI_DIR, 54, 0, 0, EXTI_WAKE_CM4, EXTI_CORE_CM4, 173, "SEMA2" }, /* 78 */
	{ EXTI_DIR, 55, 0, 0, EXTI_WAKE_CM7, EXTI_CORE_EITHER, -1, "CM4_SEV" }, /* 79 */
	{ EXTI_DIR, 56, 0, 0, EXTI_WAKE_CM4, EXTI_CORE_EITHER, -1, "CM7_SEV" }, /* 80 */
	{ EXTI_CFG, 24, 1, 0, EXTI_WAKE_CM4, EXTI_CORE_CM4, 174, "WWDG1_RST" }, /* 81 */
	{ EXTI_CFG, 25, 1, 0, EXTI_WAKE_CM7, EXTI_CORE_CM7, 174, "WWDG2_RST" }, /* 82 */
	{ EXTI_DIR, 2, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 105, "ETH1_PMT_LPI" }, /* 83 */
	{ EXTI_DIR, 3, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 107, "ETH2_PMT_LPI" }, /* 84 */
	{ EXTI_DIR, 57, 0, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, -1, "HSECSS" }, /* 85 */
	{ EXTI_CFG, 41, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 168, "LPTIM5_WKUP" }, /* 86 */
	{ EXTI_CFG, 28, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 166, "DSI" }, /* 87 */
	{ EXTI_CFG, 51, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 184, "EMC" }, /* 88 */
	{ EXTI_CFG, 50, 1, 0, EXTI_WAKE_ANY, EXTI_CORE_EITHER, 184, "EMC" }, /* 89 */
	{ EXTI_RSV, 0xFF, 0, 0, EXTI_WAKE_NONE, EXTI_CORE_EITHER, -1, "reserved" }, /* 90 */
};

/** @brief test exti table full. */
ZTEST(gpio_n32h7, test_exti_table_full)
{
	for (uint16_t line = 0U; line < 91U; line++) {
		struct n32_exti_line_info info;
		const struct exti_row *e = &expected[line];

		zassert_ok(n32_exti_get_line_info(line, &info));
		zassert_equal(info.kind, e->kind, "line %u kind", line);
		if (e->kind == N32_EXTI_LINE_RESERVED) {
			continue;
		}
		zassert_equal(info.reg_bit, e->reg_bit, "line %u bit", line);
		zassert_equal(info.nvic_connected, e->nvic, "line %u nvic", line);
		zassert_equal(info.gpio, e->gpio, "line %u gpio", line);
		zassert_equal(info.wakeup, e->wake, "line %u wake", line);
		zassert_equal(info.irq, e->irq, "line %u irq", line);
		zassert_str_equal(info.name, e->name, "line %u name", line);
		if (IS_ENABLED(CONFIG_N32H7_DUALCORE)) {
			zassert_equal(info.irq_core, e->core,
				      "line %u core", line);
		}
	}
}
