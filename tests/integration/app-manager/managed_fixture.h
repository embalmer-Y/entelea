/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_MANAGED_FIXTURE_H
#define ENTELEA_MANAGED_FIXTURE_H

#include "app_internal.h"
#include "fixture.h"

/*
 * 真实宿主、Broker 和账本共用原实验装配。后端只保存独立事实，
 * 不读取管理器的槽、不代写回执。每组清空隔离域再从空介质开始。
 */
struct endpoint {
	struct entelea_app_manifest manifest;
	struct app_health health;
	bool hidden, revoked, protected, maintenance, incompatible;
};

struct observation {
	struct app_report report;
	unsigned int attempts, executions, cancels, acks, releases;
	bool retained;
	uint8_t window[4];
};

static struct app_store store;
static struct entelea_app_manager manager;
static struct entelea_app_config config;
static struct endpoint nodes[APP_INSTANCES];
static struct observation records[12];
static struct app_access_check access_facts[12];
static unsigned int launches, stops, preparations;
static uint8_t recorded[4];
static bool refuse_handoff;
static bool revoke_prepared, delay_query;
static bool publisher, drop_ack, lose_dispatch, reject_prepare, block_release;
static size_t fail_at;
static bool fail_before;
static entelea_result_t (*commit_record)(void *context, size_t index);

/* 两种故障分别发生在推进两份提交点之前和之后。 */
static entelea_result_t commit_fault(void *context, size_t index)
{
	entelea_result_t rc;

	if (index == fail_at && fail_before)
		return ENTELEA_E_IO;
	rc = commit_record(context, index);
	return !rc && index == fail_at ? ENTELEA_E_IO : rc;
}

static entelea_result_t sample_clock(void *context, entelea_instant_t *now,
				     struct entelea_timebase *current)
{
	const struct lab *state = context;

	*now = state->fixture.current.now;
	*current = mapping;
	return ENTELEA_OK;
}

static struct endpoint *endpoint_for(struct entelea_app_ref instance)
{
	size_t i;

	for (i = 0; i < APP_INSTANCES; i++)
		if (nodes[i].manifest.instance.slot == instance.slot)
			return &nodes[i];
	return NULL;
}

/* 两份声明都是同一构建内的原始副本。测试端逐字段核对，不把填充
 * 字节当作签名材料。部署版本和三个摘要另由交付接口独立验证。
 */
static entelea_result_t attest(void *context,
			       const struct entelea_app_manifest *manifest,
			       const struct entelea_principal *caller,
			       struct app_facts *out)
{
	struct endpoint *node = endpoint_for(manifest->instance);
	const struct lab *state = context;
	size_t i;

	(void)caller;
	if (!node)
		return ENTELEA_E_UNAVAILABLE;
	if (node->manifest.count != manifest->count ||
	    node->manifest.need_count != manifest->need_count ||
	    node->manifest.start != manifest->start ||
	    node->manifest.stop != manifest->stop ||
	    node->manifest.model != manifest->model ||
	    node->manifest.shadow != manifest->shadow)
		return ENTELEA_E_INVALID_SIG;
	for (i = 0; i < manifest->count; i++) {
		const struct entelea_app_entry *entry = &manifest->entries[i];
		const struct entelea_app_entry *verified = &node->manifest.entries[i];

		if (!app_same_operation(&entry->operation, &verified->operation) ||
		    strcmp(entry->description, verified->description) ||
		    entry->purpose != verified->purpose ||
		    entry->kind != verified->kind ||
		    entry->tag != verified->tag ||
		    entry->input_size != verified->input_size ||
		    entry->output_size != verified->output_size ||
		    entry->quality != verified->quality ||
		    entry->interval != verified->interval ||
		    entry->cooperative != verified->cooperative)
			return ENTELEA_E_INVALID_SIG;
	}
	for (i = 0; i < manifest->need_count; i++) {
		const struct entelea_app_need *need = &manifest->needs[i];
		const struct entelea_app_need *verified = &node->manifest.needs[i];

		if (!app_same_operation(&need->operation, &verified->operation) ||
		    need->consumer != verified->consumer ||
		    need->provider != verified->provider ||
		    need->purpose != verified->purpose ||
		    need->kind != verified->kind ||
		    need->fallback != verified->fallback)
			return ENTELEA_E_INVALID_SIG;
	}
	*out = (struct app_facts){
		.qualification = state->fixture.qualification,
		.visible = !node->hidden, .publisher = publisher,
		.protection = node->protected, .maintenance = node->maintenance,
		.compatible = !node->incompatible,
	};
	out->qualification.package = node->manifest.package;
	out->qualification.revoked = node->revoked;
	return ENTELEA_OK;
}

static entelea_result_t access_check(void *context,
				      const struct entelea_broker_proposal *proposal,
				      struct app_access_check *out)
{
	const struct lab *state = context;
	const struct entelea_broker_rule *rule =
		&state->table[proposal->request.request_id - 41].rule;

	*out = access_facts[proposal->request.request_id - 41];
	out->parent = rule->parent;
	out->executor = rule->executor;
	return ENTELEA_OK;
}

static entelea_result_t prepare_app(void *context,
				    const struct entelea_broker_job *job)
{
	(void)context;
	(void)job;
	preparations++;
	if (revoke_prepared)
		nodes[0].revoked = true;
	return reject_prepare ? ENTELEA_E_UNAVAILABLE : ENTELEA_OK;
}

/* 只由后端构造带原引用的证据。上报的事实保留到宿主同步落账进度。 */
static void report(uint64_t id, uint64_t sequence, uint32_t kind)
{
	struct app_report *out = &records[id - 41].report;
	const struct entelea_call_target *target = &lab.table[id - 41].rule.target;

	*out = (struct app_report){
		.instance = { target->manager, target->slot, target->generation },
		.evidence = event(id, sequence, kind),
		.output = target->output, .valid = true,
	};
	out->evidence.ref.generation = target->generation;
}

static entelea_result_t launch_app(void *context,
				   const struct entelea_broker_job *job,
				   enum app_dispatch *out)
{
	(void)context;
	launches++;
	records[job->ref.request - 41].attempts++;
	*out = APP_RT_QUEUED;
	return ENTELEA_OK;
}

static entelea_result_t stop_app(void *context,
				 const struct entelea_broker_job *job,
				 enum app_dispatch *out)
{
	(void)context;
	stops++;
	records[job->ref.request - 41].attempts++;
	*out = APP_RT_QUEUED;
	return ENTELEA_OK;
}

static entelea_result_t submit_app(void *context,
				   const struct entelea_broker_job *job,
				   enum app_dispatch *out)
{
	struct observation *record = &records[job->ref.request - 41];
	static const uint8_t references[16] = {
		[7] = 71, [15] = 72,
	};

	(void)context;
	record->attempts++;
	if (refuse_handoff) {
		*out = APP_RT_NOT_SENT;
		return ENTELEA_OK;
	}
	record->retained = true;
	if (job->proposal->flags & ENTELEA_OP_PHYSICAL) {
		if (job->proposal->length != 1 || job->proposal->arguments[0] > 1)
			return ENTELEA_E_INVALID;
		record->executions++;
	}
	if (!job->proposal->scope.purpose) {
		if (job->proposal->length != 16 ||
		    memcmp(job->proposal->arguments, references, 16))
			return ENTELEA_E_INVALID;
		memcpy(record->window, recorded, sizeof(recorded));
	}
	*out = lose_dispatch ? APP_RT_DISPATCH_UNKNOWN : APP_RT_QUEUED;
	return ENTELEA_OK;
}

static entelea_result_t cancel_app(void *context,
				   const struct entelea_broker_ref *ref)
{
	(void)context;
	records[ref->request - 41].cancels++;
	return drop_ack ? ENTELEA_E_IO : ENTELEA_OK;
}

static entelea_result_t query_app(void *context, struct entelea_app_ref instance,
				  struct app_health *out)
{
	struct endpoint *node = endpoint_for(instance);

	(void)context;
	if (!node)
		return ENTELEA_E_STALE;
	*out = node->health;
	return ENTELEA_OK;
}

static entelea_result_t query_call(void *context,
				   const struct entelea_broker_job *job,
				   struct app_report *out)
{
	struct observation *record = &records[job->ref.request - 41];

	(void)context;
	if (delay_query)
		fixture->current.now.ticks = 20;
	if (!record->report.evidence.sequence)
		return ENTELEA_PENDING;
	*out = record->report;
	return ENTELEA_OK;
}

static entelea_result_t ack_call(void *context,
				 const struct entelea_broker_ref *ref)
{
	(void)context;
	if (drop_ack)
		return ENTELEA_E_IO;
	records[ref->request - 41].acks = 1;
	return ENTELEA_OK;
}

static entelea_result_t release_call(void *context,
				     const struct entelea_broker_ref *ref)
{
	(void)context;
	if (block_release)
		return ENTELEA_E_IO;
	records[ref->request - 41].retained = false;
	records[ref->request - 41].releases++;
	return ENTELEA_OK;
}

static entelea_result_t sync_backend(void *context,
				     const struct entelea_broker_progress *progress)
{
	size_t i;

	(void)context;
	for (i = 0; i < progress->count; i++) {
		const struct entelea_broker_position *at = &progress->positions[i];
		struct observation *record = &records[at->ref.request - 41];

		if (record->report.evidence.sequence <= at->sequence)
			record->report = (struct app_report){ 0 };
	}
	return confirm(&test, progress);
}

static entelea_result_t sync_manager(void *context,
				     const struct entelea_broker_progress *progress)
{
	(void)context;
	return entelea_app_manager_recover(&manager, progress);
}

/* 稀疏槽号 52 与第 38 批一致。每个测试提供方独立绑定实际安装包。 */
static void describe(size_t index)
{
	struct endpoint *node = &nodes[index];
	struct entelea_app_manifest *manifest = &node->manifest;

	*manifest = (struct entelea_app_manifest){
		.package = observer_package, .scope_id = 37,
		.instance = { 51, 52 + index, 53 },
		.start = 100, .stop = 101, .count = 1,
		.entries = { {
			.operation = { 54, 2, 61, 63, true },
			.kind = ENTELEA_APP_CALL, .description = "触觉窗口",
			.input_size = 16, .output_size = 1, .cooperative = true,
		} },
	};
	manifest->package.app_id += index;
	node->health = (struct app_health){
		.instance = manifest->instance, .package = manifest->package,
		.until = { 7, 24 }, .timebase = mapping, .isolated = true,
		.bound = true, .handshake = true, .healthy = true,
		.initialized = true,
	};
}

static bool assemble(void)
{
	size_t i;

	CHECK(configure());
	memset(&manager, 0, sizeof(manager));
	memset(&store, 0, sizeof(store));
	memset(nodes, 0, sizeof(nodes));
	memset(records, 0, sizeof(records));
	launches = stops = preparations = 0;
	revoke_prepared = delay_query = refuse_handoff = false;
	memcpy(recorded, (uint8_t[]){ 10, 21, 49, 92 }, sizeof(recorded));
	publisher = true;
	drop_ack = lose_dispatch = reject_prepare = block_release = false;
	for (i = 0; i < 12; i++)
		access_facts[i] = (struct app_access_check){
			.input_valid = true, .isolated = true,
			.reference_valid = true,
		};
	fail_at = SIZE_MAX;
	fail_before = false;
	commit_record = fixture->journal.commit;
	fixture->journal.commit = commit_fault;
	for (i = 0; i < APP_INSTANCES; i++)
		describe(i);
	config = (struct entelea_app_config){
		.generation = 51, .slots = APP_CALLS, .store = &store,
		.upstream = lab.ports,
		.ports = {
			.version = APP_PORT_VERSION, .cooperative = true,
			.sample = sample_clock, .attest = attest,
			.access = access_check, .prepare = prepare_app,
			.start = launch_app, .stop = stop_app, .submit = submit_app,
			.cancel = cancel_app, .query = query_app,
			.query_request = query_call, .ack_request = ack_call,
			.release = release_call, .sync = sync_backend,
		},
	};
	test.config.storage.runtime = &manager.adapter;
	test.config.sync = sync_manager;
	return true;
}

/*
 * 测试 App 在交接后另一步计算窗口极差。首尾相同的窗口也能有非零
 * 极差。这里只验证读到哪个窗口，不把规则当作真实的滑动估计器。
 */
static inline bool run_observer(void)
{
	struct observation *record = &records[0];
	uint8_t low = 100, high = 0;
	size_t i;

	CHECK(record->attempts == 1 && !record->executions);
	CHECK(fixture->current.now.ticks < 20);
	record->executions++;
	for (i = 0; i < sizeof(record->window); i++) {
		if (record->window[i] < low)
			low = record->window[i];
		if (record->window[i] > high)
			high = record->window[i];
	}
	report(41, 1, ENTELEA_RESULT);
	record->report.evidence.length = 1;
	record->report.evidence.data[0] = (uint8_t)(high - low);
	return true;
}

static inline bool connect_manager(void)
{
	CHECK(!entelea_app_manager_open(&manager, &config));
	CHECK(!entelea_host_runtime_start(runtime, &test.config));
	return true;
}

static inline bool publish(size_t index)
{
	CHECK(!entelea_app_manager_publish(&manager, &nodes[index].manifest,
					    &fixture->context));
	return true;
}

static inline entelea_result_t advance(void)
{
	return entelea_host_runtime_step_broker(runtime);
}

static inline struct entelea_broker_proposal
command_for(size_t index, uint64_t id, uint32_t kind, uint64_t flags)
{
	struct entelea_broker_proposal proposal = make_proposal(id, kind, flags);
	const struct entelea_app_manifest *manifest = &nodes[index].manifest;

	proposal.target.app = manifest->package.app_id;
	proposal.target.slot = manifest->instance.slot;
	proposal.target.generation = manifest->instance.generation;
	if (kind == ENTELEA_ACTION_SYSTEM_OPERATION && !proposal.cancel_id)
		proposal.target.operation = flags & ENTELEA_OP_STOP ?
					    manifest->stop : manifest->start;
	return proposal;
}

static inline bool enqueue(const struct entelea_broker_proposal *proposal,
			    struct entelea_broker_ticket *ticket)
{
	CHECK(issue(proposal));
	CHECK(!entelea_host_runtime_enqueue(runtime, &fixture->context,
					    proposal, ticket));
	return true;
}

/* 步进返回与取票结果分别检查，防止把执行端故障当作受理前拒绝。 */
static inline bool take(struct entelea_broker_ticket ticket,
			 entelea_result_t expected)
{
	struct entelea_admission admission = { .receipt.request_id = 1234 };
	entelea_result_t rc = entelea_host_runtime_take(runtime, &fixture->context,
							ticket, &admission);

	if (rc != expected)
		fprintf(stderr, "take %d expected %d\n", rc, expected);
	CHECK(rc == expected);
	if (rc)
		CHECK(admission.receipt.request_id == 1234);
	return true;
}

static inline bool send(struct entelea_broker_proposal proposal,
			 entelea_result_t step_result, entelea_result_t decision)
{
	struct entelea_broker_ticket ticket;
	entelea_result_t rc;

	CHECK(enqueue(&proposal, &ticket));
	rc = advance();
	if (rc != step_result)
		fprintf(stderr, "request %llu step %d expected %d\n",
			(unsigned long long)proposal.request.request_id,
			rc, step_result);
	CHECK(rc == step_result);
	CHECK(take(ticket, decision));
	return true;
}

static inline bool settle(uint64_t id)
{
	report(id, 1, ENTELEA_RESULT);
	CHECK(!advance());
	report(id, 2, ENTELEA_CLEANED);
	CHECK(!advance());
	CHECK(records[id - 41].acks == 1 && records[id - 41].releases == 1);
	return true;
}

static inline bool start_node(size_t index, uint64_t id)
{
	CHECK(publish(index));
	CHECK(send(command_for(index, id, 3, 0), 0, 0));
	CHECK(!entelea_app_manager_step(&manager));
	CHECK(settle(id));
	return true;
}

static inline bool ready(void)
{
	CHECK(assemble() && connect_manager() && start_node(0, 50));
	return true;
}

#endif /* ENTELEA_MANAGED_FIXTURE_H */
