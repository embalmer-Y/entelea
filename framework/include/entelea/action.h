/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ACTION_H
#define ENTELEA_ACTION_H

#include <stdbool.h>
#include <stdint.h>
#include <entelea/app.h>
#include <entelea/context.h>
#include <entelea/result.h>
#include <entelea/time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	ENTELEA_ACTION_OBSERVE = 1,
	ENTELEA_ACTION_WORKSPACE = 2,
	ENTELEA_ACTION_MANAGED_SYSTEM = 3,
	ENTELEA_ACTION_DEVICE_IO = 4,
	ENTELEA_ACTION_PHYSICAL_PROCESS = 5,
	ENTELEA_ACTION_REPLICATION = 6,
} entelea_action_level_t;

typedef enum {
	ENTELEA_ACTION_ACCEPTED = 1,
	ENTELEA_ACTION_RUNNING = 2,
	ENTELEA_ACTION_SUCCEEDED = 3,
	ENTELEA_ACTION_FAILED = 4,
	ENTELEA_ACTION_CANCELLED = 5,
} entelea_action_state_t;

typedef struct {
	uint64_t request_id;
	entelea_action_level_t level;
	entelea_instant_t deadline;
	bool idempotent;
} entelea_action_request_t;

typedef struct {
	uint64_t request_id;
	entelea_action_state_t state;
	entelea_result_t result;
	entelea_effect_t effect;
	entelea_source_t source;
} entelea_action_receipt_t;

/** Validates the request representation without granting any capability. */
entelea_result_t
entelea_action_request_valid(const entelea_action_request_t *request);

/** Creates an accepted receipt. No output is written on failure. */
entelea_result_t
entelea_action_begin(const entelea_action_request_t *request,
		     entelea_source_t source, entelea_action_receipt_t *out);

/** Transitions ACCEPTED to RUNNING. The execution result remains pending. */
entelea_result_t
entelea_action_run(const entelea_action_request_t *request,
		   entelea_action_receipt_t *receipt);

/** Transitions RUNNING to SUCCEEDED or FAILED. */
entelea_result_t
entelea_action_finish(const entelea_action_request_t *request,
		      entelea_action_receipt_t *receipt,
		      entelea_action_state_t state, entelea_result_t result,
		      entelea_effect_t effect);

/** Cancels an accepted or running action. Running cancellation has UNKNOWN
 * effect because already-started work cannot be undone. */
entelea_result_t
entelea_action_cancel(const entelea_action_request_t *request,
		      entelea_action_receipt_t *receipt);

/** Returns true only for a terminal state. */
bool
entelea_action_terminal(entelea_action_state_t state);

#ifdef __cplusplus
}
#endif

#endif /* ENTELEA_ACTION_H */
