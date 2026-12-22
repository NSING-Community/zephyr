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

#include <errno.h>
#include <zephyr/init.h>
#include <zephyr/linker/sections.h>
#include <zephyr/cache.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_shared.h>
#include <n32h7_lock.h>
#include <n32h7_lock_dcmu.h>

extern uint32_t SystemCoreClock;

/*
 * Kept outside .bss so a debugger can identify the last completed boot
 * phase even if the application never reaches main().
 */
Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h78x_boot_stage;
Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h78x_wake_count;
Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h78x_reset_cause;
Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h78x_reset_count;
Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h78x_reset_magic;

#define N32H7_RESET_MAGIC 0x4E525354U

/*
 * The 1 MiB TCM SRAM is split between ITCM, DTCM and AXI SRAM2/3 by a value
 * held in OTP.  The image is linked for the split described by the
 * zephyr,itcm node, so a part carrying a different split would have the boot
 * copy run past the end of ITCM and fail in a way that is hard to attribute.
 * Read the active split back and stop with a distinct boot stage instead.
 *
 * 0x51105280 is the OTP controller reload payload for that value
 * (OTPC_CRLD2_TCMSZ, a six-bit field); an unprogrammed part reports all ones,
 * which decodes to no ITCM at all.
 */
#define N32H78X_OTP_TCM_SIZE 0x51105280UL
#define N32H78X_TCM_SIZE_MSK 0x3FU
#define N32H78X_TCM_UNIT     (128UL * 1024UL)

/* Decode the ITCM share, in units of N32H78X_TCM_UNIT, from a split value.
 * Mirrors ITCM_SIZE() in the vendor system_n32h7xx.c.
 */
#if !defined(CONFIG_SOC_N32H787_CM4)
static uint32_t n32h78x_itcm_units(uint32_t tcm)
{
	if (tcm <= 0x08U) {
		return 8U - tcm;
	}
	if (tcm <= 0x10U) {
		return 7U - (tcm - 9U);
	}
	if (tcm <= 0x17U) {
		return 6U - (tcm - 17U);
	}
	if (tcm <= 0x1DU) {
		return 5U - (tcm - 24U);
	}
	if (tcm <= 0x22U) {
		return 4U - (tcm - 30U);
	}
	if (tcm <= 0x26U) {
		return 3U - (tcm - 35U);
	}
	if (tcm <= 0x29U) {
		return 2U - (tcm - 39U);
	}
	if (tcm <= 0x2BU) {
		return 1U - (tcm - 42U);
	}

	return 0U;
}

#if DT_NODE_HAS_STATUS(DT_CHOSEN(zephyr_itcm), okay)
static void n32h78x_verify_itcm_size(void)
{
	uint32_t tcm = *(volatile uint32_t *)N32H78X_OTP_TCM_SIZE & N32H78X_TCM_SIZE_MSK;
	uint32_t actual;
	uint32_t linked = DT_REG_SIZE(DT_CHOSEN(zephyr_itcm));

	actual = n32h78x_itcm_units(tcm) * N32H78X_TCM_UNIT;
	if (actual < linked) {
		/* Booting on would copy the text into memory that does not
		 * exist and fault somewhere unrelated; stop where the failure
		 * can be read back.
		 */
		n32h78x_boot_stage = 0x4E333220U; /* ITCM smaller than zephyr,itcm */
		for (;;) {
			__asm__ volatile("wfi" ::: "memory");
		}
	}
	n32h78x_boot_stage = 0x4E333221U; /* ITCM split fits the image */
}
#endif
#endif /* !CONFIG_SOC_N32H787_CM4 */

#ifdef CONFIG_SOC_N32H787_CM4
extern char _vector_start[];
extern char _vector_end[];

/*
 * z_prep_c() calls the generic weak relocate_vector_table() after
 * soc_reset_hook().  The generic Cortex-M implementation points VTOR back
 * at _vector_start (the CM4 xSPI window), which defeats the early copy below
 * and makes IRQ entry depend on the independent xSPI mapping.  Keep the
 * final VTOR value in the CM4 vector SRAM window instead.
 */
void relocate_vector_table(void)
{
	uintptr_t vector_addr = DT_REG_ADDR(DT_NODELABEL(cm4_vector_ram));

	*(volatile uint32_t *)0xE000ED08UL = vector_addr;
	__asm__ volatile("dsb" ::: "memory");
	__asm__ volatile("isb" ::: "memory");
}

static void n32h7_cm4_relocate_vectors(void)
{
	/* The SDK places the CM4 vector table in AHB SRAM2, not in the
	 * CM4 application SRAM/stack bank.  Keep the address tied to DTS so
	 * the memory map and this early boot operation cannot silently diverge.
	 */
	volatile uint32_t *dst = (volatile uint32_t *)DT_REG_ADDR(
		DT_NODELABEL(cm4_vector_ram));
	const volatile uint32_t *src = (const volatile uint32_t *)N32H78X_CM4_FLASH_BASE;
	uintptr_t vector_size = (uintptr_t)_vector_end - (uintptr_t)_vector_start;
	uintptr_t vector_ram_size = DT_REG_SIZE(DT_NODELABEL(cm4_vector_ram));

	n32h78x_boot_stage = 0x4E333210U; /* before CM4 vector copy */
	if (vector_size == 0U || vector_size > vector_ram_size) {
		/* Do not release CM4 with a truncated/out-of-bounds vector table. */
		n32h78x_boot_stage = 0x4E33321EU;
		for (;;) {
			__asm__ volatile("wfi" ::: "memory");
		}
	}
	/* Copy the complete linker-defined vector table. */
	vector_size = (vector_size + sizeof(uint32_t) - 1U) & ~(sizeof(uint32_t) - 1U);
	for (uintptr_t i = 0U; i < vector_size / sizeof(uint32_t); i++) {
		dst[i] = src[i];
	}
#if defined(CONFIG_CACHE_MANAGEMENT)
	(void)sys_cache_data_flush_range((void *)dst, vector_size);
#else
	ARG_UNUSED(vector_size);
#endif
	__asm__ volatile("dsb" ::: "memory");
	*(volatile uint32_t *)0xE000ED08UL = (uintptr_t)dst;
	__asm__ volatile("dsb" ::: "memory");
	__asm__ volatile("isb" ::: "memory");
	n32h78x_boot_stage = 0x4E333214U; /* CM4 VTOR programmed */
}
#endif

#ifdef CONFIG_SOC_RESET_HOOK
#if defined(CONFIG_N32H7_DUALCORE) && defined(CONFIG_SOC_N32H787_CM4)
/* CM4 is released by CM7 only after CM7 publishes READY/v3.  Validate that
 * state before SystemInit() writes shared PWR/RCC registers and before any
 * other shared-peripheral access.
 */
static void n32h78x_cm4_wait_for_cm7_before_system_init(void)
{
	uint32_t wait_loops = 0U;

	while (!n32h7_shared_cm7_is_ready() &&
	       wait_loops++ < CONFIG_N32H78X_CM4_BOOT_TIMEOUT_LOOPS) {
		volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

		if (shared->magic == N32H7_SHARED_MAGIC &&
		    shared->version != N32H7_SHARED_VERSION) {
			break; /* version mismatch: fail fast */
		}
		__asm__ volatile("nop" ::: "memory");
	}
	if (!n32h7_shared_cm7_is_ready()) {
		n32h7_shared_mark_cm4_error();
		for (;;) {
			__asm__ volatile("wfi" ::: "memory");
		}
	}
	n32h7_shared_cm4_early_reset();
}
#endif

#if defined(CONFIG_N32H7_DUALCORE) && defined(CONFIG_SOC_N32H787_CM4)
/*
 * The vendor SystemInit() CM4 branch calls the boot-ROM RDP probe at
 * 0x1ff00011, which is not callable from the released CM4 core and raises a
 * UsageFault before the console or scheduler exists.  Keep the CM4 reset
 * initialization local: enable the FPU, set SEVONPEND and leave vector
 * relocation to n32h7_cm4_relocate_vectors().
 */
static void n32h78x_cm4_system_init(void)
{
#if (__FPU_PRESENT == 1) && (__FPU_USED == 1)
	SCB->CPACR |= ((3UL << (10 * 2)) | (3UL << (11 * 2)));
#endif
	SCB->SCR |= SCB_SCR_SEVONPEND_Msk;
}
#endif

/*
 * N32H7's CM7 reset sequence requires the vendor system initialization:
 * it enables the FPU, selects the CM7 Flash vector window, configures TCM,
 * and selects the board's SMPS supply.  The SDK startup calls this before
 * entering main; run the same hook before Zephyr initializes its MPU/RTOS.
 */
void soc_reset_hook(void)
{
#if defined(CONFIG_ARM_MPU)
	/* A debugger-initiated hot reset may leave the MPU enabled.  Disable it
	 * before the vendor SystemInit() calls the boot ROM, whose unaligned
	 * accesses are only permitted when that memory is Normal (not Device).
	 */
	ARM_MPU_Disable();
	__DSB();
	__ISB();
#endif
	if (n32h78x_reset_magic != N32H7_RESET_MAGIC) {
		n32h78x_reset_magic = N32H7_RESET_MAGIC;
		n32h78x_reset_count = 0U;
	}
	n32h78x_reset_count++;
#if defined(CONFIG_N32H7_DUALCORE) && defined(CONFIG_SOC_N32H787_CM4)
	n32h78x_cm4_wait_for_cm7_before_system_init();
#endif
	n32h78x_reset_cause = RCC->CTRLSTS;
	n32h78x_boot_stage = 0x4E333201U; /* reset hook entered */
#if defined(CONFIG_N32H7_DUALCORE) && !defined(CONFIG_SOC_N32H787_CM4)
	/* CM7 owns the shared control block and establishes the boot generation
	 * that CM4 must observe before touching shared peripherals.  Hold CM4
	 * in reset and reset the shared block before SystemInit() writes shared
	 * PWR/TCM registers.
	 */
	RCC->M4RSTREL &= ~RCC_M4RSTREL_EN;
	n32h7_shared_reset_for_cm7();
	n32h7_shared_publish_cm7_reset_cause(n32h78x_reset_cause);
#endif
#if defined(CONFIG_N32H7_DUALCORE) && defined(CONFIG_SOC_N32H787_CM4)
	n32h78x_cm4_system_init();
#else
	SystemInit();
#endif
#if !defined(CONFIG_SOC_N32H787_CM4) && DT_NODE_HAS_STATUS(DT_CHOSEN(zephyr_itcm), okay)
	/* Must run before the boot copy targets ITCM. */
	n32h78x_verify_itcm_size();
#endif
	/* The reset image deliberately remains on HSI (64 MHz).  The vendor
	 * startup file carries a board-independent default which may describe a
	 * PLL configuration that is not enabled by this Zephyr port.
	 */
	SystemCoreClock = 64000000U;
#if defined(CONFIG_N32H7_DUALCORE) && defined(CONFIG_SOC_N32H787_CM4)
	/* Preserve the CM4-originated reset cause for the next CM7 boot. */
	n32h7_shared_publish_cm4_reset_cause(n32h78x_reset_cause);
#endif
	n32h78x_boot_stage = 0x4E333202U; /* vendor system init complete */
#ifdef CONFIG_SOC_N32H787_CM4
	/* Must run before z_prep_c(): soc_early_init_hook() is reached only from
	 * z_cstart(), after the early vector/interrupt setup has already run.
	 */
	n32h7_cm4_relocate_vectors();
#endif
}
#endif

void soc_early_init_hook(void)
{
	n32h78x_boot_stage = 0x4E333210U; /* early hook entered */
	/* soc_reset_hook() runs before arch_data_copy(), so the initial value in
	 * the vendor image overwrites the reset-time assignment.  Re-assert the
	 * validated HSI 64 MHz value after .data has been copied.
	 */
	SystemCoreClock = 64000000U;
#if !defined(CONFIG_SOC_N32H787_CM4)
	/* Match the vendor RCC_ClearResetFlag() sequence: pulse RMRSTF and
	 * return it to zero so subsequent reset causes can latch normally.
	 */
	RCC->CTRLSTS |= RCC_CTRLSTS_RMRSTF;
	RCC->CTRLSTS &= ~RCC_CTRLSTS_RMRSTF;
	n32h78x_boot_stage = 0x4E333211U; /* reset flag clear complete */
#endif

#if defined(CONFIG_SOC_N32H787_CM4)
	/* CM4 is a companion started/released by CM7; there is no standalone
	 * mode.  Wait for CM7 READY/version v3 before touching shared
	 * peripherals or enabling DCMU.
	 */
	BUILD_ASSERT(IS_ENABLED(CONFIG_N32H78X_CM4_WAIT_FOR_CM7),
		     "N32H78x CM4 must wait for CM7 ready (no standalone mode)");
	uint32_t wait_loops = 0U;

	while (!n32h7_shared_cm7_is_ready() &&
	       wait_loops++ < CONFIG_N32H78X_CM4_BOOT_TIMEOUT_LOOPS) {
		volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

		if (shared->magic == N32H7_SHARED_MAGIC &&
		    shared->version != N32H7_SHARED_VERSION) {
			break; /* version mismatch: fail fast */
		}
		__asm__ volatile("nop" ::: "memory");
	}
	if (!n32h7_shared_cm7_is_ready()) {
		n32h7_shared_mark_cm4_error();
		for (;;) {
			__asm__ volatile("wfi" ::: "memory");
		}
	}
	/* Clear the reset flag only after CM7 READY/v3 is confirmed. */
	RCC->CTRLSTS |= RCC_CTRLSTS_RMRSTF;
	RCC->CTRLSTS &= ~RCC_CTRLSTS_RMRSTF;
	n32h78x_boot_stage = 0x4E333211U; /* reset flag clear complete */
#ifdef CONFIG_N32H78X_DCMU_INIT
	/* CM4 only enables DCMU; CM7 owns reset and must have done it while
	 * CM4 was held in reset.
	 */
	n32h7_dcmu_enable();
#endif
	/* Clear stale CM4 owner rows again after READY and start a new boot
	 * epoch for sequence generation (CM4 is the only writer).
	 */
	n32h7_shared_cm4_prepare_session();
	n32h7_clock_early_gates();
	n32h7_shared_mark_cm4_running();
#else /* CM7 */
#ifdef CONFIG_N32H78X_DCMU_INIT
	/* CM7 initializes DCMU exactly once while CM4 is held in reset. */
	n32h7_dcmu_reset();
	n32h7_dcmu_enable();
#endif
	n32h7_clock_early_gates();
#endif

	/* Keep debug clocks running only for an explicitly requested low-power
	 * test. Production images leave these bits clear for representative
	 * current measurements.
	 */
#ifdef CONFIG_N32H78X_DEBUG_LOW_POWER
	DBG->CTRL |= DBG_CTRL_M7SLEEP | DBG_CTRL_M7STOP | DBG_CTRL_M7STBY |
		DBG_CTRL_M4SLEEP | DBG_CTRL_M4STOP | DBG_CTRL_M4STBY;
#endif
	/* The Zephyr vector table starts in the XSPI1 remap window. */
#ifdef CONFIG_SOC_N32H787_CM4
	/* Vector relocation is performed in soc_reset_hook before z_prep_c. */
#elif !defined(CONFIG_SRAM_VECTOR_TABLE)
	*(volatile uint32_t *)0xE000ED08UL = N32H78X_FLASH_BASE;
#else
	/* The generic Cortex-M boot path copied the table to its SRAM/ITCM
	 * location and programmed VTOR before this hook runs; keep it.
	 */
#endif
	__asm__ volatile("dsb" ::: "memory");
	__asm__ volatile("isb" ::: "memory");
	n32h78x_boot_stage = 0x4E333203U; /* Zephyr early init complete */
}

#if defined(CONFIG_N32H78X_START_M4) && !defined(CONFIG_SOC_N32H787_CM4)
#define DT_DRV_COMPAT nsing_n32h7_gpio
#if defined(CONFIG_GPIO_N32H7)
#define N32H78X_GPIO_DEV(n) DEVICE_DT_INST_GET(n),
static const struct device *const n32h78x_gpio_devs[] = {
	DT_INST_FOREACH_STATUS_OKAY(N32H78X_GPIO_DEV)
};
#undef N32H78X_GPIO_DEV
#endif

static bool n32h78x_cm4_image_valid(void)
{
	const volatile uint32_t *vt =
		(const volatile uint32_t *)N32H78X_CM4_FLASH_BASE;
	uint32_t sp = vt[0];
	uint32_t reset = vt[1];

	/* Erased flash or a non-CM4 image has an invalid initial SP.  The CM4
	 * stack lives in AHB SRAM (0x3001a000..0x3001f000); also accept the
	 * 0x20000000 SRAM alias used by some memory layouts.
	 */
	if (!((sp >= 0x30000400UL && sp <= 0x3001f000UL) ||
	      (sp >= 0x20000000UL && sp <= 0x20010000UL))) {
		return false;
	}
	/* Reset vector must point into the CM4 flash window, relocated SRAM
	 * code or the CM4 vector table RAM.
	 */
	return (reset >= N32H78X_CM4_FLASH_BASE &&
		reset < (N32H78X_CM4_FLASH_BASE + 0x80000UL)) ||
	       (reset >= 0x30000400UL && reset < 0x3001f000UL) ||
	       (reset >= 0x30020000UL && reset < 0x30040000UL);
}

/* Release the independently linked CM4 image after the global lock manager
 * is ready and CM7 has published its ready state.
 */
static int n32h78x_start_m4(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	/* All initialization that can take the global lock (clock 30, AFIO 31,
	 * GPIO/INTC 40) must have completed before CM4 is released.
	 */
	if (!n32h7_lock_ready()) {
		n32h78x_boot_stage = 0x4E333205U;
		return -ENODEV;
	}
	if (shared->magic != N32H7_SHARED_MAGIC ||
	    shared->version != N32H7_SHARED_VERSION) {
		n32h78x_boot_stage = 0x4E333206U;
		return -EIO;
	}
#if defined(CONFIG_GPIO_N32H7)
	for (size_t i = 0; i < ARRAY_SIZE(n32h78x_gpio_devs); i++) {
		if (!device_is_ready(n32h78x_gpio_devs[i])) {
			n32h78x_boot_stage = 0x4E333205U;
			return -ENODEV;
		}
	}
#endif
	/* Publish the CM7 ownership rows as valid before releasing the peer so
	 * CM4 can distinguish "no ownership" from "not published yet".
	 */
	n32h7_shared_publish_cm7_owner_valid();
	__ASSERT(shared->exti_owner_valid[0][0] == N32H7_EXTI_OWNER_VALID_MAGIC,
		 "CM7 EXTI owner valid not published");
	__ASSERT(shared->gpio_pin_owner_valid[0][0] == N32H7_GPIO_OWNER_VALID_MAGIC,
		 "CM7 GPIO owner valid not published");
	__ASSERT(shared->exti_owner_valid[0][1] == shared->reset_generation &&
		 shared->gpio_pin_owner_valid[0][1] == shared->reset_generation,
		 "CM7 owner valid generation mismatch");
	/* Switch LOCAL -> MANAGER before publishing READY so the first CM4
	 * request is served by the manager path.
	 */
	n32h7_lock_dcmu_start_manager();
	n32h7_shared_publish_cm7_ready();
	__asm__ volatile("dsb sy" ::: "memory");
	if (!n32h78x_cm4_image_valid()) {
		n32h78x_boot_stage = 0x4E333207U; /* no paired CM4 image */
		return -ENODEV;
	}
	n32h7_cm4_release(N32H78X_CM4_FLASH_BASE);
	n32h78x_boot_stage = 0x4E333204U; /* CM4 reset released */
	return 0;
}
#undef DT_DRV_COMPAT

/* Match STM32H7's dual-core sequencing: release CM4 after application-level
 * CM7 initialization, rather than at the earliest POST_KERNEL priority.
 */
SYS_INIT(n32h78x_start_m4, POST_KERNEL, CONFIG_APPLICATION_INIT_PRIORITY);
#endif

#ifdef CONFIG_N32H78X_DISABLE_WFI
bool z_arm_on_enter_cpu_idle(void)
{
	return false;
}
#endif
