/* SPDX-License-Identifier: Apache-2.0 */

/* N32H7 boot ROM expects the Cortex-M reset stub in the first Flash window. */
KEEP(*(.text._reset_section))

#ifdef CONFIG_SOC_N32H787_CM4
/* The Cortex-M MPU helper uses the generic RAM relocation symbol names.
 * Cortex-M4 MPU regions require a power-of-two size aligned to that size,
 * and SRAMCODE starts at 0x30000400, so cover the relocated text with a
 * 64-KiB RX window at the base of AHB SRAM1.  The window ends below sram0. */
PROVIDE(__ram_text_reloc_start = ABSOLUTE(0x30000000));
PROVIDE(__ram_text_reloc_size = ABSOLUTE(0x10000));
ASSERT(__sramcode_text_reloc_size <= 0xFC00,
       "N32H7 CM4 SRAM text exceeds its 64-KiB MPU window");
#else
/* CM7 relocates its text into ITCM and copies it there at boot.  The window
 * is taken from the zephyr,itcm chosen node rather than being written down
 * here, because the ITCM/DTCM/AXI SRAM split of the 1 MiB TCM SRAM is
 * configurable per part: the image must follow the split the device is
 * programmed with.  A Cortex-M MPU region must be a power of two and aligned
 * to its own size, which the ITCM base satisfies for every split the device
 * supports; the second assertion rejects a devicetree node that would break
 * that rule. */
PROVIDE(__ram_text_reloc_start = ABSOLUTE(DT_REG_ADDR(DT_CHOSEN(zephyr_itcm))));
PROVIDE(__ram_text_reloc_size = ABSOLUTE(DT_REG_SIZE(DT_CHOSEN(zephyr_itcm))));
ASSERT(__itcm_text_reloc_size <= DT_REG_SIZE(DT_CHOSEN(zephyr_itcm)),
       "N32H7 CM7 text exceeds the zephyr,itcm region");
ASSERT((DT_REG_SIZE(DT_CHOSEN(zephyr_itcm)) &
	(DT_REG_SIZE(DT_CHOSEN(zephyr_itcm)) - 1)) == 0,
       "zephyr,itcm size must be a power of two for the Cortex-M MPU");
#endif
