/* SPDX-License-Identifier: Apache-2.0 */
#include "managed_fixture.h"

static bool family(size_t count)
{
	size_t i;

	CHECK(assemble() && connect_manager());
	for (i = 0; i < count; i++) {
		struct entelea_app_entry *entry = &nodes[i].manifest.entries[0];

		entry->purpose = 1;
		entry->output_size = 0;
		CHECK(start_node(i, 50 - i));
	}
	return true;
}

static struct entelea_broker_ref reference_for(uint64_t id)
{
	return event(id, 1, ENTELEA_RESULT).ref;
}

/* 交付意图副本后再入宿主队列。每一层使用独立审批及委托范围。 */
static bool child(uint64_t parent, struct entelea_broker_proposal proposal,
		  entelea_result_t expected)
{
	struct entelea_broker_ticket ticket;
	struct entelea_broker_proposal copy;
	struct entelea_broker_ref ref = reference_for(parent);
	uint64_t id = proposal.request.request_id;
	entelea_result_t rc;

	proposal.parent = parent;
	proposal.root = lab.table[parent - 41].rule.root;
	if (!proposal.root)
		proposal.root = parent;
	CHECK(!app_stage_child(&manager, &fixture->context, ref, &proposal));
	proposal.arguments[0]++;
	CHECK(!app_take_child(&manager, &fixture->context, id, &copy));
	CHECK(copy.arguments[0] != proposal.arguments[0]);
	CHECK(enqueue(&copy, &ticket));
	lab.table[parent - 41].rule.delegation = lab.table[id - 41].rule.required;
	rc = advance();
	if (rc != expected)
		fprintf(stderr, "child %llu got %d expected %d\n",
			(unsigned long long)id, rc, expected);
	CHECK(rc == expected);
	CHECK(take(ticket, expected));
	return true;
}

static bool artifacts(void)
{
	struct entelea_broker_proposal playback;
	struct entelea_broker_ref parent = reference_for(41);
	struct app_access_check *access = &access_facts[3];

	CHECK(family(3));
	/* 两次播报共享常驻实例，产物只能交给产生它的调用链。 */
	CHECK(send(command_for(0, 41, 1, 0), 0, 0));
	CHECK(send(command_for(0, 42, 1, 0), 0, 0));
	CHECK(child(41, command_for(1, 43, 1, 0), 0));
	CHECK(settle(43));
	playback = command_for(2, 44, 1, 0);
	playback.parent = playback.root = 42;
	CHECK(app_stage_child(&manager, &fixture->context, parent, &playback) ==
	      ENTELEA_E_PERM);
	access->artifact = 501;
	access->producer = reference_for(43);
	access->artifact_parent = 42;
	access->artifact_purpose = 1;
	access->artifact_until = (entelea_instant_t){ 7, 18 };
	access->artifact_base = mapping;
	access->artifact_instance = nodes[0].manifest.instance;
	CHECK(child(41, playback, ENTELEA_E_PERM));
	access->artifact_parent = 41;
	access->artifact_instance.generation++;
	CHECK(child(41, playback, ENTELEA_E_PERM));
	access->artifact_instance.generation--;
	CHECK(!records[3].attempts);
	CHECK(child(41, playback, 0));
	CHECK(settle(44));
	CHECK(send(command_for(0, 45, 3, ENTELEA_OP_CANCEL), 0, 0));
	report(41, 1, ENTELEA_STOPPED);
	CHECK(!advance());
	report(41, 2, ENTELEA_CLEANED);
	CHECK(!advance());
	CHECK(records[0].cancels == 1 && !records[1].cancels && !stops);
	CHECK(settle(42));
	CHECK(!stops && launches == 3);
	return true;
}

/* B 同步等待 A 会形成闭环。异步反向调用仍受逐层授权和预算限制。 */
static bool waits(void)
{
	struct entelea_broker_proposal nested;

	CHECK(family(2));
	CHECK(send(command_for(0, 41, 1, 0), 0, 0));
	access_facts[1].waiting = true;
	CHECK(child(41, command_for(1, 42, 1, 0), 0));
	nested = command_for(0, 43, 1, 0);
	access_facts[2].waiting = true;
	CHECK(child(42, nested, ENTELEA_E_STATE));
	CHECK(!records[2].attempts);
	access_facts[2].waiting = false;
	CHECK(child(42, nested, 0));
	CHECK(records[2].attempts == 1);

	CHECK(assemble());
	config.slots = 1;
	nodes[0].manifest.entries[0].purpose = 1;
	CHECK(connect_manager() && start_node(0, 50));
	CHECK(send(command_for(0, 41, 1, 0), 0, 0));
	CHECK(child(41, command_for(0, 42, 1, 0), ENTELEA_E_BUSY));
	CHECK(!records[1].attempts);
	CHECK(send(command_for(0, 43, 3, ENTELEA_OP_CANCEL), 0, 0));
	CHECK(records[0].cancels == 1);
	return true;
}

static bool background(void)
{
	struct entelea_app_entry *entry;
	struct entelea_app_sample sample;
	struct entelea_app_sample out = { .sequence = 777 };
	struct entelea_app_status status;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_proposal proposal;
	size_t i;

	CHECK(assemble() && connect_manager());
	entry = &nodes[0].manifest.entries[0];
	entry->kind = ENTELEA_APP_EVENT;
	entry->purpose = 1;
	entry->interval = 1;
	entry->quality = 90;
	entry->input_size = 0;
	CHECK(start_node(0, 50));
	proposal = command_for(0, 41, 1, ENTELEA_OP_BACKGROUND);
	proposal.request.deadline.ticks = 23;
	proposal.length = 0;
	CHECK(!test_sha256(proposal.arguments, 0, proposal.digest));
	CHECK(enqueue(&proposal, &ticket));
	lab.table[0].rule.background = true;
	CHECK(!advance() && take(ticket, 0));
	sample = (struct entelea_app_sample){
		.instance = nodes[0].manifest.instance, .operation = entry->operation,
		.subscription = reference_for(41), .sequence = 1,
		.at = fixture->current.now, .timebase = mapping, .quality = 89,
		.length = 1, .data = { 1 },
	};
	CHECK(entelea_app_manager_event(&manager, &fixture->context, &sample) ==
	      ENTELEA_E_INVALID);
	sample.quality++;
	CHECK(!entelea_app_manager_event(&manager, &fixture->context, &sample));
	sample.data[0] = 9;
	CHECK(!entelea_app_manager_next_event(&manager, &fixture->context, &out));
	CHECK(out.data[0] == 1 && out.sequence == 1 && !store.queued);
	out.sequence = 777;
	for (i = 0; i <= APP_EVENTS; i++) {
		sample.sequence = i + 2;
		sample.at.ticks = 13 + i;
		fixture->current.now = sample.at;
		CHECK(entelea_app_manager_event(&manager, &fixture->context,
						&sample) ==
		      (i == APP_EVENTS ? ENTELEA_E_BUSY : ENTELEA_OK));
		CHECK(entelea_app_manager_event(&manager, &fixture->context,
						&sample) ==
		      ENTELEA_E_STALE);
	}
	CHECK(!entelea_app_manager_inspect(&manager, &fixture->context,
					    sample.instance, &status));
	CHECK(status.dropped == 1 && records[0].attempts == 1);
	proposal = command_for(0, 42, 3, ENTELEA_OP_CANCEL);
	proposal.request.deadline.ticks = 22;
	CHECK(send(proposal, 0, 0));
	report(41, 1, ENTELEA_STOPPED);
	CHECK(!advance());
	report(41, 2, ENTELEA_CLEANED);
	CHECK(!advance() && records[0].releases == 1 && !stops);
	CHECK(entelea_app_manager_next_event(&manager, &fixture->context, &out) ==
	      ENTELEA_E_UNAVAILABLE);
	CHECK(out.sequence == 777 && !store.queued);
	return true;
}

static bool tools(void)
{
	struct entelea_broker_proposal proposal;
	struct app_access_check *access = &access_facts[0];
	unsigned int denied[] = { APP_READ, APP_WRITE, APP_EXECUTE, APP_MODEL };
	size_t i;

	CHECK(family(1));
	proposal = command_for(0, 41, 1, 0);
	access->workspace = true;
	access->sensitive = true;
	for (i = 0; i < sizeof(denied) / sizeof(denied[0]); i++) {
		access->granted = access->required = denied[i];
		CHECK(send(proposal, ENTELEA_E_PERM, ENTELEA_E_PERM));
	}
	access->sensitive = false;
	access->required = APP_EXECUTE;
	access->granted = APP_READ;
	CHECK(send(proposal, ENTELEA_E_PERM, ENTELEA_E_PERM));
	access->required = access->granted = APP_UPLOAD;
	CHECK(send(proposal, ENTELEA_E_PERM, ENTELEA_E_PERM));
	CHECK(!records[0].attempts);
	access->required = access->granted = APP_EXECUTE;
	lose_dispatch = true;
	CHECK(send(proposal, ENTELEA_E_IO, 0));
	access->isolated = false;
	CHECK(advance() == ENTELEA_E_PERM);
	CHECK(records[0].cancels == 1 && !records[0].releases);
	CHECK(entelea_app_manager_close(&manager) == ENTELEA_E_BUSY);
	CHECK(!entelea_host_runtime_recover(runtime));
	CHECK(records[0].attempts == 1);
	return true;
}

static bool output_child(void)
{
	struct entelea_broker_view view;
	struct entelea_app_entry *entry;
	struct entelea_broker_proposal proposal;

	CHECK(assemble() && connect_manager());
	entry = &nodes[0].manifest.entries[0];
	strcpy(entry->description, "set_output(enabled)");
	entry->purpose = 1;
	entry->operation.read_only = false;
	entry->input_size = 1;
	entry->output_size = 0;
	CHECK(start_node(0, 50));
	proposal = command_for(0, 41, 1, ENTELEA_OP_PHYSICAL);
	proposal.length = 1;
	proposal.arguments[0] = 1;
	CHECK(!test_sha256(proposal.arguments, 1, proposal.digest));
	CHECK(send(proposal, 0, 0));
	CHECK(child(41, command_for(0, 42, 2, ENTELEA_OP_PHYSICAL), 0));
	lab.next = event(42, 1, ENTELEA_SUBMITTED);
	lab.next.submission = 89;
	CHECK(!advance());
	lab.next = event(42, 2, ENTELEA_RESULT);
	CHECK(!advance());
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 42, &view));
	CHECK(view.receipt.result == ENTELEA_PENDING);
	lab.next = event(42, 3, ENTELEA_READBACK);
	lab.next.submission = 89;
	lab.next.channel = 55;
	lab.next.sensor = 56;
	lab.next.observation = 88;
	lab.next.confirmed = true;
	CHECK(advance() == ENTELEA_E_INVALID_SIG);
	lab.supported = lab.aligned = true;
	CHECK(!advance());
	lab.next = event(42, 4, ENTELEA_CLEANED);
	CHECK(!advance());
	report(41, 1, ENTELEA_RESULT);
	records[0].report.evidence.result = ENTELEA_E_IO;
	CHECK(!advance());
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 42, &view));
	CHECK(view.receipt.effect == ENTELEA_RECEIPT_EFFECT_CONFIRMED);
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.receipt.result == ENTELEA_E_IO);
	CHECK(view.receipt.effect == ENTELEA_RECEIPT_EFFECT_UNKNOWN);
	return true;
}

/* 两个根请求互不为祖先，已有 A 等 B 时，再让 B 等 A 仍会死锁。 */
static bool independent_waits(void)
{
	CHECK(family(2));
	CHECK(send(command_for(0, 41, 1, 0), 0, 0));
	CHECK(send(command_for(1, 42, 1, 0), 0, 0));
	access_facts[2].waiting = access_facts[3].waiting = true;
	CHECK(child(41, command_for(1, 43, 1, 0), 0));
	CHECK(child(42, command_for(0, 44, 1, 0), ENTELEA_E_STATE));
	CHECK(!records[3].attempts);
	CHECK(settle(43));
	CHECK(child(42, command_for(0, 44, 1, 0), 0));
	return true;
}

static bool failed_synthesis(void)
{
	struct app_access_check *access = &access_facts[2];

	CHECK(family(3));
	CHECK(send(command_for(0, 41, 1, 0), 0, 0));
	CHECK(child(41, command_for(1, 42, 1, 0), 0));
	report(42, 1, ENTELEA_RESULT);
	records[1].report.evidence.result = ENTELEA_E_IO;
	CHECK(!advance());
	report(42, 2, ENTELEA_CLEANED);
	CHECK(!advance());
	access->artifact = 501;
	access->producer = reference_for(42);
	access->artifact_parent = 41;
	access->artifact_purpose = 1;
	access->artifact_until = (entelea_instant_t){ 7, 18 };
	access->artifact_base = mapping;
	access->artifact_instance = nodes[0].manifest.instance;
	CHECK(child(41, command_for(2, 43, 1, 0), ENTELEA_E_PERM));
	CHECK(!records[2].attempts);
	return true;
}

static bool denied_cancel(void)
{
	struct entelea_broker_proposal proposal;

	CHECK(assemble());
	config.ports.cooperative = false;
	config.ports.cancel = NULL;
	nodes[0].manifest.entries[0].cooperative = false;
	CHECK(connect_manager() && start_node(0, 50));
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(send(proposal, 0, 0));
	CHECK(send(command_for(0, 42, 3, ENTELEA_OP_CANCEL),
		   ENTELEA_E_UNSUPPORTED, ENTELEA_E_UNSUPPORTED));
	CHECK(!stops && !records[0].cancels);
	CHECK(run_observer() && !advance());
	return true;
}

/* 每个异步子项占用独立记录。第八个普通记录用尽后仍可进入控制队列。 */
static bool recursion(void)
{
	uint64_t id;

	CHECK(family(1));
	CHECK(send(command_for(0, 41, 1, 0), 0, 0));
	for (id = 42; id < 48; id++)
		CHECK(child(id - 1, command_for(0, id, 1, 0), 0));
	CHECK(child(47, command_for(0, 48, 1, 0), ENTELEA_E_NOMEM));
	CHECK(!records[7].attempts && store.committed.count == APP_CALLS);
	CHECK(send(command_for(0, 49, 3, ENTELEA_OP_CANCEL),
		   ENTELEA_E_PERM, 0));
	CHECK(records[0].cancels == 1 && !stops);
	return true;
}

/* 仅模拟已经授权的外发。后端收到了原请求但回音丢失，不能重发。 */
static bool lost_upload(void)
{
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_view view;

	CHECK(family(1));
	proposal = command_for(0, 41, 1, ENTELEA_OP_EXPORT);
	proposal.request.idempotent = false;
	proposal.budget.value[ENTELEA_COST_BYTES] = 16;
	access_facts[0].export_allowed = true;
	access_facts[0].required = access_facts[0].granted = APP_UPLOAD;
	lose_dispatch = true;
	CHECK(enqueue(&proposal, &ticket));
	lab.table[0].rule.egress = true;
	CHECK(advance() == ENTELEA_E_IO && take(ticket, 0));
	drop_ack = true;
	CHECK(send(command_for(0, 42, 3, ENTELEA_OP_CANCEL), ENTELEA_E_IO, 0));
	CHECK(!entelea_host_runtime_recover(runtime));
	CHECK(advance() == ENTELEA_E_IO);
	CHECK(records[0].attempts == 1 && records[0].cancels == 2);
	CHECK(records[0].retained && !records[0].releases);
	drop_ack = false;
	report(41, 1, ENTELEA_STOPPED);
	records[0].report.evidence.usage.value[ENTELEA_COST_BYTES] = 16;
	CHECK(!advance() && records[0].retained);
	report(41, 2, ENTELEA_CLEANED);
	records[0].report.evidence.usage.value[ENTELEA_COST_BYTES] = 16;
	CHECK(!advance() && records[0].releases == 1);
	CHECK(!entelea_host_runtime_inspect(runtime, &fixture->context, 41, &view));
	CHECK(view.receipt.effect == ENTELEA_RECEIPT_EFFECT_UNKNOWN);
	CHECK(view.usage.value[ENTELEA_COST_BYTES] == 16 && view.released);
	return true;
}

/* 同一后台流用当前策略验证已排队的样本。撤权不能等到下一次派发。 */
static bool revoked_stream(void)
{
	struct entelea_app_entry *entry;
	struct entelea_broker_proposal proposal;
	struct entelea_broker_ticket ticket;
	struct entelea_app_sample out = { .sequence = 777 };
	struct entelea_app_sample sample;

	CHECK(assemble() && connect_manager());
	entry = &nodes[0].manifest.entries[0];
	entry->kind = ENTELEA_APP_STREAM;
	entry->input_size = 0;
	entry->purpose = 1;
	entry->interval = 2;
	CHECK(start_node(0, 50));
	proposal = command_for(0, 41, 1, ENTELEA_OP_BACKGROUND);
	proposal.length = 0;
	CHECK(!test_sha256(proposal.arguments, 0, proposal.digest));
	CHECK(enqueue(&proposal, &ticket));
	lab.table[0].rule.background = true;
	CHECK(!advance() && take(ticket, 0));
	sample = (struct entelea_app_sample){
		.instance = nodes[0].manifest.instance, .operation = entry->operation,
		.subscription = reference_for(41), .sequence = 1,
		.at = fixture->current.now, .timebase = mapping, .quality = 95,
		.length = 1, .data = { 23 },
	};
	CHECK(!entelea_app_manager_event(&manager, &fixture->context, &sample));
	sample.sequence++;
	CHECK(entelea_app_manager_event(&manager, &fixture->context, &sample) ==
	      ENTELEA_E_STALE);
	lab.table[0].rule.enabled = false;
	CHECK(entelea_app_manager_next_event(&manager, &fixture->context, &out) ==
	      ENTELEA_E_UNAVAILABLE);
	CHECK(!store.queued && out.sequence == 777);
	CHECK(advance() == ENTELEA_E_PERM && records[0].cancels == 1);
	return true;
}

int main(void)
{
	if (!artifacts() || !waits() || !background() || !tools() ||
	    !output_child() || !independent_waits() || !failed_synthesis() ||
	    !denied_cancel() || !recursion() || !lost_upload() ||
	    !revoked_stream())
		return 1;
	puts("PASS: Managed delegation, artifacts, waits and last slot");
	puts("PASS: Authorized background event pressure and cancellation");
	puts("PASS: Separate wait chains, failed synthesis and bounded recursion");
	puts("PASS: Simulated lost upload, measured usage and stream revocation");
	puts("PASS: Tool isolation and independent output readback");
	return 0;
}
