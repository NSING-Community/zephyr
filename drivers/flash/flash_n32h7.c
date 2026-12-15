/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 *
 * N32H7 SIP flash driver.
 *
 * The SIP flash is programmed through the vendor boot ROM entry points used
 * by the N32H78x_2048.FLM J-Link flash algorithm: 0x1FFF7A01 (init),
 * 0x1FFF7C81 (erase sector) and 0x1FFF7B81 (program).  The driver must run
 * from ITCM/SRAM: the XIP flash is unavailable while the ROM erases or
 * programs it, so no code may be fetched from it during those calls.
 */

#define DT_DRV_COMPAT nsing_n32h7_flash_controller

#include <errno.h>
#include <string.h>

#include <zephyr/cache.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

#define N32H7_FLASH_NODE       DT_INST(0, soc_nv_flash)
#define N32H7_FLASH_BASE       DT_REG_ADDR(N32H7_FLASH_NODE)
#define N32H7_FLASH_SIZE       DT_REG_SIZE(N32H7_FLASH_NODE)
#define N32H7_FLASH_WRITE_SIZE DT_PROP(N32H7_FLASH_NODE, write_block_size)
#define N32H7_FLASH_PAGE_SIZE  DT_PROP(N32H7_FLASH_NODE, erase_block_size)

/* Vendor boot ROM flash programming entry points (Thumb addresses). */
#define N32H7_ROM_FLASH_INIT    0x1FFF7A01U
#define N32H7_ROM_FLASH_ERASE   0x1FFF7C81U
#define N32H7_ROM_FLASH_PROGRAM 0x1FFF7B81U

/* RCC AXIEN4 gates the SIP flash controller to both cores. */
#define N32H7_RCC_AXIEN4_OFFSET 0x14CU
#define N32H7_RCC_AXIEN4_XSPI1  (BIT(31) | BIT(30))

typedef void (*n32h7_rom_init_t)(void);
typedef uint32_t (*n32h7_rom_erase_t)(uint32_t addr);
typedef uint32_t (*n32h7_rom_program_t)(uint32_t addr, const void *data, uint32_t len);

BUILD_ASSERT(N32H7_FLASH_WRITE_SIZE == 16U,
	     "N32H7 SIP flash programs 16 bytes at a time");
BUILD_ASSERT(N32H7_FLASH_PAGE_SIZE == 0x1000U,
	     "N32H7 SIP flash sector is 4 KiB");
BUILD_ASSERT((N32H7_FLASH_SIZE % N32H7_FLASH_PAGE_SIZE) == 0U,
	     "Flash size must be a multiple of its sector size");

struct n32h7_flash_data {
	struct k_sem lock;
};

static struct n32h7_flash_data n32h7_flash_data;

static const struct flash_parameters n32h7_flash_parameters = {
	.write_block_size = N32H7_FLASH_WRITE_SIZE,
	.erase_value = 0xff,
};

static bool n32h7_flash_valid_range(off_t offset, size_t len)
{
	return offset >= 0 && (size_t)offset <= N32H7_FLASH_SIZE &&
	       len <= (N32H7_FLASH_SIZE - (size_t)offset);
}

static int n32h7_flash_read(const struct device *dev, off_t offset, void *data, size_t len)
{
	ARG_UNUSED(dev);

	if (len == 0U) {
		return 0;
	}

	if (data == NULL || !n32h7_flash_valid_range(offset, len)) {
		return -EINVAL;
	}

	sys_cache_data_invd_range((void *)(N32H7_FLASH_BASE + (uintptr_t)offset), len);
	memcpy(data, (const void *)(N32H7_FLASH_BASE + (uintptr_t)offset), len);

	return 0;
}

static int n32h7_flash_write(const struct device *dev, off_t offset, const void *data, size_t len)
{
	struct n32h7_flash_data *dev_data = dev->data;
	const uint8_t *src = data;
	uint8_t buf[N32H7_FLASH_WRITE_SIZE] __aligned(N32H7_FLASH_WRITE_SIZE);
	unsigned int key;
	int ret = 0;

	if (len == 0U) {
		return 0;
	}

	if (data == NULL || !n32h7_flash_valid_range(offset, len) ||
	    !IS_ALIGNED(offset, N32H7_FLASH_WRITE_SIZE) ||
	    !IS_ALIGNED(len, N32H7_FLASH_WRITE_SIZE)) {
		return -EINVAL;
	}

	k_sem_take(&dev_data->lock, K_FOREVER);
	key = irq_lock();

	for (size_t pos = 0U; pos < len; pos += N32H7_FLASH_WRITE_SIZE) {
		memcpy(buf, src + pos, N32H7_FLASH_WRITE_SIZE);
		sys_cache_data_flush_range(buf, sizeof(buf));

		if (((n32h7_rom_program_t)(uintptr_t)N32H7_ROM_FLASH_PROGRAM)(
			    (uint32_t)(N32H7_FLASH_BASE + (uint32_t)offset + pos), buf,
			    sizeof(buf)) != 0U) {
			ret = -EIO;
			break;
		}
	}

	sys_cache_data_invd_range((void *)(N32H7_FLASH_BASE + (uintptr_t)offset), len);

	irq_unlock(key);
	k_sem_give(&dev_data->lock);

	return ret;
}

static int n32h7_flash_erase(const struct device *dev, off_t offset, size_t size)
{
	struct n32h7_flash_data *dev_data = dev->data;
	unsigned int key;
	int ret = 0;

	if (size == 0U) {
		return 0;
	}

	if (!n32h7_flash_valid_range(offset, size) ||
	    !IS_ALIGNED(offset, N32H7_FLASH_PAGE_SIZE) ||
	    !IS_ALIGNED(size, N32H7_FLASH_PAGE_SIZE)) {
		return -EINVAL;
	}

	k_sem_take(&dev_data->lock, K_FOREVER);
	key = irq_lock();

	for (size_t pos = 0U; pos < size; pos += N32H7_FLASH_PAGE_SIZE) {
		if (((n32h7_rom_erase_t)(uintptr_t)N32H7_ROM_FLASH_ERASE)(
			    (uint32_t)(N32H7_FLASH_BASE + (uint32_t)offset + pos)) != 0U) {
			ret = -EIO;
			break;
		}
	}

	sys_cache_data_invd_range((void *)(N32H7_FLASH_BASE + (uintptr_t)offset), size);

	irq_unlock(key);
	k_sem_give(&dev_data->lock);

	return ret;
}

static const struct flash_parameters *n32h7_flash_get_parameters(const struct device *dev)
{
	ARG_UNUSED(dev);

	return &n32h7_flash_parameters;
}

static int n32h7_flash_get_size(const struct device *dev, uint64_t *size)
{
	ARG_UNUSED(dev);

	*size = N32H7_FLASH_SIZE;

	return 0;
}

#ifdef CONFIG_FLASH_PAGE_LAYOUT
static void n32h7_flash_page_layout(const struct device *dev,
				    const struct flash_pages_layout **layout,
				    size_t *layout_size)
{
	static const struct flash_pages_layout flash_layout = {
		.pages_count = N32H7_FLASH_SIZE / N32H7_FLASH_PAGE_SIZE,
		.pages_size = N32H7_FLASH_PAGE_SIZE,
	};

	ARG_UNUSED(dev);

	*layout = &flash_layout;
	*layout_size = 1U;
}
#endif

static DEVICE_API(flash, n32h7_flash_api) = {
	.read = n32h7_flash_read,
	.write = n32h7_flash_write,
	.erase = n32h7_flash_erase,
	.get_parameters = n32h7_flash_get_parameters,
	.get_size = n32h7_flash_get_size,
#ifdef CONFIG_FLASH_PAGE_LAYOUT
	.page_layout = n32h7_flash_page_layout,
#endif
};

static int n32h7_flash_init(const struct device *dev)
{
	struct n32h7_flash_data *data = dev->data;
	uintptr_t rcc = DT_REG_ADDR(DT_NODELABEL(rcc));

	k_sem_init(&data->lock, 1, 1);

	sys_write32(sys_read32(rcc + N32H7_RCC_AXIEN4_OFFSET) | N32H7_RCC_AXIEN4_XSPI1,
		    rcc + N32H7_RCC_AXIEN4_OFFSET);

	((n32h7_rom_init_t)(uintptr_t)N32H7_ROM_FLASH_INIT)();

	return 0;
}

DEVICE_DT_INST_DEFINE(0, n32h7_flash_init, NULL, &n32h7_flash_data, NULL, POST_KERNEL,
		      CONFIG_FLASH_INIT_PRIORITY, &n32h7_flash_api);
