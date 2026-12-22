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

#define DT_DRV_COMPAT nsing_n32h7_dcmu

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/mbox.h>
#include <zephyr/irq.h>
#include <zephyr/sys/util.h>

#include <n32h7_hal.h>
#if defined(CONFIG_N32H7_DCMU_LOCK)
#include <n32h7_lock_dcmu.h>
#endif

#define N32H7_DCMU_CHANNELS 4U

#if defined(CONFIG_N32H7_DCMU_LOCK)
#define N32H7_DCMU_NODE DT_INST(0, nsing_n32h7_dcmu)
BUILD_ASSERT(DT_NODE_HAS_PROP(N32H7_DCMU_NODE, nsing_lock_channel),
	     "CONFIG_N32H7_DCMU_LOCK requires nsing,lock-channel in board DTS");
BUILD_ASSERT(DT_PROP(N32H7_DCMU_NODE, nsing_lock_channel) == 3,
	     "lock channel must be 3");
BUILD_ASSERT(CONFIG_N32H7_DCMU_MBOX_INIT_PRIORITY <
	     CONFIG_N32H7_DCMU_LOCK_INIT_PRIORITY);
BUILD_ASSERT(CONFIG_N32H7_DCMU_LOCK_INIT_PRIORITY <
	     CONFIG_CLOCK_CONTROL_INIT_PRIORITY);
#endif

#if defined(CONFIG_SOC_N32H787_CM4) || IS_ENABLED(CONFIG_N32H78X_START_M4)
BUILD_ASSERT(IS_ENABLED(CONFIG_N32H7_LOCK) &&
	     IS_ENABLED(CONFIG_N32H7_DCMU_LOCK) &&
	     IS_ENABLED(CONFIG_MBOX_N32H7_DCMU),
	     "N32H78x CM4/START_M4 requires MBOX_N32H7_DCMU + N32H7_LOCK + N32H7_DCMU_LOCK");
#endif

#if defined(CONFIG_N32H7_DCMU_LOCK) && \
	DT_INST_NODE_HAS_PROP(0, nsing_lock_channel)
#define N32H7_DCMU_LOCK_RESERVED 1
#define N32H7_DCMU_LOCK_CH DT_INST_PROP(0, nsing_lock_channel)
BUILD_ASSERT(N32H7_DCMU_LOCK_CH == 3, "lock channel must be 3");
#define N32H7_DCMU_EXPOSED_CHANNELS 3U
#define N32H7_DCMU_INIT_LEVEL PRE_KERNEL_1
#define N32H7_DCMU_INIT_PRIORITY CONFIG_N32H7_DCMU_MBOX_INIT_PRIORITY
#else
#define N32H7_DCMU_LOCK_RESERVED 0
#define N32H7_DCMU_EXPOSED_CHANNELS N32H7_DCMU_CHANNELS
#define N32H7_DCMU_INIT_LEVEL POST_KERNEL
#define N32H7_DCMU_INIT_PRIORITY CONFIG_MBOX_INIT_PRIORITY
#endif

struct n32h7_dcmu_data {
	mbox_callback_t callback[N32H7_DCMU_CHANNELS];
	void *user_data[N32H7_DCMU_CHANNELS];
	uint8_t enabled_mask; /* application channels 0..2 only */
	bool lock_reserved;
	bool irq_on;
};

static void n32h7_dcmu_isr(const void *arg)
{
	const struct device *dev = arg;
	struct n32h7_dcmu_data *data = dev->data;

	for (unsigned int iter = 0U; iter < 8U; iter++) {
		bool did = false;
		uint32_t sts = DCMU->STS;

#if defined(CONFIG_N32H7_DCMU_LOCK)
		if (data->lock_reserved && (sts & DCMU_STS_RFF3) != 0U) {
			uint32_t payload = DCMU->RCVMSG[3]; /* clears RFF3 */

			__asm__ volatile("dmb sy" ::: "memory");
			if ((sts & DCMU_STS_GPIF3) != 0U) {
				DCMU->STS = DCMU_STS_GPIF3; /* single-bit W1C */
			}
			n32h7_lock_dcmu_rx_isr(payload);
			did = true;
		}
		if (data->lock_reserved &&
		    (DCMU->STS & DCMU_STS_TEF3) != 0U &&
		    (DCMU->CTRL & DCMU_CTRL_TEIE3) != 0U) {
			n32h7_lock_dcmu_tx_isr();
			did = true;
		}
#endif
		uint32_t app_pending, rff_all = 0U, en_bits = 0U;
		unsigned int key = irq_lock();

		for (uint32_t ch = 0U; ch < N32H7_DCMU_EXPOSED_CHANNELS; ch++) {
			if ((sts & BIT(27U - ch)) != 0U) {
				rff_all |= BIT(27U - ch);
			}
			if ((data->enabled_mask & BIT(ch)) != 0U) {
				en_bits |= BIT(27U - ch);
			}
		}
		app_pending = rff_all & en_bits;
		irq_unlock(key);

		for (uint32_t ch = 0U; ch < N32H7_DCMU_EXPOSED_CHANNELS; ch++) {
			mbox_callback_t cb;
			void *ud;
			uint32_t payload;

			if ((app_pending & BIT(27U - ch)) == 0U) {
				continue;
			}
			payload = DCMU->RCVMSG[ch]; /* clears RFFch */
			__asm__ volatile("dmb sy" ::: "memory");
			if ((sts & BIT(31U - ch)) != 0U) {
				DCMU->STS = BIT(31U - ch); /* W1C if set */
			}
			key = irq_lock();
			cb = data->callback[ch];
			ud = data->user_data[ch];
			irq_unlock(key);
			if (cb != NULL) {
				struct mbox_msg msg = {
					.data = &payload, .size = sizeof(payload)
				};

				cb(dev, (uint32_t)ch, ud, &msg);
			}
			did = true;
		}
		if (!did) {
			break;
		}
	}
}

static int n32h7_dcmu_mbox_send(const struct device *dev, mbox_channel_id_t channel,
				const struct mbox_msg *msg)
{
	unsigned int key;
	int ret = 0;
	uint32_t payload;

	if (channel >= 32U) {
		return -EINVAL;
	}
	if (channel >= N32H7_DCMU_EXPOSED_CHANNELS || msg == NULL ||
	    msg->data == NULL || msg->size != sizeof(uint32_t)) {
		return -EINVAL;
	}
	/* Copy payload before taking irq_lock to keep the critical section
	 * bounded; msg is caller-owned and may be on stack.
	 */
	memcpy(&payload, msg->data, sizeof(payload));

	key = irq_lock();
	if ((DCMU->STS & BIT(23U - channel)) == 0U) {
		ret = -EBUSY;
	} else {
		DCMU->TXMSG[channel] = payload;
	}
	irq_unlock(key);
	return ret;
}

static int n32h7_dcmu_register_callback(const struct device *dev,
					mbox_channel_id_t channel, mbox_callback_t cb,
					void *user_data)
{
	struct n32h7_dcmu_data *data = dev->data;
	unsigned int key;

	if (channel >= 32U) {
		return -EINVAL;
	}
	if (channel >= N32H7_DCMU_EXPOSED_CHANNELS) {
		return -EINVAL;
	}
	key = irq_lock();
	data->callback[channel] = cb;
	data->user_data[channel] = user_data;
	irq_unlock(key);
	return 0;
}

static int n32h7_dcmu_set_enabled(const struct device *dev, mbox_channel_id_t channel,
				  bool enable)
{
	struct n32h7_dcmu_data *data = dev->data;
	uint32_t bit;
	unsigned int key;
	int ret = 0;

	if (channel >= 32U) {
		return -EINVAL;
	}
	if (channel >= N32H7_DCMU_EXPOSED_CHANNELS) {
		return -EINVAL;
	}
	bit = BIT(27U - channel);

	key = irq_lock();
	if (enable == ((data->enabled_mask & BIT(channel)) != 0U)) {
		ret = -EALREADY;
		goto out;
	}
	if (enable) {
		uint32_t ctrl = DCMU->CTRL;

		ctrl |= bit;
		DCMU->CTRL = ctrl;
		data->enabled_mask |= BIT(channel);
		if (!data->irq_on) {
			irq_enable(DT_INST_IRQN(0));
			data->irq_on = true;
		}
	} else {
		uint32_t ctrl = DCMU->CTRL;

		ctrl &= ~bit;
		DCMU->CTRL = ctrl;
		data->enabled_mask &= ~BIT(channel);
		if (!data->lock_reserved && data->enabled_mask == 0U) {
			irq_disable(DT_INST_IRQN(0));
			data->irq_on = false;
		}
	}
out:
	irq_unlock(key);
	return ret;
}

static int n32h7_dcmu_init(const struct device *dev)
{
	struct n32h7_dcmu_data *data = dev->data;

	n32h7_dcmu_enable();
	/* Do not drain application RFF here: messages may arrive before the
	 * application enables/registers callbacks.  The lock module drains
	 * stale channel 3 messages in its own init.
	 */
	IRQ_CONNECT(DT_INST_IRQN(0), DT_INST_IRQ(0, priority),
		    n32h7_dcmu_isr, DEVICE_DT_INST_GET(0), 0);

#if N32H7_DCMU_LOCK_RESERVED
	{
		unsigned int key = irq_lock();

		data->lock_reserved = true;
		data->enabled_mask = 0U;
		DCMU->CTRL |= DCMU_CTRL_RFIE3;
		irq_enable(DT_INST_IRQN(0));
		data->irq_on = true;
		irq_unlock(key);
	}
#else
	data->lock_reserved = false;
	data->enabled_mask = 0U;
	irq_disable(DT_INST_IRQN(0));
	data->irq_on = false;
#endif
	return 0;
}

static int n32h7_dcmu_mtu(const struct device *dev)
{
	ARG_UNUSED(dev);

	return sizeof(uint32_t);
}

static uint32_t n32h7_dcmu_max_channels(const struct device *dev)
{
	ARG_UNUSED(dev);

	return N32H7_DCMU_EXPOSED_CHANNELS;
}

static DEVICE_API(mbox, n32h7_dcmu_api) = {
	.send = n32h7_dcmu_mbox_send,
	.register_callback = n32h7_dcmu_register_callback,
	.mtu_get = n32h7_dcmu_mtu,
	.max_channels_get = n32h7_dcmu_max_channels,
	.set_enabled = n32h7_dcmu_set_enabled,
};

static struct n32h7_dcmu_data n32h7_dcmu_data;

DEVICE_DT_INST_DEFINE(0, n32h7_dcmu_init, NULL, &n32h7_dcmu_data, NULL,
		      N32H7_DCMU_INIT_LEVEL, N32H7_DCMU_INIT_PRIORITY,
		      &n32h7_dcmu_api);
