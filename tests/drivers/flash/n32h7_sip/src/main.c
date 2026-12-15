/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 *
 * Erase, program and read back the last 4 KiB sector of the Cortex-M7 SIP
 * flash bank.  The bank-2 Cortex-M4 image starts at 0x15080000, immediately
 * after this sector, so the test never touches it.
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/linker/sections.h>
#include <zephyr/ztest.h>

#define N32H7_FLASH_NODE DT_NODELABEL(flash_controller)

#define N32H7_FLASH_RESULT_PASS 0x464C4153U
#define N32H7_FLASH_RESULT_FAIL 0x4641494CU

Z_GENERIC_SECTION(.noinit) volatile uint32_t n32h7_flash_test_result;

static const uint8_t pattern[16] = {
	0x4e, 0x33, 0x32, 0x48, 0x37, 0x38, 0x78, 0x00,
	0x5a, 0xa5, 0x5a, 0xa5, 0x00, 0xff, 0x00, 0xff,
};

ZTEST(n32h7_flash, test_erase_write_read)
{
	const struct device *flash = DEVICE_DT_GET(N32H7_FLASH_NODE);
	uint8_t readback[sizeof(pattern)];
	uint64_t size;
	off_t offset;
	const size_t sector_size = 0x1000U;

	n32h7_flash_test_result = N32H7_FLASH_RESULT_FAIL;

	zassert_true(device_is_ready(flash), "flash controller is not ready");
	zassert_ok(flash_get_size(flash, &size), "failed to read flash size");
	zassert_true(size >= sector_size, "flash is smaller than one sector");

	offset = (off_t)(size - sector_size);

	zassert_ok(flash_erase(flash, offset, sector_size), "flash erase failed");
	zassert_ok(flash_write(flash, offset, pattern, sizeof(pattern)), "flash write failed");
	zassert_ok(flash_read(flash, offset, readback, sizeof(readback)), "flash read failed");
	zassert_mem_equal(readback, pattern, sizeof(pattern), "flash readback mismatch");
	zassert_ok(flash_erase(flash, offset, sector_size), "final flash erase failed");

	n32h7_flash_test_result = N32H7_FLASH_RESULT_PASS;
}

ZTEST_SUITE(n32h7_flash, NULL, NULL, NULL, NULL, NULL);
