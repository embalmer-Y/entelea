/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_BROKER_FIXTURE_H
#define ENTELEA_TEST_BROKER_FIXTURE_H

#include <admission_fixture.h>
#include <entelea/broker.h>

/*
 * 把登记表、当前实例、交付资格和请求放在不同对象中。这样测试只改
 * 其中一处时，另一处仍保留原值，可以发现过期登记或错误继承的授权。
 * context 借用这些对象，storage 借用 journal，journal 再引用 medium。
 * 初始化后必须一直使用原地址，不能整体复制到新的夹具中。
 */
struct fixture {
	struct test_medium medium;
	struct entelea_journal journal;
	struct entelea_broker_storage storage;
	struct entelea_broker broker;
	struct entelea_identity_channel channel;
	struct entelea_identity_binding identity;
	struct entelea_delivery_qualification qualification;
	struct entelea_app_runtime runtime;
	struct entelea_app_registry registry;
	struct entelea_app_context current;
	struct entelea_broker_policy policy;
	struct entelea_broker_approval approval;
	struct entelea_broker_context context;
	struct entelea_action_envelope call;
};

static const struct entelea_resource_grant grant = {
	.resources = {
		{ ENTELEA_RESOURCE_WINDOW, ENTELEA_ACCESS_READ, 72, 73 },
		{ ENTELEA_RESOURCE_COMPUTE, ENTELEA_ACCESS_USE, 100, 74 },
	},
	.limit = { 100, 4096 },
};

/* 每个场景从独立的空介质开始。准备后有内部引用，不能移动夹具。 */
static bool prepare_capacity(struct fixture *fixture,
			     size_t slots, size_t records,
			     struct entelea_call_budget capacity)
{
	const struct entelea_app_binding verified = {
		.package = observer_package,
		.instance = { 51, 52, 53 },
		.operation = { 54, 2, 61, 63, true },
		.scope_id = 37,
	};

	*fixture = (struct fixture){
		.storage = {
			.device_id = observer_client.device_id,
			.source_id = 7,
			.slots = slots,
			.capacity = capacity,
			.journal = &fixture->journal,
		},
		.channel = {
			.authenticated = observer_client,
			.expires = { 7, 30 },
			.timebase = mapping,
		},
		.identity = {
			.channel = &fixture->channel,
			.principal = observer_client,
		},
		.qualification = {
			.package = observer_package,
			.granted = true,
			.expires = { 7, 25 },
			.timebase = mapping,
		},
		.runtime = {
			.active = verified,
			.ready = true,
			.healthy_until = { 7, 24 },
			.timebase = mapping,
		},
		.current = {
			.runtime = &fixture->runtime,
			.qualification = &fixture->qualification,
			.now = before,
			.current = &mapping,
		},
		.policy = {
			.principal = observer_client,
			.can_query = true,
			.key_id = 14,
			.profile = 12,
			.profile_epoch = 13,
			.permissions_id = 44,
			.budget_id = 45,
			.manifest = grant,
			.policy = grant,
			.scope = grant,
		},
		.approval = {
			.principal = observer_client,
			.approval = 91, .permit = 92, .active = true,
			.expires = { 7, 23 },
			.timebase = mapping,
		},
		.context = {
			.source_id = 7,
			.channel = &fixture->channel,
			.identity = &fixture->identity,
			.apps = &fixture->registry,
			.current = &fixture->current,
			.requirements = &requirements,
			.policy = &fixture->policy,
			.approval = &fixture->approval,
			.adapter_available = true,
		},
	};
	memcpy(fixture->policy.auth_digest, verified_auth, 32);
	memcpy(fixture->policy.scope_digest, verified_scope, 32);
	memcpy(fixture->approval.call_digest, approved_first, 32);
	fixture->journal = test_journal(&fixture->medium);
	fixture->journal.capacity = records;
	CHECK(entelea_app_register(&fixture->registry, &verified,
				   &fixture->current) ==
	      ENTELEA_OK);
	CHECK(entelea_action_envelope_decode(message, sizeof(message),
					     &fixture->call) == ENTELEA_OK);
	CHECK(entelea_broker_recover(&fixture->broker,
				     &fixture->storage) == ENTELEA_OK);
	return true;
}

#endif /* ENTELEA_TEST_BROKER_FIXTURE_H */
