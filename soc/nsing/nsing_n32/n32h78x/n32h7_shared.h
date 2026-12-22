/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_NSING_NSING_N32_N32H78X_N32H7_SHARED_H_
#define ZEPHYR_SOC_NSING_NSING_N32_N32H78X_N32H7_SHARED_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/cache.h>
#include <zephyr/sys/util.h>

#define N32H7_SHARED_BASE 0x3001F000UL
#define N32H7_SHARED_MAGIC 0x4E333253UL
#define N32H7_SHARED_VERSION 3U

#define N32H7_EXTI_OWNER_WORDS 3U
#define N32H7_EXTI_OWNER_ROW_WORDS 8U
#define N32H7_EXTI_OWNER_LINES 91U
#define N32H7_EXTI_CFG_ROW_WORDS 96U
#define N32H7_GPIO_PORT_COUNT 11U
#define N32H7_GPIO_PIN_OWNER_WORDS 11U
#define N32H7_GPIO_PIN_OWNER_ROW_WORDS 16U
#define N32H7_VALID_ROW_WORDS 8U
#define N32H7_LOCK_DIAG_WORDS 4U
#define N32H7_LOCK_DIAG_ROW_WORDS 8U
#define N32H7_EXTI_OWNER_VALID_MAGIC 0x45585449U
#define N32H7_GPIO_OWNER_VALID_MAGIC 0x4750494FU

struct n32h7_shared_ctrl {
	/* v2 prefix kept at identical offsets */
	uint32_t magic;
	uint32_t version;
	uint32_t cm4_state;
	uint32_t cm4_heartbeat;
	uint32_t reserved[4];
	uint32_t cm7_state;
	uint32_t reserved2[3];
	uint32_t cm4_reset_cause;
	uint32_t cm7_reset_cause;
	uint32_t reset_generation;
	uint32_t reserved3;

	/* v3: per-core rows padded to whole 32B cache lines */
	uint32_t exti_owner[2][N32H7_EXTI_OWNER_ROW_WORDS] __aligned(32);
	uint32_t exti_owner_cfg[2][N32H7_EXTI_CFG_ROW_WORDS] __aligned(32);
	uint32_t exti_owner_valid[2][N32H7_VALID_ROW_WORDS] __aligned(32);
	uint32_t gpio_pin_owner[2][N32H7_GPIO_PIN_OWNER_ROW_WORDS] __aligned(32);
	uint32_t gpio_pin_owner_valid[2][N32H7_VALID_ROW_WORDS] __aligned(32);
	uint32_t lock_diag[2][N32H7_LOCK_DIAG_ROW_WORDS] __aligned(32);

	uint32_t cm4_boot_epoch __aligned(32);
	uint32_t _pad_boot[7];

	uint32_t lock_mgr_suspended __aligned(32);
	uint32_t _pad_susp[7];
	uint32_t reserved4[6];
};

BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, exti_owner) % 32U == 0U);
BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, exti_owner_cfg) % 32U == 0U);
BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, exti_owner_valid) % 32U == 0U);
BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, gpio_pin_owner) % 32U == 0U);
BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, gpio_pin_owner_valid) % 32U == 0U);
BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, lock_diag) % 32U == 0U);
BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, cm4_boot_epoch) % 32U == 0U);
BUILD_ASSERT(offsetof(struct n32h7_shared_ctrl, lock_mgr_suspended) % 32U == 0U);
BUILD_ASSERT(sizeof(((struct n32h7_shared_ctrl *)0)->exti_owner[0]) % 32U == 0U);
BUILD_ASSERT(sizeof(((struct n32h7_shared_ctrl *)0)->exti_owner_cfg[0]) % 32U == 0U);
BUILD_ASSERT(sizeof(((struct n32h7_shared_ctrl *)0)->exti_owner_valid[0]) % 32U == 0U);
BUILD_ASSERT(sizeof(((struct n32h7_shared_ctrl *)0)->gpio_pin_owner[0]) % 32U == 0U);
BUILD_ASSERT(sizeof(((struct n32h7_shared_ctrl *)0)->gpio_pin_owner_valid[0]) % 32U == 0U);
BUILD_ASSERT(sizeof(((struct n32h7_shared_ctrl *)0)->lock_diag[0]) % 32U == 0U);

#define N32H7_CM4_STATE_RESET 0U
#define N32H7_CM4_STATE_RUNNING 1U
#define N32H7_CM4_STATE_READY 2U
#define N32H7_CM4_STATE_ERROR 0xEEU
#define N32H7_CM7_STATE_READY 1U
#define N32H7_CM7_STATE_RESET 0U

static inline volatile struct n32h7_shared_ctrl *n32h7_shared_ctrl(void)
{
	return (volatile struct n32h7_shared_ctrl *)N32H7_SHARED_BASE;
}

static inline void n32h7_shared_flush(void *addr, size_t len)
{
#if defined(CONFIG_CACHE_MANAGEMENT)
	(void)sys_cache_data_flush_range(addr, len);
#else
	ARG_UNUSED(addr);
	ARG_UNUSED(len);
#endif
	__asm__ volatile("dmb sy" ::: "memory");
}

static inline void n32h7_shared_invd(void *addr, size_t len)
{
#if defined(CONFIG_CACHE_MANAGEMENT)
	(void)sys_cache_data_invd_range(addr, len);
#else
	ARG_UNUSED(addr);
	ARG_UNUSED(len);
#endif
	__asm__ volatile("dmb sy" ::: "memory");
}

static inline void n32h7_shared_publish_cm7_ready(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	shared->magic = N32H7_SHARED_MAGIC;
	shared->version = N32H7_SHARED_VERSION;
	shared->cm7_state = N32H7_CM7_STATE_READY;
	n32h7_shared_flush((void *)shared, sizeof(*shared));
}

/* Publish the CM7 ownership rows as valid (empty rows right after reset) so
 * the CM4 peer can distinguish "no ownership" from "not published yet".
 */
static inline void n32h7_shared_publish_cm7_owner_valid(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	uint32_t generation = shared->reset_generation;

	/* Publish the generation before the magic word so peer_valid_locked()
	 * can accept the empty rows for this boot generation.  The shared
	 * block is mapped non-cacheable, so DMB ordering is sufficient; the
	 * flush calls remain safe no-ops for cache-enabled builds.
	 */
	shared->exti_owner_valid[0][1] = generation;
	shared->gpio_pin_owner_valid[0][1] = generation;
	__asm__ volatile("dmb sy" ::: "memory");
	shared->exti_owner_valid[0][0] = N32H7_EXTI_OWNER_VALID_MAGIC;
	shared->gpio_pin_owner_valid[0][0] = N32H7_GPIO_OWNER_VALID_MAGIC;
	__asm__ volatile("dmb sy" ::: "memory");
	n32h7_shared_flush((void *)&shared->exti_owner_valid[0][0],
			   sizeof(shared->exti_owner_valid[0]));
	n32h7_shared_flush((void *)&shared->gpio_pin_owner_valid[0][0],
			   sizeof(shared->gpio_pin_owner_valid[0]));
}

static inline void n32h7_shared_reset_for_cm7(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	uint32_t generation = (shared->magic == N32H7_SHARED_MAGIC &&
			       shared->version == N32H7_SHARED_VERSION) ?
			      shared->reset_generation + 1U : 0U;

	shared->magic = N32H7_SHARED_MAGIC;
	shared->version = N32H7_SHARED_VERSION;
	shared->cm4_state = N32H7_CM4_STATE_RESET;
	shared->cm4_heartbeat = 0U;
	shared->cm7_state = N32H7_CM7_STATE_RESET;
	shared->reserved[0] = 0U;
	shared->reserved[1] = 0U;
	shared->reserved[2] = 0U;
	shared->reserved[3] = 0U;
	shared->reserved2[0] = 0U;
	shared->reserved2[1] = 0U;
	shared->reserved2[2] = 0U;
	shared->reset_generation = generation;
	if (generation == 0U) {
		shared->cm4_reset_cause = 0U;
		shared->cm7_reset_cause = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_EXTI_OWNER_ROW_WORDS; i++) {
		shared->exti_owner[0][i] = 0U;
		shared->exti_owner[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_EXTI_CFG_ROW_WORDS; i++) {
		shared->exti_owner_cfg[0][i] = 0U;
		shared->exti_owner_cfg[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_VALID_ROW_WORDS; i++) {
		shared->exti_owner_valid[0][i] = 0U;
		shared->exti_owner_valid[1][i] = 0U;
		shared->gpio_pin_owner_valid[0][i] = 0U;
		shared->gpio_pin_owner_valid[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_GPIO_PIN_OWNER_ROW_WORDS; i++) {
		shared->gpio_pin_owner[0][i] = 0U;
		shared->gpio_pin_owner[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_LOCK_DIAG_ROW_WORDS; i++) {
		shared->lock_diag[0][i] = 0U;
		shared->lock_diag[1][i] = 0U;
	}
	shared->lock_mgr_suspended = 0U;
	for (uint32_t i = 0U; i < ARRAY_SIZE(shared->reserved4); i++) {
		shared->reserved4[i] = 0U;
	}
	n32h7_shared_flush((void *)shared, sizeof(*shared));
}

/* Clear the peer core's ownership rows without invalidating the session
 * generation.  Used by the manager when it consumes the client's boot
 * RELEASE(0) handshake: the client has already latched the current
 * generation and must not see it change underneath the handshake.
 */
static inline void n32h7_shared_clear_peer_owners(uint8_t peer_core)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	if (peer_core > 1U) {
		return;
	}
	for (uint32_t i = 0U; i < N32H7_EXTI_OWNER_ROW_WORDS; i++) {
		shared->exti_owner[peer_core][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_EXTI_CFG_ROW_WORDS; i++) {
		shared->exti_owner_cfg[peer_core][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_VALID_ROW_WORDS; i++) {
		shared->exti_owner_valid[peer_core][i] = 0U;
		shared->gpio_pin_owner_valid[peer_core][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_GPIO_PIN_OWNER_ROW_WORDS; i++) {
		shared->gpio_pin_owner[peer_core][i] = 0U;
	}
	__asm__ volatile("dmb sy" ::: "memory");
	n32h7_shared_flush((void *)shared, sizeof(*shared));
}

/* Clear the peer core's ownership rows and invalidate any in-flight peer
 * session by advancing the reset generation.
 */
static inline void n32h7_shared_reset_peer_owners(uint8_t peer_core)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	if (peer_core > 1U) {
		return;
	}
	n32h7_shared_clear_peer_owners(peer_core);
	shared->reset_generation++;
	n32h7_shared_flush((void *)&shared->reset_generation,
			   sizeof(shared->reset_generation));
}

static inline void n32h7_shared_publish_cm4_reset_cause(uint32_t cause)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	shared->cm4_reset_cause = cause;
	n32h7_shared_flush((void *)&shared->cm4_reset_cause,
			   sizeof(shared->cm4_reset_cause));
}

static inline void n32h7_shared_publish_cm7_reset_cause(uint32_t cause)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	shared->cm7_reset_cause = cause;
	n32h7_shared_flush((void *)&shared->cm7_reset_cause,
			   sizeof(shared->cm7_reset_cause));
}

static inline bool n32h7_shared_cm7_is_ready(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	/* The shared block is mapped NOCACHE by both cores (DT memory-attr),
	 * so this invalidate is a no-op on current targets and only retained
	 * for cache-enabled fallback builds.
	 */
	n32h7_shared_invd((void *)shared, sizeof(*shared));
	return shared->magic == N32H7_SHARED_MAGIC &&
	       shared->version == N32H7_SHARED_VERSION &&
	       shared->cm7_state == N32H7_CM7_STATE_READY;
}

/* CM4-only: clear the CM4 row (core 1) without touching reset_generation.
 * Called in CM4 soc_reset_hook before waiting for CM7 READY, and again after
 * READY is observed to clear stale rows from a previous CM4 boot.
 */
static inline void n32h7_shared_cm4_clear_self_rows(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	shared->cm4_state = N32H7_CM4_STATE_RESET;
	__asm__ volatile("dmb sy" ::: "memory");
	for (uint32_t i = 0U; i < N32H7_EXTI_OWNER_ROW_WORDS; i++) {
		shared->exti_owner[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_EXTI_CFG_ROW_WORDS; i++) {
		shared->exti_owner_cfg[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_VALID_ROW_WORDS; i++) {
		shared->exti_owner_valid[1][i] = 0U;
		shared->gpio_pin_owner_valid[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_GPIO_PIN_OWNER_ROW_WORDS; i++) {
		shared->gpio_pin_owner[1][i] = 0U;
	}
	for (uint32_t i = 0U; i < N32H7_LOCK_DIAG_ROW_WORDS; i++) {
		shared->lock_diag[1][i] = 0U;
	}
	n32h7_shared_flush((void *)shared, sizeof(*shared));
}

static inline void n32h7_shared_cm4_early_reset(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	if (shared->magic == N32H7_SHARED_MAGIC &&
	    shared->version == N32H7_SHARED_VERSION) {
		n32h7_shared_cm4_clear_self_rows();
	}
}

static inline uint32_t n32h7_shared_cm4_bump_boot_epoch(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	uint32_t epoch = shared->cm4_boot_epoch + 1U;

	shared->cm4_boot_epoch = epoch;
	__asm__ volatile("dmb sy" ::: "memory");
	n32h7_shared_flush((void *)&shared->cm4_boot_epoch,
			   sizeof(shared->cm4_boot_epoch));
	return epoch;
}

static inline uint32_t n32h7_shared_cm4_boot_epoch(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	return shared->cm4_boot_epoch;
}

static inline void n32h7_shared_cm4_prepare_session(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	if (shared->magic == N32H7_SHARED_MAGIC &&
	    shared->version == N32H7_SHARED_VERSION) {
		n32h7_shared_cm4_clear_self_rows();
		(void)n32h7_shared_cm4_bump_boot_epoch();
	}
}

static inline void n32h7_shared_mark_cm4_running(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	shared->magic = N32H7_SHARED_MAGIC;
	shared->version = N32H7_SHARED_VERSION;
	shared->cm4_state = N32H7_CM4_STATE_RUNNING;
	shared->cm4_heartbeat = 0U;
	n32h7_shared_flush((void *)shared, sizeof(*shared));
}

static inline void n32h7_shared_cm4_heartbeat(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	shared->cm4_heartbeat++;
	__asm__ volatile("dmb sy" ::: "memory");
	n32h7_shared_flush((void *)&shared->cm4_heartbeat,
			   sizeof(shared->cm4_heartbeat));
}

static inline void n32h7_shared_mark_cm4_error(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	/* Do not rewrite the header when the shared block is not already v3:
	 * a mismatched peer must park without masking the version mismatch.
	 */
	if (shared->magic != N32H7_SHARED_MAGIC ||
	    shared->version != N32H7_SHARED_VERSION) {
		return;
	}
	shared->cm4_state = N32H7_CM4_STATE_ERROR;
	n32h7_shared_flush((void *)shared, sizeof(*shared));
}

#endif
