/*
 * Copyright (c) 2026 Nations Technologies
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_PURE_H_
#define ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_PURE_H_

#include <stdbool.h>
#include <stdint.h>

#define N32H7_LOCK_TXQ_DEPTH 4U

#define N32H7_LOCK_MSG_REQ   0U
#define N32H7_LOCK_MSG_GRANT 1U
#define N32H7_LOCK_MSG_REL   2U
#define N32H7_LOCK_MSG_BUSY  3U

struct n32h7_lock_txq {
	uint32_t msg[N32H7_LOCK_TXQ_DEPTH];
	uint8_t head;
	uint8_t tail;
	uint8_t count;
};

static inline uint32_t n32h7_lock_msg_pack(uint32_t type, uint32_t lock_id,
					   uint32_t seq)
{
	return ((type & 0x3U) << 30) | ((lock_id & 0x3FU) << 24) |
	       (seq & 0xFFFFFFU);
}

static inline uint32_t n32h7_lock_msg_type(uint32_t m)
{
	return (m >> 30) & 0x3U;
}

static inline uint32_t n32h7_lock_msg_lock(uint32_t m)
{
	return (m >> 24) & 0x3FU;
}

static inline uint32_t n32h7_lock_msg_seq(uint32_t m)
{
	return m & 0xFFFFFFU;
}

static inline void n32h7_lock_txq_clear_pure(struct n32h7_lock_txq *q)
{
	q->head = 0U;
	q->tail = 0U;
	q->count = 0U;
}

static inline bool n32h7_lock_txq_push_pure(struct n32h7_lock_txq *q,
					    uint32_t msg)
{
	if (q->count >= N32H7_LOCK_TXQ_DEPTH) {
		return false;
	}
	q->msg[q->tail] = msg;
	q->tail = (uint8_t)((q->tail + 1U) % N32H7_LOCK_TXQ_DEPTH);
	q->count++;
	return true;
}

static inline void n32h7_lock_txq_pop_pure(struct n32h7_lock_txq *q)
{
	if (q->count == 0U) {
		return;
	}
	q->head = (uint8_t)((q->head + 1U) % N32H7_LOCK_TXQ_DEPTH);
	q->count--;
}

static inline uint8_t n32h7_lock_txq_remove_seq_pure(struct n32h7_lock_txq *q,
						      uint32_t seq)
{
	uint32_t keep[N32H7_LOCK_TXQ_DEPTH];
	uint8_t count = 0U;
	uint8_t removed = 0U;

	for (uint8_t i = 0U; i < q->count; i++) {
		uint8_t idx = (uint8_t)((q->head + i) % N32H7_LOCK_TXQ_DEPTH);
		uint32_t m = q->msg[idx];
		uint32_t type = n32h7_lock_msg_type(m);

		if ((type == N32H7_LOCK_MSG_GRANT ||
		     type == N32H7_LOCK_MSG_BUSY) &&
		    n32h7_lock_msg_seq(m) == seq) {
			removed++;
			continue;
		}
		keep[count++] = m;
	}
	q->head = 0U;
	q->tail = (uint8_t)(count % N32H7_LOCK_TXQ_DEPTH);
	q->count = count;
	for (uint8_t i = 0U; i < count; i++) {
		q->msg[i] = keep[i];
	}
	return removed;
}

static inline uint32_t n32h7_lock_next_seq_pure(uint32_t s, uint32_t owned_seq,
						uint32_t wait_seq,
						uint32_t abandoned_seq)
{
	for (;;) {
		s = (s + 1U) & 0xFFFFFFU;
		if (s == 0U) {
			continue;
		}
		if (s == owned_seq || s == wait_seq || s == abandoned_seq) {
			continue;
		}
		break;
	}
	return s;
}


#define N32H7_LOCK_TOKEN_MAGIC 0x4E4C4F43U

enum n32h7_lock_ctx {
	N32H7_LOCK_CTX_LOCAL = 1,
	N32H7_LOCK_CTX_MANAGER,
	N32H7_LOCK_CTX_CLIENT,
	N32H7_LOCK_CTX_MANAGER_TRY,
	N32H7_LOCK_CTX_CLIENT_TRY,
	N32H7_LOCK_CTX_CLIENT_POLL,
};

static inline bool n32h7_lock_token_valid_pure(uint32_t magic, uint8_t ctx)
{
	if (magic != N32H7_LOCK_TOKEN_MAGIC) {
		return false;
	}
	return ctx >= N32H7_LOCK_CTX_LOCAL &&
	       ctx <= N32H7_LOCK_CTX_CLIENT_POLL;
}

static inline bool n32h7_lock_token_is_manager_pure(uint8_t ctx)
{
	return ctx == N32H7_LOCK_CTX_MANAGER ||
	       ctx == N32H7_LOCK_CTX_MANAGER_TRY;
}

static inline bool n32h7_lock_token_is_client_pure(uint8_t ctx)
{
	return ctx == N32H7_LOCK_CTX_CLIENT ||
	       ctx == N32H7_LOCK_CTX_CLIENT_TRY ||
	       ctx == N32H7_LOCK_CTX_CLIENT_POLL;
}

static inline bool n32h7_lock_token_seq_matches_pure(uint32_t token_seq,
						     uint32_t expected_seq)
{
	return token_seq != 0U && token_seq == expected_seq;
}

enum n32h7_lock_hs {
	N32H7_LOCK_HS_NONE = 0,
	N32H7_LOCK_HS_QUEUED,
	N32H7_LOCK_HS_SENT,
	N32H7_LOCK_HS_DONE,
};

#define N32H7_LOCK_SESSION_EVT_NONE        0U
#define N32H7_LOCK_SESSION_EVT_READY       1U
#define N32H7_LOCK_SESSION_EVT_LOST        2U
#define N32H7_LOCK_SESSION_EVT_GEN_CHANGED 3U

#define N32H7_LOCK_SESSION_CHECK_OK                0U
#define N32H7_LOCK_SESSION_CHECK_NOT_READY         1U
#define N32H7_LOCK_SESSION_CHECK_NOT_READY_ACTIVE  2U
#define N32H7_LOCK_SESSION_CHECK_GEN_CHANGED       3U
#define N32H7_LOCK_SESSION_CHECK_SUSPENDED         4U

struct n32h7_lock_session {
	uint32_t generation;
	uint8_t handshake;
	bool ready;
	bool revoked;
};

static inline void n32h7_lock_session_init_pure(struct n32h7_lock_session *s,
						uint32_t generation)
{
	s->generation = generation;
	s->handshake = N32H7_LOCK_HS_NONE;
	s->ready = false;
	s->revoked = false;
}

static inline void n32h7_lock_session_lost_pure(struct n32h7_lock_session *s)
{
	s->ready = false;
	s->revoked = true;
	s->handshake = N32H7_LOCK_HS_NONE;
}

static inline void n32h7_lock_session_start_handshake_pure(
	struct n32h7_lock_session *s, uint32_t generation)
{
	s->handshake = N32H7_LOCK_HS_QUEUED;
	s->ready = false;
	s->generation = generation;
}

static inline void n32h7_lock_session_mark_sent_pure(struct n32h7_lock_session *s)
{
	if (s->handshake == N32H7_LOCK_HS_QUEUED) {
		s->handshake = N32H7_LOCK_HS_SENT;
	}
}

static inline uint8_t n32h7_lock_session_progress_pure(
	struct n32h7_lock_session *s, bool shared_ready, uint32_t shared_gen,
	bool tef3_empty)
{
	if (s->handshake != N32H7_LOCK_HS_SENT || !tef3_empty) {
		return N32H7_LOCK_SESSION_EVT_NONE;
	}
	if (!shared_ready) {
		n32h7_lock_session_lost_pure(s);
		return N32H7_LOCK_SESSION_EVT_LOST;
	}
	if (shared_gen != s->generation) {
		n32h7_lock_session_lost_pure(s);
		return N32H7_LOCK_SESSION_EVT_GEN_CHANGED;
	}
	s->handshake = N32H7_LOCK_HS_DONE;
	s->ready = true;
	return N32H7_LOCK_SESSION_EVT_READY;
}

static inline uint8_t n32h7_lock_session_check_pure(
	struct n32h7_lock_session *s, bool shared_ready, uint32_t shared_gen,
	bool mgr_suspended, bool has_activity)
{
	if (!shared_ready) {
		if (has_activity || s->ready ||
		    s->handshake != N32H7_LOCK_HS_NONE) {
			n32h7_lock_session_lost_pure(s);
			return N32H7_LOCK_SESSION_CHECK_NOT_READY_ACTIVE;
		}
		return N32H7_LOCK_SESSION_CHECK_NOT_READY;
	}
	if (shared_gen != s->generation) {
		n32h7_lock_session_lost_pure(s);
		return N32H7_LOCK_SESSION_CHECK_GEN_CHANGED;
	}
	if (mgr_suspended) {
		return N32H7_LOCK_SESSION_CHECK_SUSPENDED;
	}
	return N32H7_LOCK_SESSION_CHECK_OK;
}

#endif /* ZEPHYR_SOC_NSING_N32_COMMON_N32H7_LOCK_PURE_H_ */
