/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */
/**
 * @file
 * @brief N32H78x DCMU single-global-lock backend (internal SoC API).
 *
 * @cond INTERNAL_HIDDEN
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_H_

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <n32h7_lock_pure.h>

struct n32h7_lock_token {
#if defined(CONFIG_N32H7_LOCK)
	uint32_t magic;
	uint8_t ctx;
	unsigned int irq_key;
	uint32_t seq;
#else
	uint8_t unused;
#endif
};

#if defined(CONFIG_N32H7_LOCK)

int  n32h7_lock_acquire(struct n32h7_lock_token *tok);
int  n32h7_lock_try_acquire(struct n32h7_lock_token *tok);
int  n32h7_lock_acquire_auto(struct n32h7_lock_token *tok);
void n32h7_lock_release(struct n32h7_lock_token *tok);
bool n32h7_lock_ready(void);
bool n32h7_lock_is_dual(void);

#if defined(CONFIG_N32H7_DCMU_LOCK_QUIESCE)
int n32h7_lock_quiesce(void);
#else
static inline int n32h7_lock_quiesce(void)
{
	return 0;
}
#endif

#if defined(CONFIG_N32H7_DCMU_LOCK)
void n32h7_lock_dcmu_set_mgr_suspended(bool suspended);
void n32h7_lock_dcmu_notify_peer_reset(void);
#else
static inline void n32h7_lock_dcmu_set_mgr_suspended(bool suspended)
{
	(void)suspended;
}
static inline void n32h7_lock_dcmu_notify_peer_reset(void) { }
#endif

#if defined(CONFIG_ZTEST)
void n32h7_lock_test_inject_rx(uint32_t msg);
void n32h7_lock_test_set_client_seq(uint32_t seq);
uint32_t n32h7_lock_test_get_mode(void);
bool n32h7_lock_test_client_session_ready(void);
#endif

#if defined(CONFIG_N32H7_DCMU_LOCK_DIAG)
struct n32h7_lock_stats {
	uint32_t acquire_ok, acquire_timeout, acquire_deadlk;
	uint32_t try_ok, try_busy, contended;
	uint32_t local_fallback;
	uint32_t req_tx, grant_tx, busy_tx, release_tx, reset_tx;
	uint32_t rx_req, rx_release, rx_release0, rx_grant, rx_busy, rx_bad;
	uint32_t duplicate_req, dup_grant, stale_grant, stale_release, pending_replaced;
	uint32_t tx_deferred, tx_canceled, txq_full, tx_tef_stuck;
	uint32_t teie_irq, polled_rx, irq_rx, boot_drain;
	uint32_t cm4_reset_clear, peer_reset_clear, session_revoked;
	uint32_t pm_quiesce_fail, tx_wait_timeout;
	uint32_t protocol_errors, late_msg, last_owner, last_seq;
	uint32_t current_mode;
};
void n32h7_lock_diag_get(struct n32h7_lock_stats *out);
int  n32h7_lock_diag_dump(char *buf, size_t len);
#endif

#else /* N32H76x single-core: compile-out, zero code, zero messages */

static inline int n32h7_lock_acquire(struct n32h7_lock_token *tok)
{
	(void)tok;
	return 0;
}
static inline int n32h7_lock_try_acquire(struct n32h7_lock_token *tok)
{
	(void)tok;
	return 0;
}
static inline int n32h7_lock_acquire_auto(struct n32h7_lock_token *tok)
{
	(void)tok;
	return 0;
}
static inline void n32h7_lock_release(struct n32h7_lock_token *tok)
{
	(void)tok;
}
static inline bool n32h7_lock_ready(void) { return true; }
static inline bool n32h7_lock_is_dual(void) { return false; }

#endif /* CONFIG_N32H7_LOCK */
/** @endcond */

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_H_ */
