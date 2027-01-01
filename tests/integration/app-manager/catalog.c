/* SPDX-License-Identifier: Apache-2.0 */
#include "managed_fixture.h"

static bool binding(void)
{
	struct entelea_app_config invalid;
	struct entelea_app_manifest candidate;
	struct entelea_broker_runtime partial;

	CHECK(assemble());
	invalid = config;
	invalid.ports.cancel = NULL;
	CHECK(entelea_app_manager_open(&manager, &invalid) == ENTELEA_E_UNAVAILABLE);
	invalid = config;
	invalid.ports.version++;
	CHECK(entelea_app_manager_open(&manager, &invalid) == ENTELEA_E_UNSUPPORTED);
	invalid = config;
	invalid.ports.query_request = NULL;
	CHECK(entelea_app_manager_open(&manager, &invalid) == ENTELEA_E_UNAVAILABLE);
	store.queued = APP_EVENTS + 1;
	CHECK(entelea_app_manager_open(&manager, &config) == ENTELEA_E_CORRUPT);
	store.queued = 0;
	store.generation = UINT64_MAX;
	CHECK(entelea_app_manager_open(&manager, &config) == ENTELEA_E_RANGE);
	store.generation = 0;
	CHECK(!manager.active && !store.generation);
	CHECK(!entelea_app_manager_open(&manager, &config));
	partial = manager.adapter;
	partial.reserve = NULL;
	test.config.storage.runtime = &partial;
	CHECK(entelea_host_runtime_start(runtime, &test.config) ==
	      ENTELEA_E_UNAVAILABLE);
	test.config.storage.runtime = &manager.adapter;
	CHECK(!entelea_host_runtime_start(runtime, &test.config));

	candidate = nodes[0].manifest;
	candidate.entries[0].description[0] = (char)0xc0;
	CHECK(entelea_app_manager_publish(&manager, &candidate,
					   &fixture->context) == ENTELEA_E_INVALID);
	candidate = nodes[0].manifest;
	candidate.package.manifest.bytes[0]++;
	CHECK(entelea_app_manager_publish(&manager, &candidate,
					   &fixture->context) ==
	      ENTELEA_E_INVALID_SIG);
	candidate = nodes[0].manifest;
	candidate.entries[0].operation.output_binding++;
	CHECK(entelea_app_manager_publish(&manager, &candidate,
					   &fixture->context) ==
	      ENTELEA_E_INVALID_SIG);
	publisher = false;
	CHECK(entelea_app_manager_publish(&manager, &nodes[0].manifest,
					   &fixture->context) == ENTELEA_E_PERM);
	CHECK(!store.revision && !preparations);
	publisher = true;
	CHECK(publish(0));
	CHECK(!entelea_host_runtime_close(runtime));
	CHECK(!entelea_app_manager_close(&manager));
	CHECK(!entelea_app_manager_close(&manager));
	CHECK(entelea_app_manager_open(&manager, &config) == ENTELEA_E_STALE);
	return true;
}

static bool pages(void)
{
	struct entelea_app_search query = {
		.kind = ENTELEA_APP_CALL, .limit = 2,
		.bytes = sizeof(struct entelea_app_item) - 1,
	};
	struct entelea_app_page page = { .revision = 777 };
	size_t i;

	CHECK(assemble() && connect_manager());
	for (i = 0; i < 3; i++) {
		nodes[i].manifest.entries[0].tag = i + 1;
		CHECK(publish(i));
	}
	CHECK(entelea_app_manager_discover(&manager, &fixture->context,
					   &query, &page) == ENTELEA_E_NOMEM);
	CHECK(page.revision == 777);
	query.bytes++;
	CHECK(!entelea_app_manager_discover(&manager, &fixture->context,
					     &query, &page));
	CHECK(page.count == 1 && page.next == 1 && page.items[0].app_id == 41);
	query.cursor = page.next;
	query.revision = page.revision;
	fixture->identity.revoked = true;
	CHECK(entelea_app_manager_discover(&manager, &fixture->context,
					   &query, &page) == ENTELEA_E_STALE);
	fixture->identity.revoked = false;
	nodes[1].hidden = true;
	CHECK(!entelea_app_manager_discover(&manager, &fixture->context,
					     &query, &page));
	CHECK(page.count == 1 && page.items[0].app_id == 43 && !page.next);
	CHECK(publish(3));
	CHECK(entelea_app_manager_discover(&manager, &fixture->context,
					   &query, &page) == ENTELEA_E_STALE);
	query.revision = query.cursor = 0;
	query.tag = 3;
	CHECK(!entelea_app_manager_discover(&manager, &fixture->context,
					     &query, &page));
	CHECK(page.count == 1 && page.items[0].entry.operation.operation_id == 54);
	return true;
}

static bool lifecycle(void)
{
	struct entelea_app_ref instance;
	struct entelea_app_status status;
	struct entelea_broker_ticket ticket;
	struct entelea_broker_proposal proposal;

	CHECK(assemble() && connect_manager());
	nodes[0].protected = nodes[0].maintenance = true;
	nodes[0].manifest.model = 9;
	instance = nodes[0].manifest.instance;
	CHECK(publish(0));
	CHECK(send(command_for(0, 50, 3, 0), 0, 0));
	nodes[0].health.handshake = false;
	CHECK(entelea_app_manager_step(&manager) == ENTELEA_E_UNAVAILABLE);
	CHECK(!entelea_app_manager_inspect(&manager, &fixture->context,
					    instance, &status));
	CHECK(status.state == ENTELEA_APP_UNKNOWN && !status.available);
	nodes[0].health.handshake = true;
	nodes[0].health.initialized = false;
	CHECK(entelea_app_manager_step(&manager) == ENTELEA_E_UNAVAILABLE);
	nodes[0].health.initialized = true;
	nodes[0].health.package.payload.bytes[0]++;
	CHECK(entelea_app_manager_step(&manager) == ENTELEA_E_INVALID_SIG);
	nodes[0].health.package = observer_package;
	CHECK(!entelea_app_manager_step(&manager) && settle(50));

	nodes[0].health.until.ticks = 13;
	CHECK(!entelea_app_manager_step(&manager));
	fixture->current.now.ticks = 13;
	CHECK(!entelea_app_manager_inspect(&manager, &fixture->context,
					    instance, &status));
	CHECK(!status.available && status.reason == ENTELEA_E_UNAVAILABLE);
	nodes[0].health.until.ticks = 21;
	CHECK(!entelea_app_manager_step(&manager));

	nodes[0].maintenance = false;
	proposal = command_for(0, 42, 3, ENTELEA_OP_STOP);
	CHECK(send(proposal, ENTELEA_E_PERM, ENTELEA_E_PERM));
	CHECK(!stops);
	CHECK(!entelea_broker_decode(message, sizeof(message), &proposal));
	CHECK(send(proposal, 0, 0) && run_observer() && !advance());
	report(41, 2, ENTELEA_CLEANED);
	CHECK(!advance());
	CHECK(entelea_app_manager_close(&manager) == ENTELEA_E_BUSY);

	/* 关入口后仍须允许独立获准的维护停止完成排空。 */
	nodes[0].maintenance = true;
	proposal = command_for(0, 43, 3, ENTELEA_OP_STOP | ENTELEA_OP_PROTECTED);
	CHECK(enqueue(&proposal, &ticket));
	lab.table[2].rule.maintenance = true;
	CHECK(!advance() && take(ticket, 0) && stops == 1);
	nodes[0].health.terminated = true;
	CHECK(entelea_app_manager_step(&manager) == ENTELEA_E_BUSY);
	CHECK(entelea_app_manager_close(&manager) == ENTELEA_E_BUSY);
	nodes[0].health.cleaned = true;
	CHECK(!entelea_app_manager_step(&manager) && settle(43));
	CHECK(!entelea_host_runtime_close(runtime));
	CHECK(!entelea_app_manager_close(&manager));
	return true;
}

static bool cold_switch(void)
{
	struct entelea_app_manifest *manifest;
	struct entelea_app_status status;
	struct entelea_app_ref old;

	CHECK(ready());
	manifest = &nodes[0].manifest;
	old = manifest->instance;
	manifest->instance.generation++;
	CHECK(entelea_app_manager_publish(&manager, manifest,
					   &fixture->context) == ENTELEA_E_BUSY);
	nodes[0].health.terminated = true;
	nodes[0].health.cleaned = true;
	CHECK(!entelea_app_manager_step(&manager));
	CHECK(!entelea_app_manager_inspect(&manager, &fixture->context,
					    old, &status));
	CHECK(status.state == ENTELEA_APP_FAILED);
	CHECK(publish(0));
	CHECK(entelea_app_manager_inspect(&manager, &fixture->context,
					  old, &status) == ENTELEA_E_STALE);
	CHECK(send(command_for(0, 44, 3, 0), 0, 0));
	CHECK(entelea_app_manager_step(&manager) == ENTELEA_E_STALE);
	nodes[0].health.instance = manifest->instance;
	nodes[0].health.terminated = nodes[0].health.cleaned = false;
	CHECK(!entelea_app_manager_step(&manager));
	CHECK(!entelea_app_manager_inspect(&manager, &fixture->context,
					    manifest->instance, &status));
	CHECK(status.available);
	return true;
}

/* A 可播录音，朗读额外需要合成器。录音不因任一合成器消失而失效。 */
static bool dependencies(void)
{
	struct entelea_app_manifest *reader;
	struct entelea_app_change change = {
		.search = { .kind = ENTELEA_APP_CALL, .limit = 4, .bytes = SIZE_MAX },
	};
	struct entelea_app_page page;
	struct entelea_app_need *need;

	CHECK(assemble() && connect_manager());
	reader = &nodes[0].manifest;
	reader->count = 2;
	reader->entries[0].operation.operation_id = 70;
	reader->entries[1] = reader->entries[0];
	reader->entries[1].operation.operation_id = 71;
	reader->need_count = 2;
	need = &reader->needs[0];
	*need = (struct entelea_app_need){
		.consumer = 70, .kind = ENTELEA_APP_CALL,
		.operation = nodes[1].manifest.entries[0].operation,
	};
	reader->needs[1] = *need;
	reader->needs[1].kind = ENTELEA_APP_STREAM;
	reader->needs[1].operation.operation_id = 99;
	reader->needs[1].fallback = 123;
	CHECK(start_node(0, 50) && start_node(1, 49) && start_node(2, 48));
	CHECK(!entelea_app_manager_discover(&manager, &fixture->context,
					     &change.search, &page));
	CHECK(page.count == 4 && !page.items[0].reason);
	CHECK(page.items[0].providers[0].slot == 53 && page.items[0].degraded);
	change.instance = nodes[1].manifest.instance;
	CHECK(!entelea_app_manager_impact(&manager, &fixture->context,
					   &change, &page));
	CHECK(page.count == 2 && page.items[0].providers[0].slot == 54);
	/* 普通合成器被受保护的巡检依赖，替换或停止也须独立维护许可。 */
	nodes[0].protected = true;
	CHECK(send(command_for(1, 44, 3, ENTELEA_OP_STOP),
		   ENTELEA_E_PERM, ENTELEA_E_PERM));
	CHECK(!stops);
	nodes[1].revoked = true;
	nodes[2].incompatible = true;
	CHECK(!entelea_app_manager_discover(&manager, &fixture->context,
					     &change.search, &page));
	CHECK(page.count == 2 && page.items[0].reason == ENTELEA_E_UNAVAILABLE);
	CHECK(!page.items[1].reason);
	CHECK(launches == 3 && !records[0].attempts);
	return true;
}

static bool startup_cycle(void)
{
	size_t i;

	CHECK(assemble() && connect_manager());
	for (i = 0; i < 2; i++) {
		struct entelea_app_manifest *manifest = &nodes[i].manifest;

		manifest->need_count = 1;
		manifest->needs[0] = (struct entelea_app_need){
			.provider = nodes[1 - i].manifest.package.app_id,
			.kind = ENTELEA_APP_CALL,
			.operation = manifest->entries[0].operation,
		};
		CHECK(publish(i));
	}
	CHECK(send(command_for(0, 41, 3, 0), ENTELEA_E_STATE, ENTELEA_E_STATE));
	CHECK(!launches && !preparations);
	return true;
}

int main(void)
{
	if (!binding() || !pages() || !lifecycle() || !cold_switch() ||
	    !dependencies() || !startup_cycle())
		return 1;
	puts("PASS: App contracts, filtered pages, signatures and version changes");
	puts("PASS: Protected management, health, cleanup and cold switch");
	puts("PASS: Dependency alternatives, partial service and startup cycles");
	return 0;
}
