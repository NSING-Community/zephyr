/* Copyright (c) 2026 Nations Technologies */
/* SPDX-License-Identifier: Apache-2.0 */

/* N32H7 boot ROM expects the Cortex-M reset stub in the first Flash window. */
KEEP(*(.text._reset_section))

/* N32H76x CM7 relocates its text into ITCM; the window follows the
 * zephyr,itcm chosen node (same rule as N32H78x CM7). */
PROVIDE(__ram_text_reloc_start = ABSOLUTE(DT_REG_ADDR(DT_CHOSEN(zephyr_itcm))));
PROVIDE(__ram_text_reloc_size = ABSOLUTE(DT_REG_SIZE(DT_CHOSEN(zephyr_itcm))));
ASSERT(__itcm_text_reloc_size <= DT_REG_SIZE(DT_CHOSEN(zephyr_itcm)),
       "N32H7 CM7 text exceeds the zephyr,itcm region");
ASSERT((DT_REG_SIZE(DT_CHOSEN(zephyr_itcm)) &
	(DT_REG_SIZE(DT_CHOSEN(zephyr_itcm)) - 1)) == 0,
       "zephyr,itcm size must be a power of two for the Cortex-M MPU");
