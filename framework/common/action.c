/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <entelea/action.h>

static bool
action_level_valid(entelea_action_level_t level)
{
	return level >= ENTELEA_ACTION_OBSERVE &&
	       level <= ENTELEA_ACTION_REPLICATION;
}

static bool
action_source_valid(entelea_source_t source)
{
	return source.id != 0 && source.kind >= ENTELEA_SOURCE_OBSERVATION &&
	       source.kind <= ENTELEA_SOURCE_DERIVED;
}

static bool
action_deadline_valid(entelea_instant_t deadline)
{
	if (!deadline.valid) {
		return deadline.ms == 0 && deadline.clock_id == 0;
	}
	return deadline.clock_id != 0;
}

static bool
action_state_valid(entelea_action_state_t state)
{
	return state >= ENTELEA_ACTION_ACCEPTED &&
	       state <= ENTELEA_ACTION_CANCELLED;
}

static bool
receipt_nonterminal(const entelea_action_request_t *request,
		    const entelea_action_receipt_t *receipt)
{
	return receipt->request_id == request->request_id &&
	       action_source_valid(receipt->source) &&
	       action_state_valid(receipt->state) &&
	       receipt->effect == ENTELEA_EFFECT_NONE &&
	       receipt->result == ENTELEA_PENDING;
}

entelea_result_t
entelea_action_request_valid(const entelea_action_request_t *request)
{
	if (request == NULL || request->request_id == 0 ||
	    !action_level_valid(request->level) ||
	    !action_deadline_valid(request->deadline)) {
		return ENTELEA_E_PARAM;
	}
	return ENTELEA_OK;
}

entelea_result_t
entelea_action_begin(const entelea_action_request_t *request,
		     entelea_source_t source, entelea_action_receipt_t *out)
{
	entelea_action_receipt_t next;

	if (entelea_action_request_valid(request) != ENTELEA_OK ||
	    !action_source_valid(source) || out == NULL) {
		return ENTELEA_E_PARAM;
	}
	next = (entelea_action_receipt_t) {
		.request_id = request->request_id,
		.state = ENTELEA_ACTION_ACCEPTED,
		.result = ENTELEA_PENDING,
		.effect = ENTELEA_EFFECT_NONE,
		.source = source,
	};
	*out = next;
	return ENTELEA_OK;
}

entelea_result_t
entelea_action_run(const entelea_action_request_t *request,
		   entelea_action_receipt_t *receipt)
{
	entelea_action_receipt_t next;

	if (entelea_action_request_valid(request) != ENTELEA_OK ||
	    receipt == NULL) {
		return ENTELEA_E_PARAM;
	}
	if (!receipt_nonterminal(request, receipt) ||
	    receipt->state != ENTELEA_ACTION_ACCEPTED) {
		return ENTELEA_E_STATE;
	}
	next = *receipt;
	next.state = ENTELEA_ACTION_RUNNING;
	*receipt = next;
	return ENTELEA_OK;
}

entelea_result_t
entelea_action_finish(const entelea_action_request_t *request,
		      entelea_action_receipt_t *receipt,
		      entelea_action_state_t state, entelea_result_t result,
		      entelea_effect_t effect)
{
	entelea_action_receipt_t next;

	if (entelea_action_request_valid(request) != ENTELEA_OK ||
	    receipt == NULL) {
		return ENTELEA_E_PARAM;
	}
	if (!receipt_nonterminal(request, receipt) ||
	    receipt->state != ENTELEA_ACTION_RUNNING) {
		return ENTELEA_E_STATE;
	}
	if (state == ENTELEA_ACTION_SUCCEEDED) {
		if (result != ENTELEA_OK ||
		    (effect != ENTELEA_EFFECT_NONE &&
		     effect != ENTELEA_EFFECT_CONFIRMED)) {
			return ENTELEA_E_PARAM;
		}
	} else if (state == ENTELEA_ACTION_FAILED) {
		if (result >= ENTELEA_OK || result == ENTELEA_PENDING ||
		    (effect != ENTELEA_EFFECT_NONE &&
		     effect != ENTELEA_EFFECT_UNKNOWN)) {
			return ENTELEA_E_PARAM;
		}
	} else {
		return ENTELEA_E_PARAM;
	}
	next = *receipt;
	next.state = state;
	next.result = result;
	next.effect = effect;
	*receipt = next;
	return ENTELEA_OK;
}

entelea_result_t
entelea_action_cancel(const entelea_action_request_t *request,
		      entelea_action_receipt_t *receipt)
{
	entelea_action_receipt_t next;

	if (entelea_action_request_valid(request) != ENTELEA_OK ||
	    receipt == NULL) {
		return ENTELEA_E_PARAM;
	}
	if (!receipt_nonterminal(request, receipt)) {
		return ENTELEA_E_STATE;
	}
	if (receipt->state != ENTELEA_ACTION_ACCEPTED &&
	    receipt->state != ENTELEA_ACTION_RUNNING) {
		return ENTELEA_E_STATE;
	}
	next = *receipt;
	next.state = ENTELEA_ACTION_CANCELLED;
	next.result = ENTELEA_OK;
	next.effect = receipt->state == ENTELEA_ACTION_ACCEPTED ?
			      ENTELEA_EFFECT_NONE :
			      ENTELEA_EFFECT_UNKNOWN;
	*receipt = next;
	return ENTELEA_OK;
}

bool
entelea_action_terminal(entelea_action_state_t state)
{
	return state == ENTELEA_ACTION_SUCCEEDED ||
	       state == ENTELEA_ACTION_FAILED ||
	       state == ENTELEA_ACTION_CANCELLED;
}
