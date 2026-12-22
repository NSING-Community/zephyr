/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 *
 * N32H78x single-global-logical-lock implementation over DCMU channel 3.
 * N32H76x never compiles this file (CONFIG_N32H7_LOCK is undefined there).
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include <soc.h>
#include <n32h7_hal.h>
#include <n32h7_lock.h>
#include <n32h7_lock_dcmu.h>
#include <n32h7_lock_pure.h>
#include <n32h7_shared.h>

#if defined(CONFIG_N32H7_LOCK)

#if !defined(CONFIG_N32H7_DCMU_LOCK)
/* Local irq_lock backend for CM7-only/START_M4=n N32H78x builds.  Zero
 * DCMU messages; CM4 is never released in this configuration.
 */
#define N32H7_LOCAL_LOCK_CTX 1U
static volatile bool local_lock_ready;
static bool local_lock_held;

static int n32h7_lock_local_init(void)
{
	local_lock_ready = true;
	local_lock_held = false;
	return 0;
}

SYS_INIT(n32h7_lock_local_init, PRE_KERNEL_1,
	 CONFIG_N32H7_DCMU_LOCK_INIT_PRIORITY);

bool n32h7_lock_ready(void)
{
	return local_lock_ready;
}

bool n32h7_lock_is_dual(void)
{
	return false;
}

int n32h7_lock_acquire(struct n32h7_lock_token *tok)
{
	unsigned int key;

	if (tok == NULL) {
		return -EINVAL;
	}
	if (!local_lock_ready) {
		return -ENODEV;
	}
	if (k_is_in_isr()) {
		return -EDEADLK;
	}
	key = irq_lock();
	if (local_lock_held) {
		irq_unlock(key);
		return -EDEADLK;
	}
	local_lock_held = true;
	tok->magic = N32H7_LOCK_TOKEN_MAGIC;
	tok->ctx = N32H7_LOCAL_LOCK_CTX;
	tok->irq_key = key;
	return 0;
}

int n32h7_lock_try_acquire(struct n32h7_lock_token *tok)
{
	unsigned int key;

	if (tok == NULL) {
		return -EINVAL;
	}
	if (!local_lock_ready) {
		return -ENODEV;
	}
	key = irq_lock();
	if (local_lock_held) {
		irq_unlock(key);
		return -EBUSY;
	}
	local_lock_held = true;
	tok->magic = N32H7_LOCK_TOKEN_MAGIC;
	tok->ctx = N32H7_LOCAL_LOCK_CTX;
	tok->irq_key = key;
	return 0;
}

int n32h7_lock_acquire_auto(struct n32h7_lock_token *tok)
{
	if (k_is_in_isr()) {
		return n32h7_lock_try_acquire(tok);
	}
	return n32h7_lock_acquire(tok);
}

void n32h7_lock_release(struct n32h7_lock_token *tok)
{
	if (tok == NULL || tok->magic != N32H7_LOCK_TOKEN_MAGIC ||
	    tok->ctx != N32H7_LOCAL_LOCK_CTX) {
		return;
	}
	local_lock_held = false;
	irq_unlock(tok->irq_key);
	tok->magic = 0U;
}

#if defined(CONFIG_ZTEST)
void n32h7_lock_test_inject_rx(uint32_t msg)
{
	ARG_UNUSED(msg);
}

void n32h7_lock_test_set_client_seq(uint32_t seq)
{
	ARG_UNUSED(seq);
}

uint32_t n32h7_lock_test_get_mode(void)
{
	return 0U;
}

bool n32h7_lock_test_client_session_ready(void)
{
	return false;
}
#endif

#else /* CONFIG_N32H7_DCMU_LOCK */

#define N32H7_LOCK_TEF_CLEAR_SPIN 64U
#define N32H7_LOCK_MAX_WAIT_LOOPS CONFIG_N32H7_DCMU_LOCK_ACQUIRE_POLL_LOOPS

#define N32H7_LOCK_OWNER_FREE 0U
#define N32H7_LOCK_OWNER_CM7  1U
#define N32H7_LOCK_OWNER_CM4  2U

enum n32h7_lock_mode {
	N32H7_LOCK_MODE_LOCAL = 0,
	N32H7_LOCK_MODE_MANAGER,
	N32H7_LOCK_MODE_CLIENT,
};

struct n32h7_lock_mgr {
	uint8_t owner;
	uint32_t owner_seq;
	uint32_t owner_token;
	uint32_t pending_seq;
	bool cm7_waiting;
	bool owner_is_thread;
	k_tid_t owner_tid;
	bool holds_mutex;
	k_tid_t mutex_holder;
	struct k_mutex cm7_mutex;
	struct k_sem cm7_release_sem;
	struct n32h7_lock_txq txq;
};

struct n32h7_lock_cli {
	bool owned;
	uint32_t owned_seq;
	k_tid_t owner_tid;
	bool waiting;
	bool local_claim;
	uint32_t wait_seq;
	uint32_t busy_seq;
	uint32_t abandoned_seq;
	k_tid_t waiting_tid;
	bool waiting_on_sem;
	bool holds_mutex;
	k_tid_t mutex_holder;
	struct k_sem reply_sem;
	struct k_mutex cm4_mutex;
	struct n32h7_lock_session session;
	uint32_t seq_counter;
	struct n32h7_lock_txq txq;
	uint32_t deferred_release[N32H7_LOCK_TXQ_DEPTH];
	uint8_t deferred_count;
};

static struct k_spinlock state_lock;
static struct n32h7_lock_mgr mgr;
static struct n32h7_lock_cli cli;
static volatile uint8_t lock_mode;
static volatile bool lock_initialized;
static bool local_held;
#if defined(CONFIG_N32H7_DCMU_LOCK)
static bool manager_suspended_shadow;
#endif

#if defined(CONFIG_N32H7_DCMU_LOCK_DIAG)
static struct n32h7_lock_stats diag;
#define DIAG_INC(field) (diag.field++)
#define DIAG_SET(field, val) (diag.field = (val))
static void diag_publish_shared(void)
{
#if IS_ENABLED(CONFIG_N32H7_DUALCORE)
	volatile struct n32h7_shared_ctrl *s = n32h7_shared_ctrl();
	uint32_t core = IS_ENABLED(CONFIG_SOC_N32H787_CM4) ? 1U : 0U;

	s->lock_diag[core][0] = diag.acquire_ok;
	s->lock_diag[core][1] = diag.acquire_timeout;
	s->lock_diag[core][2] = diag.protocol_errors;
	s->lock_diag[core][3] = ((diag.last_owner & 0xFFU) << 24) |
				(diag.last_seq & 0xFFFFFFU);
	n32h7_shared_flush((void *)&s->lock_diag[core][0],
			   sizeof(s->lock_diag[core]));
#endif
}
#else
#define DIAG_INC(field) do { } while (0)
#define DIAG_SET(field, val) do { } while (0)
#endif

static bool txq_push_locked(struct n32h7_lock_txq *q, uint32_t msg)
{
	if (!n32h7_lock_txq_push_pure(q, msg)) {
		DIAG_INC(txq_full);
		return false;
	}
	return true;
}

static void txq_remove_seq_locked(struct n32h7_lock_txq *q, uint32_t seq)
{
	uint8_t removed = n32h7_lock_txq_remove_seq_pure(q, seq);

	for (uint8_t i = 0U; i < removed; i++) {
		DIAG_INC(tx_canceled);
	}
}

static void txq_pop_locked(struct n32h7_lock_txq *q)
{
	n32h7_lock_txq_pop_pure(q);
}

static void txq_clear_locked(struct n32h7_lock_txq *q)
{
	n32h7_lock_txq_clear_pure(q);
}

#define lock_msg_pack n32h7_lock_msg_pack
#define lock_msg_type n32h7_lock_msg_type
#define lock_msg_lock n32h7_lock_msg_lock
#define lock_msg_seq n32h7_lock_msg_seq

static void ch3_pump_locked(struct n32h7_lock_txq *q);

static void cli_clear_wait_locked(void)
{
	cli.waiting = false;
	cli.wait_seq = 0U;
	cli.local_claim = false;
	cli.waiting_on_sem = false;
	cli.waiting_tid = NULL;
}

static void cli_queue_release_locked(uint32_t seq)
{
	if (seq == 0U || cli.session.revoked) {
		return;
	}
	if (!txq_push_locked(&cli.txq,
			     lock_msg_pack(N32H7_LOCK_MSG_REL, 0U, seq))) {
		if (cli.deferred_count < N32H7_LOCK_TXQ_DEPTH) {
			cli.deferred_release[cli.deferred_count++] = seq;
			DIAG_INC(tx_deferred);
		} else {
			DIAG_INC(protocol_errors);
		}
		return;
	}
	ch3_pump_locked(&cli.txq);
}

static void cli_flush_deferred_locked(void)
{
	while (cli.deferred_count > 0U &&
	       cli.txq.count < N32H7_LOCK_TXQ_DEPTH) {
		uint32_t seq = cli.deferred_release[0];
		uint8_t i;

		if (!txq_push_locked(&cli.txq,
				     lock_msg_pack(N32H7_LOCK_MSG_REL, 0U, seq))) {
			break;
		}
		for (i = 1U; i < cli.deferred_count; i++) {
			cli.deferred_release[i - 1U] = cli.deferred_release[i];
		}
		cli.deferred_count--;
		ch3_pump_locked(&cli.txq);
	}
}

static void mgr_service_pending_locked(void)
{
	if (mgr.owner == N32H7_LOCK_OWNER_FREE && mgr.pending_seq != 0U &&
	    !mgr.cm7_waiting) {
		uint32_t seq = mgr.pending_seq;

		if (txq_push_locked(&mgr.txq,
				    lock_msg_pack(N32H7_LOCK_MSG_GRANT, 0U, seq))) {
			mgr.owner = N32H7_LOCK_OWNER_CM4;
			mgr.owner_seq = seq;
			mgr.pending_seq = 0U;
		} else {
			DIAG_INC(tx_deferred);
		}
	}
	ch3_pump_locked(&mgr.txq);
}

static void cli_mutex_unlock(void)
{
	bool unlock = false;
	k_spinlock_key_t k = k_spin_lock(&state_lock);

	if (cli.holds_mutex) {
		cli.holds_mutex = false;
		cli.mutex_holder = NULL;
		unlock = true;
	}
	k_spin_unlock(&state_lock, k);
	if (unlock) {
		k_mutex_unlock(&cli.cm4_mutex);
	}
}


static void ch3_ctrl_set_teie3(bool on)
{
	unsigned int key = irq_lock();
	uint32_t ctrl = DCMU->CTRL;

	if (on) {
		ctrl |= DCMU_CTRL_TEIE3;
	} else {
		ctrl &= ~DCMU_CTRL_TEIE3;
	}
	DCMU->CTRL = ctrl;
	irq_unlock(key);
}

static void ch3_pump_locked(struct n32h7_lock_txq *q)
{
	uint32_t i;

	if (q->count == 0U) {
		ch3_ctrl_set_teie3(false);
		return;
	}
	while (q->count > 0U) {
		uint32_t m;

		if ((DCMU->STS & DCMU_STS_TEF3) == 0U) {
			break;
		}
		m = q->msg[q->head];
		__asm__ volatile("dmb sy" ::: "memory");
		DCMU->TXMSG[3] = m;
		__asm__ volatile("dmb sy" ::: "memory");
		for (i = 0U; i < N32H7_LOCK_TEF_CLEAR_SPIN; i++) {
			if ((DCMU->STS & DCMU_STS_TEF3) == 0U) {
				break;
			}
		}
		if ((DCMU->STS & DCMU_STS_TEF3) != 0U) {
			DIAG_INC(tx_tef_stuck);
			ch3_ctrl_set_teie3(false);
			return;
		}
		txq_pop_locked(q);
		if (lock_msg_type(m) == N32H7_LOCK_MSG_REQ) {
			DIAG_INC(req_tx);
		} else if (lock_msg_type(m) == N32H7_LOCK_MSG_GRANT) {
			DIAG_INC(grant_tx);
		} else if (lock_msg_type(m) == N32H7_LOCK_MSG_BUSY) {
			DIAG_INC(busy_tx);
		} else if (lock_msg_type(m) == N32H7_LOCK_MSG_REL) {
			if (lock_msg_seq(m) == 0U) {
				DIAG_INC(reset_tx);
			} else {
				DIAG_INC(release_tx);
			}
		}
		break; /* single hardware slot; rest waits for TEIE3 */
	}
	if (q->count > 0U && (DCMU->STS & DCMU_STS_TEF3) == 0U) {
		ch3_ctrl_set_teie3(true);
	} else {
		ch3_ctrl_set_teie3(false);
	}
}

static void cli_session_lost_locked(void)
{
	cli.owned = false;
	cli.owned_seq = 0U;
	cli.owner_tid = NULL;
	cli.waiting = false;
	cli.wait_seq = 0U;
	cli.local_claim = false;
	n32h7_lock_session_lost_pure(&cli.session);
	cli.deferred_count = 0U;
	{
		bool wake = cli.waiting_on_sem;

		cli.waiting_on_sem = false;
		cli.waiting_tid = NULL;
		txq_clear_locked(&cli.txq);
		if (wake) {
			k_sem_give(&cli.reply_sem);
		}
	}
}

static bool cli_shared_ready_locked(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	return shared->magic == N32H7_SHARED_MAGIC &&
	       shared->version == N32H7_SHARED_VERSION &&
	       shared->cm7_state == N32H7_CM7_STATE_READY;
}

static void cli_start_handshake_locked(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	ch3_ctrl_set_teie3(false);
	while ((DCMU->STS & DCMU_STS_RFF3) != 0U) {
		(void)DCMU->RCVMSG[3];
		DIAG_INC(boot_drain);
	}
	__asm__ volatile("dmb sy" ::: "memory");
	txq_clear_locked(&cli.txq);
	cli.deferred_count = 0U;
	txq_push_locked(&cli.txq,
			lock_msg_pack(N32H7_LOCK_MSG_REL, 0U, 0U));
	n32h7_lock_session_start_handshake_pure(&cli.session,
						shared->reset_generation);
	if ((DCMU->STS & DCMU_STS_TEF3) != 0U) {
		ch3_pump_locked(&cli.txq);
		if ((DCMU->STS & DCMU_STS_TEF3) == 0U) {
			n32h7_lock_session_mark_sent_pure(&cli.session);
		}
	}
}

/* Validate the shared control block before every client protocol operation.
 * A generation change or lost CM7 READY revokes the old session; a later
 * acquire restarts the RELEASE(0) handshake when CM7 is ready again.
 */
static void cli_handshake_progress_locked(void);

static int cli_check_session_locked(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();
	bool active = cli.owned || cli.waiting || cli.local_claim;
	uint8_t check = n32h7_lock_session_check_pure(
		&cli.session, cli_shared_ready_locked(),
		shared->reset_generation,
		shared->lock_mgr_suspended != 0U, active);

	if (check == N32H7_LOCK_SESSION_CHECK_NOT_READY) {
		return -ENODEV;
	}
	if (check == N32H7_LOCK_SESSION_CHECK_NOT_READY_ACTIVE) {
		DIAG_INC(session_revoked);
		return -ENODEV;
	}
	if (check == N32H7_LOCK_SESSION_CHECK_GEN_CHANGED) {
		DIAG_INC(session_revoked);
		cli_start_handshake_locked();
		return -EIO;
	}
	if (check == N32H7_LOCK_SESSION_CHECK_SUSPENDED) {
		return -ENODEV;
	}
	if (cli.session.revoked) {
		if (cli.session.handshake == N32H7_LOCK_HS_NONE) {
			cli_start_handshake_locked();
		}
		cli_handshake_progress_locked();
		if (cli.session.handshake != N32H7_LOCK_HS_DONE) {
			return -EIO;
		}
		cli.session.revoked = false;
	}
	return 0;
}

static uint32_t cli_next_seq_locked(void)
{
	uint32_t s = n32h7_lock_next_seq_pure(cli.seq_counter, cli.owned_seq,
					      cli.wait_seq, cli.abandoned_seq);

	cli.seq_counter = s;
	return s;
}

static void cli_handshake_progress_locked(void)
{
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	cli_flush_deferred_locked();
	if (cli.session.handshake == N32H7_LOCK_HS_SENT &&
	    (DCMU->STS & DCMU_STS_TEF3) != 0U) {
		uint8_t evt;

		/* manager consumed RELEASE(0); discard stale replies */
		while ((DCMU->STS & DCMU_STS_RFF3) != 0U) {
			(void)DCMU->RCVMSG[3];
			DIAG_INC(boot_drain);
		}
		__asm__ volatile("dmb sy" ::: "memory");
		evt = n32h7_lock_session_progress_pure(
			&cli.session, cli_shared_ready_locked(),
			shared->reset_generation, true);
		if (evt == N32H7_LOCK_SESSION_EVT_LOST) {
			DIAG_INC(session_revoked);
			return;
		}
		if (evt == N32H7_LOCK_SESSION_EVT_GEN_CHANGED) {
			DIAG_INC(session_revoked);
			cli_start_handshake_locked();
			return;
		}
	}
	if (cli.session.handshake == N32H7_LOCK_HS_QUEUED && cli.txq.count != 0U) {
		ch3_pump_locked(&cli.txq);
		if ((DCMU->STS & DCMU_STS_TEF3) == 0U) {
			n32h7_lock_session_mark_sent_pure(&cli.session);
		}
	} else if (cli.session.handshake == N32H7_LOCK_HS_DONE) {
		/* Advance queued release/cancel messages on every entry even if
		 * the DCMU ISR is masked (PRE_KERNEL / polled mode).
		 */
		ch3_pump_locked(&cli.txq);
	}
}

static void cli_rx_locked(uint32_t m)
{
	uint32_t type = lock_msg_type(m);
	uint32_t lock_id = lock_msg_lock(m);
	uint32_t seq = lock_msg_seq(m);

	if (lock_id != 0U) {
		DIAG_INC(rx_bad);
		DIAG_INC(protocol_errors);
		return;
	}
	if (type == N32H7_LOCK_MSG_GRANT) {
		DIAG_INC(rx_grant);
		if (seq == 0U) {
			DIAG_INC(rx_bad);
			return;
		}
		if (cli.waiting && seq == cli.wait_seq) {
			cli.owned = true;
			cli.owned_seq = seq;
			cli.owner_tid = cli.waiting_tid;
			cli.waiting = false;
			cli.local_claim = true;
			cli.wait_seq = 0U;
			if (cli.waiting_on_sem) {
				cli.waiting_on_sem = false;
				k_sem_give(&cli.reply_sem);
			}
		} else if (cli.owned && seq == cli.owned_seq) {
			DIAG_INC(dup_grant);
		} else {
			DIAG_INC(stale_grant);
			DIAG_INC(late_msg);
			cli.abandoned_seq = seq;
			cli_queue_release_locked(seq);
		}
	} else if (type == N32H7_LOCK_MSG_BUSY) {
		DIAG_INC(rx_busy);
		if (cli.waiting && seq == cli.wait_seq) {
			cli.busy_seq = seq;
			if (cli.waiting_on_sem) {
				cli.waiting_on_sem = false;
				k_sem_give(&cli.reply_sem);
			}
		}
	} else if (type == N32H7_LOCK_MSG_REL && seq == 0U) {
		DIAG_INC(rx_release0);
		cli_session_lost_locked();
		DIAG_INC(session_revoked);
	} else {
		DIAG_INC(rx_bad);
	}
}

static void mgr_rx_locked(uint32_t m)
{
	uint32_t type = lock_msg_type(m);
	uint32_t lock_id = lock_msg_lock(m);
	uint32_t seq = lock_msg_seq(m);

	if (lock_id != 0U) {
		DIAG_INC(rx_bad);
		DIAG_INC(protocol_errors);
		return;
	}
	if (type == N32H7_LOCK_MSG_REQ) {
		DIAG_INC(rx_req);
		if (seq == 0U) {
			DIAG_INC(rx_bad);
			return;
		}
		if (mgr.owner == N32H7_LOCK_OWNER_CM4) {
			if (seq == mgr.owner_seq) {
				DIAG_INC(duplicate_req);
				return;
			}
			if (!txq_push_locked(&mgr.txq,
					lock_msg_pack(N32H7_LOCK_MSG_BUSY, 0U, seq))) {
				DIAG_INC(protocol_errors);
			}
			ch3_pump_locked(&mgr.txq);
		} else if (mgr.owner == N32H7_LOCK_OWNER_CM7) {
			if (mgr.pending_seq != 0U && mgr.pending_seq != seq) {
				DIAG_INC(pending_replaced);
			}
			mgr.pending_seq = seq;
		} else if (mgr.cm7_waiting) {
			mgr.pending_seq = seq;
		} else {
			mgr.pending_seq = seq;
			mgr_service_pending_locked();
		}
	} else if (type == N32H7_LOCK_MSG_REL) {
		DIAG_INC(rx_release);
		if (seq == 0U) {
			DIAG_INC(rx_release0);
			if (mgr.owner == N32H7_LOCK_OWNER_CM4) {
				mgr.owner = N32H7_LOCK_OWNER_FREE;
				mgr.owner_seq = 0U;
			}
			mgr.pending_seq = 0U;
			txq_clear_locked(&mgr.txq);
			n32h7_shared_clear_peer_owners(1U);
			ch3_pump_locked(&mgr.txq);
			DIAG_INC(cm4_reset_clear);
			if (mgr.cm7_waiting) {
				k_sem_give(&mgr.cm7_release_sem);
			}
		} else {
			txq_remove_seq_locked(&mgr.txq, seq);
			if (mgr.owner == N32H7_LOCK_OWNER_CM4 &&
			    seq == mgr.owner_seq) {
				mgr.owner = N32H7_LOCK_OWNER_FREE;
				mgr.owner_seq = 0U;
				if (mgr.cm7_waiting) {
					k_sem_give(&mgr.cm7_release_sem);
				} else {
					mgr_service_pending_locked();
				}
			} else if (seq == mgr.pending_seq) {
				mgr.pending_seq = 0U;
				mgr_service_pending_locked();
			} else {
				DIAG_INC(stale_release);
			}
		}
	} else {
		DIAG_INC(rx_bad);
	}
}

void n32h7_lock_dcmu_rx_isr(uint32_t msg)
{
	k_spinlock_key_t k = k_spin_lock(&state_lock);

	DIAG_INC(irq_rx);
	if (lock_mode == N32H7_LOCK_MODE_MANAGER) {
		mgr_rx_locked(msg);
	} else if (lock_mode == N32H7_LOCK_MODE_CLIENT) {
		cli_rx_locked(msg);
	}
	k_spin_unlock(&state_lock, k);
}

void n32h7_lock_dcmu_tx_isr(void)
{
	k_spinlock_key_t k = k_spin_lock(&state_lock);

	DIAG_INC(teie_irq);
	if (lock_mode == N32H7_LOCK_MODE_MANAGER) {
		ch3_pump_locked(&mgr.txq);
		mgr_service_pending_locked();
	} else if (lock_mode == N32H7_LOCK_MODE_CLIENT) {
		cli_handshake_progress_locked();
		ch3_pump_locked(&cli.txq);
	}
	k_spin_unlock(&state_lock, k);
}

static int lock_init(void)
{
	lock_mode = N32H7_LOCK_MODE_LOCAL;
	local_held = false;
	lock_initialized = true;
	k_mutex_init(&mgr.cm7_mutex);
	k_sem_init(&mgr.cm7_release_sem, 0, 1);
	k_mutex_init(&cli.cm4_mutex);
	k_sem_init(&cli.reply_sem, 0, 1);
	txq_clear_locked(&mgr.txq);
	txq_clear_locked(&cli.txq);
#if defined(CORE_CM4)
	/* CM4 is always a CLIENT companion; never downgrade to LOCAL. */
	{
		volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

		lock_mode = N32H7_LOCK_MODE_CLIENT;
		n32h7_lock_session_init_pure(&cli.session,
					     shared->reset_generation);
		cli.deferred_count = 0U;
		cli.seq_counter = (shared->cm4_boot_epoch * 0x9E3779B1U) & 0xFFFFFFU;
		if (cli.seq_counter == 0U) {
			cli.seq_counter = 1U;
		}
		if (cli_shared_ready_locked()) {
			cli_start_handshake_locked();
		} else {
			n32h7_lock_session_lost_pure(&cli.session);
		}
	}
#endif
	return 0;
}

SYS_INIT(lock_init, PRE_KERNEL_1, CONFIG_N32H7_DCMU_LOCK_INIT_PRIORITY);

bool n32h7_lock_ready(void)
{
	return lock_initialized;
}

bool n32h7_lock_is_dual(void)
{
	return lock_mode == N32H7_LOCK_MODE_MANAGER ||
	       lock_mode == N32H7_LOCK_MODE_CLIENT;
}

static int manager_acquire_sleep(k_tid_t tid, struct n32h7_lock_token *tok)
{
	int64_t deadline = k_uptime_get() + CONFIG_N32H7_DCMU_LOCK_TIMEOUT_MS;

	for (;;) {
		k_spinlock_key_t k;
		int64_t remaining;
		int wret;

		k = k_spin_lock(&state_lock);
		if (mgr.owner == N32H7_LOCK_OWNER_FREE &&
		    mgr.pending_seq != 0U && !mgr.cm7_waiting) {
			mgr_service_pending_locked();
		}
		if (mgr.owner == N32H7_LOCK_OWNER_FREE &&
		    (mgr.pending_seq == 0U || mgr.cm7_waiting)) {
			mgr.owner = N32H7_LOCK_OWNER_CM7;
			mgr.owner_seq = 0U;
			mgr.owner_token++;
			if (mgr.owner_token == 0U) {
				mgr.owner_token = 1U;
			}
			mgr.owner_tid = tid;
			mgr.owner_is_thread = true;
			mgr.cm7_waiting = false;
			k_spin_unlock(&state_lock, k);
			tok->magic = N32H7_LOCK_TOKEN_MAGIC;
			tok->ctx = N32H7_LOCK_CTX_MANAGER;
			tok->seq = mgr.owner_token;
			DIAG_INC(acquire_ok);
			DIAG_SET(last_owner, 1U);
			DIAG_SET(last_seq, tok->seq);
			return 0;
		}
		mgr.cm7_waiting = true;
		k_spin_unlock(&state_lock, k);
		DIAG_INC(contended);
		remaining = deadline - k_uptime_get();
		wret = (remaining > 0) ?
			k_sem_take(&mgr.cm7_release_sem, K_MSEC(remaining)) :
			-EAGAIN;
		if (wret != 0) {
			k = k_spin_lock(&state_lock);
			mgr.cm7_waiting = false;
			mgr_service_pending_locked();
			mgr.holds_mutex = false;
			mgr.mutex_holder = NULL;
			k_spin_unlock(&state_lock, k);
			k_mutex_unlock(&mgr.cm7_mutex);
			DIAG_INC(acquire_timeout);
			DIAG_INC(tx_wait_timeout);
			return -ETIMEDOUT;
		}
	}
}

int n32h7_lock_acquire(struct n32h7_lock_token *tok)
{
	unsigned int irq;
	k_spinlock_key_t k;

	if (tok == NULL) {
		return -EINVAL;
	}
	if (!lock_initialized) {
		return -ENODEV;
	}
	if (k_is_in_isr()) {
		DIAG_INC(acquire_deadlk);
		return -EDEADLK;
	}
	if (lock_mode == N32H7_LOCK_MODE_LOCAL) {
		irq = irq_lock();
		if (local_held) {
			irq_unlock(irq);
			DIAG_INC(acquire_deadlk);
			return -EDEADLK;
		}
		local_held = true;
		tok->magic = N32H7_LOCK_TOKEN_MAGIC;
		tok->ctx = N32H7_LOCK_CTX_LOCAL;
		tok->irq_key = irq;
		DIAG_INC(local_fallback);
		return 0;
	}

	if (lock_mode == N32H7_LOCK_MODE_MANAGER) {
		bool can_sleep = !k_is_pre_kernel() && arch_cpu_irqs_are_enabled() &&
				 k_can_yield() && IS_ENABLED(CONFIG_MULTITHREADING);

		if (!can_sleep) {
			uint32_t loops = N32H7_LOCK_MAX_WAIT_LOOPS;

			for (;;) {
				k = k_spin_lock(&state_lock);
				if (mgr.owner == N32H7_LOCK_OWNER_FREE &&
				    mgr.pending_seq != 0U) {
					mgr_service_pending_locked();
				}
				if (mgr.owner == N32H7_LOCK_OWNER_FREE) {
					mgr.owner = N32H7_LOCK_OWNER_CM7;
					mgr.owner_seq = 0U;
					mgr.owner_token++;
					if (mgr.owner_token == 0U) {
						mgr.owner_token = 1U;
					}
					mgr.owner_tid = NULL;
					mgr.owner_is_thread = false;
					mgr.cm7_waiting = false;
					k_spin_unlock(&state_lock, k);
					tok->magic = N32H7_LOCK_TOKEN_MAGIC;
					tok->ctx = N32H7_LOCK_CTX_MANAGER_TRY;
					tok->seq = mgr.owner_token;
					DIAG_INC(acquire_ok);
					DIAG_SET(last_owner, 1U);
					DIAG_SET(last_seq, tok->seq);
					return 0;
				}
				if (mgr.owner == N32H7_LOCK_OWNER_CM7 &&
				    !mgr.owner_is_thread) {
					k_spin_unlock(&state_lock, k);
					DIAG_INC(acquire_deadlk);
					return -EDEADLK;
				}
				if ((DCMU->STS & DCMU_STS_RFF3) != 0U) {
					uint32_t m = DCMU->RCVMSG[3];

					__asm__ volatile("dmb sy" ::: "memory");
					DIAG_INC(polled_rx);
					mgr_rx_locked(m);
				}
				mgr_service_pending_locked();
				k_spin_unlock(&state_lock, k);
				if (--loops == 0U) {
					DIAG_INC(acquire_timeout);
					DIAG_INC(tx_wait_timeout);
					return -ETIMEDOUT;
				}
			}
		}
		{
			k_tid_t tid = k_current_get();
			int mret;

			k = k_spin_lock(&state_lock);
			if (mgr.owner == N32H7_LOCK_OWNER_CM7 &&
			    mgr.owner_tid == tid) {
				k_spin_unlock(&state_lock, k);
				DIAG_INC(acquire_deadlk);
				return -EDEADLK;
			}
			k_spin_unlock(&state_lock, k);
			mret = k_mutex_lock(&mgr.cm7_mutex,
					    K_MSEC(CONFIG_N32H7_DCMU_LOCK_TIMEOUT_MS));
			if (mret != 0) {
				DIAG_INC(acquire_timeout);
				return -ETIMEDOUT;
			}
			k = k_spin_lock(&state_lock);
			mgr.holds_mutex = true;
			mgr.mutex_holder = tid;
			k_spin_unlock(&state_lock, k);
			return manager_acquire_sleep(tid, tok);
		}
	}

	/* CLIENT */
	{
		bool can_sleep = !k_is_pre_kernel() && arch_cpu_irqs_are_enabled() &&
				 k_can_yield() && !k_is_in_isr() &&
				 IS_ENABLED(CONFIG_MULTITHREADING);
		uint32_t loops = N32H7_LOCK_MAX_WAIT_LOOPS;
		int64_t deadline = 0;
		uint32_t seq = 0U;

		k = k_spin_lock(&state_lock);
		if (cli.owned && cli.owner_tid != NULL &&
		    cli.owner_tid == k_current_get()) {
			k_spin_unlock(&state_lock, k);
			DIAG_INC(acquire_deadlk);
			return -EDEADLK;
		}
		k_spin_unlock(&state_lock, k);
		if (can_sleep) {
			deadline = k_uptime_get() +
				   CONFIG_N32H7_DCMU_LOCK_TIMEOUT_MS;
			if (k_mutex_lock(&cli.cm4_mutex,
					 K_MSEC(CONFIG_N32H7_DCMU_LOCK_TIMEOUT_MS)) != 0) {
				DIAG_INC(acquire_timeout);
				return -ETIMEDOUT;
			}
			k = k_spin_lock(&state_lock);
			cli.holds_mutex = true;
			cli.mutex_holder = k_current_get();
			k_spin_unlock(&state_lock, k);
		}
		for (;;) {
			int sret;

			k = k_spin_lock(&state_lock);
			sret = cli_check_session_locked();
			if (sret < 0) {
				k_spin_unlock(&state_lock, k);
				if (can_sleep) {
					cli_mutex_unlock();
				}
				return sret;
			}
			cli_handshake_progress_locked();
			if (cli.session.handshake != N32H7_LOCK_HS_DONE) {
				if ((DCMU->STS & DCMU_STS_RFF3) != 0U) {
					uint32_t m = DCMU->RCVMSG[3];

					__asm__ volatile("dmb sy" ::: "memory");
					DIAG_INC(polled_rx);
					cli_rx_locked(m);
				}
				k_spin_unlock(&state_lock, k);
				DIAG_INC(contended);
				if (!can_sleep) {
					if (--loops == 0U) {
						DIAG_INC(acquire_timeout);
						DIAG_INC(tx_wait_timeout);
						return -ETIMEDOUT;
					}
					continue;
				}
				if (k_uptime_get() >= deadline) {
					cli_mutex_unlock();
					DIAG_INC(acquire_timeout);
					DIAG_INC(tx_wait_timeout);
					return -ETIMEDOUT;
				}
				(void)k_sem_take(&cli.reply_sem, K_MSEC(1));
				continue;
			}
			if (cli.owned || cli.waiting || cli.local_claim ||
			    cli.txq.count != 0U ||
			    (DCMU->STS & DCMU_STS_TEF3) == 0U) {
				k_spin_unlock(&state_lock, k);
				DIAG_INC(contended);
				if (!can_sleep) {
					if (--loops == 0U) {
						DIAG_INC(acquire_timeout);
						DIAG_INC(tx_wait_timeout);
						return -ETIMEDOUT;
					}
					continue;
				}
				if (k_uptime_get() >= deadline) {
					cli_mutex_unlock();
					DIAG_INC(acquire_timeout);
					DIAG_INC(tx_wait_timeout);
					return -ETIMEDOUT;
				}
				(void)k_sem_take(&cli.reply_sem, K_MSEC(1));
				continue;
			}
			seq = cli_next_seq_locked();
			cli.waiting = true;
			cli.wait_seq = seq;
			cli.local_claim = true;
			cli.waiting_tid = can_sleep ? k_current_get() : NULL;
			cli.waiting_on_sem = can_sleep;
			if (!txq_push_locked(&cli.txq,
					lock_msg_pack(N32H7_LOCK_MSG_REQ, 0U, seq))) {
				cli_clear_wait_locked();
				k_spin_unlock(&state_lock, k);
				if (can_sleep) {
					cli_mutex_unlock();
				}
				return -EBUSY;
			}
			ch3_pump_locked(&cli.txq);
			k_spin_unlock(&state_lock, k);
			break;
		}
		for (;;) {
			int sret;
			bool timed_out = false;

			k = k_spin_lock(&state_lock);
			sret = cli_check_session_locked();
			if (sret < 0) {
				if (sret == -ENODEV && !cli.session.revoked &&
				    (cli.waiting || cli.local_claim)) {
					cli_clear_wait_locked();
					cli.abandoned_seq = seq;
					cli_queue_release_locked(seq);
				}
				k_spin_unlock(&state_lock, k);
				if (can_sleep) {
					cli_mutex_unlock();
				}
				return sret;
			}
			if (cli.owned && cli.owned_seq == seq) {
				k_spin_unlock(&state_lock, k);
				tok->magic = N32H7_LOCK_TOKEN_MAGIC;
				tok->ctx = can_sleep ? N32H7_LOCK_CTX_CLIENT :
						       N32H7_LOCK_CTX_CLIENT_POLL;
				tok->seq = seq;
				DIAG_INC(acquire_ok);
				DIAG_SET(last_owner, 2U);
				DIAG_SET(last_seq, seq);
				return 0;
			}
			if (cli.busy_seq == seq) {
				cli.busy_seq = 0U;
				seq = cli_next_seq_locked();
				cli.wait_seq = seq;
				cli.waiting_on_sem = can_sleep;
				cli.waiting_tid = can_sleep ? k_current_get() : NULL;
				if (!txq_push_locked(&cli.txq,
					lock_msg_pack(N32H7_LOCK_MSG_REQ, 0U, seq))) {
					cli_clear_wait_locked();
					k_spin_unlock(&state_lock, k);
					if (can_sleep) {
						cli_mutex_unlock();
					}
					return -EBUSY;
				}
				ch3_pump_locked(&cli.txq);
			}
			if ((DCMU->STS & DCMU_STS_RFF3) != 0U) {
				uint32_t m = DCMU->RCVMSG[3];

				__asm__ volatile("dmb sy" ::: "memory");
				DIAG_INC(polled_rx);
				cli_rx_locked(m);
			}
			cli_handshake_progress_locked();
			k_spin_unlock(&state_lock, k);
			if (!can_sleep) {
				if (--loops == 0U) {
					timed_out = true;
				}
			} else if (k_uptime_get() >= deadline) {
				timed_out = true;
			}
			if (timed_out) {
				k = k_spin_lock(&state_lock);
				if (cli.session.revoked) {
					cli_clear_wait_locked();
					k_spin_unlock(&state_lock, k);
					if (can_sleep) {
						cli_mutex_unlock();
					}
					return -EIO;
				}
				if (cli.owned && cli.owned_seq == seq) {
					k_spin_unlock(&state_lock, k);
					tok->magic = N32H7_LOCK_TOKEN_MAGIC;
					tok->ctx = can_sleep ? N32H7_LOCK_CTX_CLIENT :
							       N32H7_LOCK_CTX_CLIENT_POLL;
					tok->seq = seq;
					DIAG_INC(acquire_ok);
					DIAG_SET(last_owner, 2U);
					DIAG_SET(last_seq, seq);
					return 0;
				}
				cli_clear_wait_locked();
				if (cli.busy_seq == seq) {
					cli.busy_seq = 0U;
				} else {
					cli.abandoned_seq = seq;
					cli_queue_release_locked(seq);
				}
				k_spin_unlock(&state_lock, k);
				if (can_sleep) {
					cli_mutex_unlock();
				}
				DIAG_INC(acquire_timeout);
				DIAG_INC(tx_wait_timeout);
				return -ETIMEDOUT;
			}
			DIAG_INC(contended);
			if (can_sleep) {
				(void)k_sem_take(&cli.reply_sem, K_MSEC(1));
			}
		}
	}
}
int n32h7_lock_try_acquire(struct n32h7_lock_token *tok)
{
	k_spinlock_key_t k;

	if (tok == NULL) {
		return -EINVAL;
	}
	if (!lock_initialized) {
		return -ENODEV;
	}
	if (lock_mode == N32H7_LOCK_MODE_LOCAL) {
		unsigned int irq = irq_lock();

		if (local_held) {
			irq_unlock(irq);
			DIAG_INC(try_busy);
			return -EBUSY;
		}
		local_held = true;
		tok->magic = N32H7_LOCK_TOKEN_MAGIC;
		tok->ctx = N32H7_LOCK_CTX_LOCAL;
		tok->irq_key = irq;
		DIAG_INC(try_ok);
		return 0;
	}
	k = k_spin_lock(&state_lock);
	if (lock_mode == N32H7_LOCK_MODE_MANAGER) {
		if (mgr.owner == N32H7_LOCK_OWNER_FREE &&
		    (mgr.pending_seq == 0U || mgr.cm7_waiting)) {
			mgr.owner = N32H7_LOCK_OWNER_CM7;
			mgr.owner_seq = 0U;
			mgr.owner_token++;
			if (mgr.owner_token == 0U) {
				mgr.owner_token = 1U;
			}
			mgr.owner_tid = (!k_is_in_isr() && !k_is_pre_kernel()) ?
					k_current_get() : NULL;
			mgr.owner_is_thread = false;
			k_spin_unlock(&state_lock, k);
			tok->magic = N32H7_LOCK_TOKEN_MAGIC;
			tok->ctx = N32H7_LOCK_CTX_MANAGER_TRY;
			tok->seq = mgr.owner_token;
			DIAG_INC(try_ok);
			DIAG_SET(last_owner, 1U);
			DIAG_SET(last_seq, tok->seq);
			return 0;
		}
		if (mgr.owner == N32H7_LOCK_OWNER_FREE &&
		    mgr.pending_seq != 0U) {
			/* Serve pending CM4 first (fairness); this try fails. */
			mgr_service_pending_locked();
		}
		k_spin_unlock(&state_lock, k);
		DIAG_INC(try_busy);
		return -EBUSY;
	}
	/* CLIENT try: bounded direct RFF3 poll while holding state_lock. */
	{
		int sret = cli_check_session_locked();

		if (sret < 0) {
			k_spin_unlock(&state_lock, k);
			return sret;
		}
	}
	cli_handshake_progress_locked();
	if (!cli.session.ready || cli.session.handshake != N32H7_LOCK_HS_DONE ||
	    cli.owned || cli.local_claim || cli.waiting ||
	    cli.txq.count != 0U || (DCMU->STS & DCMU_STS_TEF3) == 0U) {
		k_spin_unlock(&state_lock, k);
		DIAG_INC(try_busy);
		return -EBUSY;
	}
	{
		uint32_t seq = cli_next_seq_locked();
		uint32_t loops = CONFIG_N32H7_DCMU_LOCK_TRY_POLL_LOOPS;
		int ret = -EBUSY;

		cli.waiting = true;
		cli.wait_seq = seq;
		cli.local_claim = true;
		cli.waiting_tid = (!k_is_in_isr() && !k_is_pre_kernel()) ?
				  k_current_get() : NULL;
		cli.waiting_on_sem = false;
		if (!txq_push_locked(&cli.txq,
				lock_msg_pack(N32H7_LOCK_MSG_REQ, 0U, seq))) {
			cli_clear_wait_locked();
			k_spin_unlock(&state_lock, k);
			DIAG_INC(try_busy);
			return -EBUSY;
		}
		ch3_pump_locked(&cli.txq);
		while (loops-- > 0U) {
			if ((DCMU->STS & DCMU_STS_RFF3) != 0U) {
				uint32_t m = DCMU->RCVMSG[3];

				__asm__ volatile("dmb sy" ::: "memory");
				DIAG_INC(polled_rx);
				cli_rx_locked(m);
				if (cli.session.revoked) {
					ret = -EIO;
					break;
				}
				if (cli.owned && cli.owned_seq == seq) {
					tok->magic = N32H7_LOCK_TOKEN_MAGIC;
					tok->ctx = N32H7_LOCK_CTX_CLIENT_TRY;
					tok->seq = seq;
					DIAG_INC(try_ok);
					DIAG_SET(last_owner, 2U);
					DIAG_SET(last_seq, seq);
					ret = 0;
					break;
				}
				if (cli.busy_seq == seq) {
					break;
				}
			}
			if (cli.session.revoked) {
				ret = -EIO;
				break;
			}
			ch3_pump_locked(&cli.txq);
		}
		if (ret != 0) {
			if (cli.session.revoked) {
				cli_clear_wait_locked();
				ret = -EIO;
			} else if (cli.owned && cli.owned_seq == seq) {
				tok->magic = N32H7_LOCK_TOKEN_MAGIC;
				tok->ctx = N32H7_LOCK_CTX_CLIENT_TRY;
				tok->seq = seq;
				DIAG_INC(try_ok);
				DIAG_SET(last_owner, 2U);
				DIAG_SET(last_seq, seq);
				ret = 0;
			} else {
				bool busy = (cli.busy_seq == seq);

				cli_clear_wait_locked();
				if (busy) {
					cli.busy_seq = 0U;
				} else {
					cli.abandoned_seq = seq;
					cli_queue_release_locked(seq);
				}
				DIAG_INC(try_busy);
			}
		}
		k_spin_unlock(&state_lock, k);
		return ret;
	}
}
int n32h7_lock_acquire_auto(struct n32h7_lock_token *tok)
{
	if (k_is_in_isr()) {
		return n32h7_lock_try_acquire(tok);
	}
	return n32h7_lock_acquire(tok);
}

void n32h7_lock_release(struct n32h7_lock_token *tok)
{
	k_spinlock_key_t k;

	if (tok == NULL) {
		return;
	}
	if (!n32h7_lock_token_valid_pure(tok->magic, tok->ctx)) {
		DIAG_INC(protocol_errors);
		return;
	}
	if (tok->ctx == N32H7_LOCK_CTX_LOCAL) {
		local_held = false;
		irq_unlock(tok->irq_key);
		tok->magic = 0U;
		return;
	}
	if (n32h7_lock_token_is_manager_pure(tok->ctx)) {
		bool thread_token = (tok->ctx == N32H7_LOCK_CTX_MANAGER);
		bool unlock_mutex = false;

		k = k_spin_lock(&state_lock);
		if (lock_mode == N32H7_LOCK_MODE_MANAGER &&
		    mgr.owner == N32H7_LOCK_OWNER_CM7 &&
		    mgr.owner_token == tok->seq &&
		    (!thread_token || mgr.owner_tid == k_current_get())) {
			mgr.owner = N32H7_LOCK_OWNER_FREE;
			mgr.owner_seq = 0U;
			mgr.owner_tid = NULL;
			mgr.owner_is_thread = false;
			if (mgr.cm7_waiting) {
				k_sem_give(&mgr.cm7_release_sem);
			} else {
				mgr_service_pending_locked();
			}
		} else {
			DIAG_INC(protocol_errors);
		}
		if (thread_token && mgr.holds_mutex &&
		    mgr.mutex_holder == k_current_get()) {
			mgr.holds_mutex = false;
			mgr.mutex_holder = NULL;
			unlock_mutex = true;
		}
		k_spin_unlock(&state_lock, k);
		if (unlock_mutex) {
			k_mutex_unlock(&mgr.cm7_mutex);
		}
		tok->magic = 0U;
		return;
	}
	if (n32h7_lock_token_is_client_pure(tok->ctx)) {
		bool thread_token = (tok->ctx == N32H7_LOCK_CTX_CLIENT);
		bool unlock_mutex = false;

		k = k_spin_lock(&state_lock);
		if (lock_mode == N32H7_LOCK_MODE_CLIENT) {
			(void)cli_check_session_locked();
		}
		if (lock_mode == N32H7_LOCK_MODE_CLIENT && cli.owned &&
		    tok->seq == cli.owned_seq &&
		    (!thread_token || cli.owner_tid == k_current_get())) {
			uint32_t seq = cli.owned_seq;

			cli.owned = false;
			cli.owned_seq = 0U;
			cli.owner_tid = NULL;
			cli.local_claim = false;
			if (!cli.session.revoked) {
				cli_queue_release_locked(seq);
			}
		} else if (cli.owned) {
			DIAG_INC(protocol_errors);
		}
		if (thread_token && cli.holds_mutex &&
		    cli.mutex_holder == k_current_get()) {
			cli.holds_mutex = false;
			cli.mutex_holder = NULL;
			unlock_mutex = true;
		}
		k_spin_unlock(&state_lock, k);
		if (unlock_mutex) {
			k_mutex_unlock(&cli.cm4_mutex);
		}
		tok->magic = 0U;
	}
}
#if defined(CONFIG_N32H7_DCMU_LOCK_QUIESCE)
int n32h7_lock_quiesce(void)
{
	int ret = 0;
	k_spinlock_key_t k;

	if (!lock_initialized) {
		return -ENODEV;
	}
	if (lock_mode == N32H7_LOCK_MODE_LOCAL) {
		unsigned int key = irq_lock();

		if (local_held) {
			ret = -EBUSY;
		}
		irq_unlock(key);
		return ret;
	}
	k = k_spin_lock(&state_lock);
	if (lock_mode == N32H7_LOCK_MODE_MANAGER) {
		if (mgr.owner != N32H7_LOCK_OWNER_FREE || mgr.pending_seq != 0U ||
		    mgr.cm7_waiting || mgr.txq.count != 0U ||
		    (DCMU->STS & DCMU_STS_TEF3) == 0U ||
		    (DCMU->STS & DCMU_STS_RFF3) != 0U ||
		    (DCMU->STS & DCMU_STS_EPF) != 0U) {
			ret = -EBUSY;
		}
	} else {
		int sret = cli_check_session_locked();

		if (sret < 0) {
			ret = -EBUSY;
		} else {
			cli_handshake_progress_locked();
			if (!cli.session.ready || cli.session.revoked ||
			    cli.session.handshake != N32H7_LOCK_HS_DONE ||
			    cli.owned || cli.waiting || cli.local_claim ||
			    cli.txq.count != 0U ||
			    cli.deferred_count != 0U ||
			    (DCMU->STS & DCMU_STS_TEF3) == 0U ||
			    (DCMU->STS & DCMU_STS_RFF3) != 0U ||
			    (DCMU->STS & DCMU_STS_EPF) != 0U) {
				ret = -EBUSY;
			}
		}
	}
	if (ret < 0) {
		DIAG_INC(pm_quiesce_fail);
	}
	k_spin_unlock(&state_lock, k);
	return ret;
}
#endif

#if defined(CONFIG_N32H7_DCMU_LOCK)
void n32h7_lock_dcmu_set_mgr_suspended(bool suspended)
{
#if !defined(CORE_CM4)
	volatile struct n32h7_shared_ctrl *shared = n32h7_shared_ctrl();

	shared->lock_mgr_suspended = suspended ? 1U : 0U;
	manager_suspended_shadow = suspended;
	n32h7_shared_flush((void *)&shared->lock_mgr_suspended,
			   sizeof(shared->lock_mgr_suspended));
	__asm__ volatile("dmb sy" ::: "memory");
#else
	ARG_UNUSED(suspended);
#endif
}

void n32h7_lock_dcmu_notify_peer_reset(void)
{
	k_spinlock_key_t k = k_spin_lock(&state_lock);

	if (lock_mode == N32H7_LOCK_MODE_MANAGER) {
		if (mgr.owner == N32H7_LOCK_OWNER_CM4) {
			mgr.owner = N32H7_LOCK_OWNER_FREE;
			mgr.owner_seq = 0U;
		}
		mgr.pending_seq = 0U;
		txq_clear_locked(&mgr.txq);
		n32h7_shared_reset_peer_owners(1U);
		ch3_pump_locked(&mgr.txq);
		DIAG_INC(peer_reset_clear);
		if (mgr.cm7_waiting) {
			k_sem_give(&mgr.cm7_release_sem);
		}
	}
	k_spin_unlock(&state_lock, k);
}

void n32h7_lock_dcmu_start_manager(void)
{
	k_spinlock_key_t k = k_spin_lock(&state_lock);

	if (lock_mode == N32H7_LOCK_MODE_LOCAL) {
		__ASSERT(!local_held, "start_manager with local lock held");
		__ASSERT(!mgr.cm7_waiting, "start_manager with CM7 waiter");
		__ASSERT(mgr.pending_seq == 0U && mgr.txq.count == 0U,
			 "start_manager with pending messages");
		__ASSERT((DCMU->CTRL & DCMU_CTRL_TEIE3) == 0U,
			 "start_manager with TEIE3 set");
		__ASSERT((DCMU->STS & DCMU_STS_TEF3) != 0U,
			 "start_manager with TEF3 busy");
		lock_mode = N32H7_LOCK_MODE_MANAGER;
		mgr.owner = N32H7_LOCK_OWNER_FREE;
		mgr.owner_seq = 0U;
		mgr.owner_token = 0U;
		mgr.pending_seq = 0U;
		mgr.cm7_waiting = false;
		mgr.owner_tid = NULL;
		mgr.owner_is_thread = false;
		mgr.holds_mutex = false;
		mgr.mutex_holder = NULL;
		txq_clear_locked(&mgr.txq);
		ch3_ctrl_set_teie3(false);
		(void)manager_suspended_shadow;
	}
	k_spin_unlock(&state_lock, k);
}
#endif

#if defined(CONFIG_ZTEST)
void n32h7_lock_test_inject_rx(uint32_t msg)
{
	k_spinlock_key_t k = k_spin_lock(&state_lock);

	if (lock_mode == N32H7_LOCK_MODE_MANAGER) {
		mgr_rx_locked(msg);
	} else if (lock_mode == N32H7_LOCK_MODE_CLIENT) {
		cli_rx_locked(msg);
	}
	k_spin_unlock(&state_lock, k);
}

void n32h7_lock_test_set_client_seq(uint32_t seq)
{
	k_spinlock_key_t k = k_spin_lock(&state_lock);

	cli.seq_counter = seq;
	k_spin_unlock(&state_lock, k);
}

uint32_t n32h7_lock_test_get_mode(void)
{
	return lock_mode;
}

bool n32h7_lock_test_client_session_ready(void)
{
	return cli.session.ready && !cli.session.revoked;
}
#endif

#if defined(CONFIG_N32H7_DCMU_LOCK_DIAG)
void n32h7_lock_diag_get(struct n32h7_lock_stats *out)
{
	if (out != NULL) {
		diag_publish_shared();
		*out = diag;
		out->current_mode = lock_mode;
	}
}

int n32h7_lock_diag_dump(char *buf, size_t len)
{
	diag_publish_shared();
	if (buf == NULL || len == 0U) {
		return -EINVAL;
	}
	return snprintk(buf, len,
			"mode=%u acq_ok=%u timeout=%u deadlk=%u try_ok=%u busy=%u\n",
			lock_mode, diag.acquire_ok, diag.acquire_timeout,
			diag.acquire_deadlk, diag.try_ok, diag.try_busy);
}
#endif

#endif /* CONFIG_N32H7_DCMU_LOCK */

#endif /* CONFIG_N32H7_LOCK */
