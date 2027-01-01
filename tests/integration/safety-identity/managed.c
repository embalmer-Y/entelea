/* SPDX-License-Identifier: Apache-2.0 */
#include "connection.h"
#include "managed_fixture.h"
#include <safety_fixture.h>

static struct entelea_guard_ref protected_ref;
static struct entelea_identity_binding verified_subject;

/* 继续使用既有策略和 App 目录，但每次解析都从原通道刷新当前绑定。 */
static entelea_result_t checked_resolve(void *context,
					 const struct entelea_principal *owner,
					 const struct entelea_broker_proposal *proposal,
					 struct entelea_broker_context *current,
					 struct entelea_broker_rule *rule)
{
	entelea_result_t rc = resolve(context, owner, proposal, current, rule);

	if (!rc)
		rc = refresh_subject(current->channel, &verified_subject);
	if (!rc)
		current->identity = &verified_subject;
	return rc;
}

/* 平台子请求只有这一个真实交接路径。普通测试后端只能提供后续查询。 */
static entelea_result_t guarded_output(void *context, uint32_t operation,
				       const struct entelea_broker_job *job,
				       struct entelea_broker_evidence *out)
{
	if (job->ref.request != 42)
		return ENTELEA_E_PERM;
	if (operation == ENTELEA_PREPARE)
		return entelea_safety_prepare(&plane, job, &device.expected,
					       &protected_ref);
	if (!guard_action_equal(job->ref, protected_ref.action))
		return ENTELEA_E_CONFLICT;
	if (operation == ENTELEA_DISPATCH)
		return entelea_safety_commit(&plane, protected_ref);
	if (operation == ENTELEA_INTERRUPT)
		return entelea_safety_cancel(&plane, protected_ref);
	if (operation == ENTELEA_POLL || operation == ENTELEA_ACK_RESULT)
		return backend(context, operation, job, out);
	return ENTELEA_E_UNSUPPORTED;
}

static entelea_result_t checked_evidence(void *context,
					 const struct entelea_broker_evidence *evidence)
{
	struct entelea_safety_record record;
	entelea_result_t rc;

	rc = verify(context, evidence);
	if (rc || evidence->ref.request != 42)
		return rc;
	rc = entelea_safety_query(&plane, protected_ref, &record);
	if (rc)
		return rc;
	if (!guard_action_equal(record.ref.action, evidence->ref))
		return ENTELEA_E_CONFLICT;
	if (evidence->kind == ENTELEA_NOT_DELIVERED)
		return record.outcome == ENTELEA_GUARD_DENIED && !device.writes ?
		       ENTELEA_OK : ENTELEA_E_INVALID_SIG;
	if (evidence->kind == ENTELEA_SUBMITTED &&
	    (record.outcome != ENTELEA_GUARD_SENT || !device.writes ||
	     record.submission != evidence->submission ||
	     record.at.ticks != evidence->ticks ||
	     memcmp(record.command.digest, evidence->command, 32)))
		return ENTELEA_E_INVALID_SIG;
	return ENTELEA_OK;
}

static bool managed_output(bool revoke_first)
{
	struct entelea_broker_proposal proposal;
	struct entelea_app_entry *entry;
	struct entelea_broker_view view;
	struct entelea_safety_record record;
	struct entelea_guard_evidence evidence;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_proposal copy;

	CHECK(assemble() && activate_device());
	test.clock.now = fixture->current.now = before;
	CHECK(connect_subject(&fixture->channel));
	config.upstream.resolve = checked_resolve;
	config.upstream.invoke = guarded_output;
	config.upstream.verify = checked_evidence;
	CHECK(connect_manager());
	entry = &nodes[0].manifest.entries[0];
	strcpy(entry->description, "set_output(enabled)");
	entry->purpose = 1;
	entry->operation.read_only = false;
	entry->input_size = 1;
	entry->output_size = 0;
	CHECK(start_node(0, 50));
	proposal = command_for(0, 41, 1, ENTELEA_OP_PHYSICAL);
	proposal.budget.value[ENTELEA_COST_ENERGY] = 4;
	proposal.length = 1;
	proposal.arguments[0] = 1;
	CHECK(!test_sha256(proposal.arguments, 1, proposal.digest));
	CHECK(send(proposal, 0, 0));

	/* 受理和执行分开核对。撤权可发生在已生成子回执之后。 */
	proposal = command_for(0, 42, 2, ENTELEA_OP_PHYSICAL);
	proposal.budget.value[ENTELEA_COST_ENERGY] = 3;
	proposal.parent = proposal.root = 41;
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(!app_stage_child(&manager, &fixture->context, view.ref, &proposal));
	CHECK(!app_take_child(&manager, &fixture->context, 42, &copy));
	CHECK(enqueue(&copy, &ticket));
	lab.table[0].rule.delegation = lab.table[1].rule.required;
	device.before_write = revoke_first;
	CHECK(advance() == (revoke_first ? ENTELEA_E_NOT_SENT : ENTELEA_OK));
	CHECK(take(ticket, ENTELEA_OK));
	CHECK(!entelea_safety_query(&plane, protected_ref, &record));
	CHECK(device.attempts == 1 && record.ref.action.request == 42);
	if (revoke_first) {
		CHECK(!device.writes && record.outcome == ENTELEA_GUARD_DENIED);
		lab.next = event(42, 1, ENTELEA_NOT_DELIVERED);
		CHECK(!advance());
	} else {
		CHECK(device.writes == 1 && record.submission == 89);
		lab.next = event(42, 1, ENTELEA_SUBMITTED);
		lab.next.submission = record.submission;
		CHECK(!advance());
		lab.next = event(42, 2, ENTELEA_RESULT);
		CHECK(!advance());
		CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context,
						    42, &view));
		CHECK(view.receipt.result == ENTELEA_PENDING);
		lab.next = event(42, 3, ENTELEA_READBACK);
		lab.next.submission = record.submission;
		lab.next.channel = 55;
		lab.next.sensor = 56;
		lab.next.observation = 88;
		lab.next.confirmed = true;
		CHECK(advance() == ENTELEA_E_INVALID_SIG);
		lab.supported = lab.aligned = true;
		CHECK(!advance());
		lab.next = event(42, 4, ENTELEA_CLEANED);
		CHECK(!advance());
	}
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 42, &view));
	CHECK(view.receipt.result == (revoke_first ? ENTELEA_E_NOT_SENT : ENTELEA_OK));
	CHECK(view.receipt.effect == (revoke_first ? ENTELEA_RECEIPT_EFFECT_NONE :
				      ENTELEA_RECEIPT_EFFECT_CONFIRMED));
	CHECK(view.released);
	evidence = (struct entelea_guard_evidence){
		protected_ref, 73, record.outcome, true, true, true,
	};
	CHECK(!entelea_safety_reconcile(&plane, protected_ref, &evidence));
	CHECK(disconnect_subject());
	printf("I42 writes=%u attempts=%u result=%d effect=%u\n", device.writes,
	       device.attempts, view.receipt.result, view.receipt.effect);
	return true;
}

int main(void)
{
	if (!managed_output(false) || !managed_output(true))
		return 1;
	puts("PASS: Managed P41/I42, authenticated channel, gateway and readback");
	return 0;
}
