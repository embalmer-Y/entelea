/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_request.h>
#include <entelea/app_discovery.h>

#include <discovery_fixture.h>

/* 这些编号只在本组离线定义中有效。实际语义由宿主独立核实。 */
enum {
	TACTILE_WINDOW = 61,	/* 指定触点顺序、压力单位和采样时基 */
	REVERSED_WINDOW = 62,	/* 形状相同，触点顺序相反 */
	SLIP_INDICATION = 63,	/* 同一对象和窗口，越高表示滑动迹象越强 */
	SIGNAL_QUALITY = 64,	/* 越高表示测量越可靠 */
};

struct fixture {
	struct entelea_identity_channel channel;
	struct entelea_identity_binding identity;
	struct entelea_delivery_qualification qualification;
	struct entelea_app_binding verified;
	struct entelea_app_runtime runtime;
	struct entelea_app_context context;
	struct entelea_app_registry registry;
	struct entelea_app_query query;
};

/* 可信装配与请求分别给出预期值。装配含内部指针，准备后不得移动。 */
static void prepare(struct fixture *fixture)
{
	*fixture = (struct fixture){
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
		.verified = {
			.package = observer_package,
			.instance = { 51, 52, 53 },
			.operation = {
				.operation_id = 54,
				.interface_version = 2,
				.input_binding = TACTILE_WINDOW,
				.output_binding = SLIP_INDICATION,
				.read_only = true,
			},
			.scope_id = 37,
		},
		.runtime = {
			.ready = true,
			.healthy_until = boundary,
			.timebase = mapping,
		},
		.context = {
			.runtime = &fixture->runtime,
			.qualification = &fixture->qualification,
			.now = before,
			.current = &mapping,
		},
		.query = {
			.target_kind = ENTELEA_ACTION_APP_OPERATION,
			.app_id = 41,
			.operation = {
				.operation_id = 54,
				.interface_version = 2,
				.input_binding = TACTILE_WINDOW,
				.output_binding = SLIP_INDICATION,
				.read_only = true,
			},
		},
	};
	/* 基准场景两份证据相同，后续可以只替换其中一份。 */
	fixture->runtime.active = fixture->verified;
}

static bool enroll(struct fixture *fixture, entelea_result_t expected)
{
	unsigned char saved[sizeof(fixture->registry)];
	bool registered = fixture->registry.registered;

	memcpy(saved, &fixture->registry, sizeof(saved));
	CHECK(entelea_app_register(&fixture->registry, &fixture->verified,
				   &fixture->context) ==
	      expected);
	if (registered || expected != ENTELEA_OK)
		CHECK(!memcmp(saved, &fixture->registry, sizeof(saved)));
	else
		CHECK(fixture->registry.registered);
	return true;
}

/* 逐字节检查失败保持。成功时按字段检查，避免比较结构体填充。 */
static bool lookup(const struct fixture *fixture, entelea_result_t expected)
{
	struct entelea_app_match out;
	unsigned char saved[sizeof(out)];
	unsigned char registry[sizeof(fixture->registry)];

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	memcpy(registry, &fixture->registry, sizeof(registry));
	CHECK(entelea_app_resolve(&fixture->registry, &fixture->query,
				  &fixture->channel,
				  &fixture->identity, &fixture->context,
				  &out) == expected);
	CHECK(!memcmp(registry, &fixture->registry, sizeof(registry)));
	if (expected != ENTELEA_OK) {
		CHECK(!memcmp(saved, &out, sizeof(out)));
		return true;
	}

	CHECK(out.caller.device_id == observer_client.device_id);
	CHECK(out.caller.subject_id == 31 && out.caller.instance_id == 32);
	CHECK(out.caller.generation == 33 && out.caller.scope_id == 37);
	CHECK(out.caller.credential_revision == 34);
	CHECK(out.caller.security_revision == 35);
	CHECK(out.caller.revocation_epoch == 36);
	CHECK(out.target.instance.manager_generation == 51);
	CHECK(out.target.instance.slot == 52);
	CHECK(out.target.instance.generation ==
	      fixture->runtime.active.instance.generation);
	CHECK(out.target.package.app_id == 41);
	CHECK(out.target.package.version == 42);
	CHECK(out.target.package.slot == 46);
	CHECK(out.target.package.generation == 47);
	CHECK(out.target.operation.operation_id == 54);
	CHECK(out.target.operation.interface_version == 2);
	CHECK(out.target.operation.input_binding == TACTILE_WINDOW);
	CHECK(out.target.operation.output_binding == SLIP_INDICATION);
	CHECK(out.target.operation.read_only && out.target.scope_id == 37);
	return true;
}

static bool check_arguments(void)
{
	struct fixture fixture;
	struct entelea_app_match out;

	prepare(&fixture);
	CHECK(entelea_app_register(NULL, &fixture.verified, &fixture.context) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_register(&fixture.registry, NULL, &fixture.context) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_register(&fixture.registry, &fixture.verified,
				   NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(NULL, &fixture.query, &fixture.channel,
				  &fixture.identity,
				  &fixture.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&fixture.registry, NULL,
				  &fixture.channel, &fixture.identity,
				  &fixture.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&fixture.registry, &fixture.query,
				  NULL, &fixture.identity,
				  &fixture.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&fixture.registry, &fixture.query,
				  &fixture.channel, NULL,
				  &fixture.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&fixture.registry, &fixture.query,
				  &fixture.channel,
				  &fixture.identity, NULL, &out) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&fixture.registry, &fixture.query,
				  &fixture.channel,
				  &fixture.identity, &fixture.context, NULL) ==
	      ENTELEA_E_INVALID);
	fixture.context.runtime = NULL;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID) &&
	      lookup(&fixture, ENTELEA_E_INVALID));
	fixture.context.runtime = &fixture.runtime;
	fixture.context.qualification = NULL;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID) &&
	      lookup(&fixture, ENTELEA_E_INVALID));
	return true;
}

static bool check_registration(void)
{
	struct fixture fixture;

	prepare(&fixture);
	CHECK(lookup(&fixture, ENTELEA_E_UNAVAILABLE));
	fixture.qualification.granted = false;
	CHECK(enroll(&fixture, ENTELEA_E_PERM));
	fixture.qualification.granted = true;
	fixture.runtime.ready = false;
	CHECK(enroll(&fixture, ENTELEA_E_UNAVAILABLE));
	fixture.runtime.ready = true;
	fixture.verified.instance.generation = 0;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID));
	fixture.verified.instance.generation = 53;
	fixture.verified.scope_id = 0;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID));
	fixture.verified.scope_id = 37;
	fixture.verified.operation.output_binding = SIGNAL_QUALITY;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID));
	fixture.verified.operation.output_binding = SLIP_INDICATION;
	fixture.verified.operation.read_only = false;
	CHECK(enroll(&fixture, ENTELEA_E_PERM));
	fixture.verified.operation.read_only = true;
	CHECK(enroll(&fixture, ENTELEA_OK) && enroll(&fixture, ENTELEA_OK));

	/* 登记后修改原缓冲区不能改变登记，也不能借重复登记改绑。 */
	fixture.verified.operation.output_binding = SIGNAL_QUALITY;
	CHECK(lookup(&fixture, ENTELEA_OK) &&
	      enroll(&fixture, ENTELEA_E_CONFLICT));
	fixture.verified = fixture.runtime.active;
	fixture.verified.scope_id++;
	CHECK(enroll(&fixture, ENTELEA_E_CONFLICT));
	fixture.verified.scope_id = 0;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID));
	fixture.verified = fixture.runtime.active;
	fixture.verified.operation.output_binding = 0;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID));
	fixture.verified = fixture.runtime.active;
	fixture.verified.instance.slot = 0;
	CHECK(enroll(&fixture, ENTELEA_E_INVALID));
	fixture.verified = fixture.runtime.active;
	fixture.verified.instance.generation++;
	CHECK(enroll(&fixture, ENTELEA_E_STALE));

	/* 即使新的载荷也已获资格，不能借同一实例沿用先前的登记。 */
	fixture.runtime.active.package.payload.bytes[4] ^= 1;
	fixture.verified = fixture.runtime.active;
	fixture.qualification.package = fixture.verified.package;
	CHECK(enroll(&fixture, ENTELEA_E_CONFLICT));
	CHECK(lookup(&fixture, ENTELEA_E_INVALID_SIG));
	return true;
}

static bool check_caller(void)
{
	struct fixture fixture;

	prepare(&fixture);
	CHECK(enroll(&fixture, ENTELEA_OK));
	fixture.query.identity_supplied = true;
	CHECK(lookup(&fixture, ENTELEA_E_PERM));
	fixture.query.identity_supplied = false;
	fixture.identity.principal.subject_id++;
	CHECK(lookup(&fixture, ENTELEA_E_PERM));
	fixture.identity.principal = observer_client;
	fixture.identity.principal.revocation_epoch++;
	CHECK(lookup(&fixture, ENTELEA_E_STALE));
	fixture.identity.principal = observer_client;

	/* 凭据与当前登记互相匹配，仍不能跨设备或越范围查目标。 */
	fixture.channel.authenticated.device_id++;
	fixture.identity.principal = fixture.channel.authenticated;
	CHECK(lookup(&fixture, ENTELEA_E_PERM));
	fixture.channel.authenticated = observer_client;
	fixture.channel.authenticated.scope_id++;
	fixture.identity.principal = fixture.channel.authenticated;
	CHECK(lookup(&fixture, ENTELEA_E_PERM));
	return true;
}

static bool check_meaning(void)
{
	/* 只比较引用。两个离线样例分数相同，未实际调用估计器。 */
	const struct {
		uint64_t binding;
		double score;
	} slip = { SLIP_INDICATION, 0.82 }, quality = { SIGNAL_QUALITY, 0.82 };
	struct fixture fixture;

	prepare(&fixture);
	CHECK(enroll(&fixture, ENTELEA_OK));
	CHECK(slip.score == quality.score);
	fixture.query.operation.output_binding = slip.binding;
	CHECK(lookup(&fixture, ENTELEA_OK));
	fixture.query.operation.output_binding = quality.binding;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	fixture.query.operation.output_binding = slip.binding;
	fixture.query.operation.input_binding = REVERSED_WINDOW;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	fixture.query.operation.input_binding = TACTILE_WINDOW;

	/* 即使查询与旧登记一致，每次也要查实际端点的含义。 */
	fixture.runtime.active.operation.output_binding = quality.binding;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	fixture.runtime.active.operation = fixture.verified.operation;
	fixture.runtime.active.operation.input_binding = REVERSED_WINDOW;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	fixture.runtime.active.operation.input_binding = 0;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	fixture.runtime.active.operation = fixture.verified.operation;
	fixture.runtime.active.operation.read_only = false;
	CHECK(lookup(&fixture, ENTELEA_E_PERM));
	return true;
}

static bool check_target(void)
{
	struct fixture fixture;
	struct entelea_app_query *query = &fixture.query;

	prepare(&fixture);
	CHECK(enroll(&fixture, ENTELEA_OK));
	query->target_kind = ENTELEA_ACTION_PLATFORM_OPERATION;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	query->target_kind = ENTELEA_ACTION_SYSTEM_OPERATION;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	query->target_kind = ENTELEA_ACTION_APP_OPERATION;
	query->app_id = 0;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	query->app_id = 42;
	CHECK(lookup(&fixture, ENTELEA_E_UNSUPPORTED));
	query->app_id = 41;
	query->operation.operation_id = 0;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	query->operation.operation_id = 55;
	CHECK(lookup(&fixture, ENTELEA_E_UNSUPPORTED));
	query->operation.operation_id = 54;
	query->operation.interface_version = 42;
	CHECK(lookup(&fixture, ENTELEA_E_UNSUPPORTED));
	query->operation.interface_version = 0;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	query->operation.interface_version = 2;
	query->operation.read_only = false;
	CHECK(lookup(&fixture, ENTELEA_E_PERM));
	query->operation.read_only = true;

	fixture.runtime.active.scope_id++;
	CHECK(lookup(&fixture, ENTELEA_E_PERM));
	fixture.runtime.active.scope_id = 0;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	fixture.runtime.active = fixture.verified;
	fixture.runtime.active.package.archive.bytes[31] ^= 1;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID_SIG));
	fixture.runtime.active = fixture.verified;
	fixture.qualification.revoked = true;
	CHECK(lookup(&fixture, ENTELEA_E_STALE) &&
	      enroll(&fixture, ENTELEA_E_STALE));
	fixture.qualification.revoked = false;
	fixture.runtime.ready = false;
	CHECK(lookup(&fixture, ENTELEA_E_UNAVAILABLE));
	return true;
}

static bool check_generations(void)
{
	struct fixture fixture;
	struct entelea_app_ref *requested = &fixture.query.instance;
	struct entelea_app_ref *active = &fixture.runtime.active.instance;
	uint64_t *fields[] = {
		&requested->manager_generation, &requested->slot,
		&requested->generation,
	};
	size_t i;

	prepare(&fixture);
	CHECK(enroll(&fixture, ENTELEA_OK) && lookup(&fixture, ENTELEA_OK));
	/* 仅指定代际也不能当作未指定目标。 */
	requested->generation = active->generation;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	*requested = *active;
	CHECK(lookup(&fixture, ENTELEA_OK));
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		*fields[i] += UINT64_C(1) << 32;
		CHECK(lookup(&fixture, ENTELEA_E_STALE));
		*fields[i] = 0;
		CHECK(lookup(&fixture, ENTELEA_E_INVALID));
		*requested = *active;
	}

	/* 旧登记遇到实际换代，即使没有指定目标也不得自动切换。 */
	fixture.query.instance = (struct entelea_app_ref){ 0 };
	active->generation = UINT64_MAX;
	CHECK(lookup(&fixture, ENTELEA_E_STALE));
	active->generation = 0;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));

	/* 新一轮登记后，新查找可用，带旧引用的复核必须拒绝。 */
	prepare(&fixture);
	*requested = *active;
	active->generation = UINT64_MAX;
	fixture.verified.instance = *active;
	CHECK(enroll(&fixture, ENTELEA_OK) &&
	      lookup(&fixture, ENTELEA_E_STALE));
	*requested = *active;
	CHECK(lookup(&fixture, ENTELEA_OK));
	return true;
}

static bool check_expiry(void)
{
	struct fixture fixture;
	struct entelea_timebase current = mapping;

	prepare(&fixture);
	CHECK(enroll(&fixture, ENTELEA_OK) && lookup(&fixture, ENTELEA_OK));
	fixture.context.now = boundary;
	CHECK(lookup(&fixture, ENTELEA_E_UNAVAILABLE));
	CHECK(enroll(&fixture, ENTELEA_E_UNAVAILABLE));
	/* 刷新健康证明不延长包资格，续期包资格也不能代替换证。 */
	fixture.runtime.healthy_until.ticks = 40;
	CHECK(lookup(&fixture, ENTELEA_OK));
	fixture.context.now.ticks = 25;
	CHECK(lookup(&fixture, ENTELEA_E_STALE));
	fixture.qualification.expires.ticks = 35;
	CHECK(lookup(&fixture, ENTELEA_OK));
	fixture.context.now.ticks = 30;
	CHECK(lookup(&fixture, ENTELEA_E_STALE));

	prepare(&fixture);
	CHECK(enroll(&fixture, ENTELEA_OK));
	fixture.context.current = NULL;
	CHECK(lookup(&fixture, ENTELEA_E_UNAVAILABLE));
	fixture.context.current = &current;
	current.valid = false;
	CHECK(lookup(&fixture, ENTELEA_E_STALE));
	current = mapping;
	fixture.qualification.timebase.epoch++;
	CHECK(lookup(&fixture, ENTELEA_E_STALE));
	fixture.qualification.timebase = mapping;
	fixture.runtime.timebase.epoch++;
	CHECK(lookup(&fixture, ENTELEA_E_STALE));
	fixture.runtime.timebase = mapping;
	fixture.runtime.healthy_until.clock_id++;
	CHECK(lookup(&fixture, ENTELEA_E_INVALID));
	return true;
}

int main(void)
{
	if (!check_arguments() || !check_registration() || !check_caller() ||
	    !check_meaning() || !check_target() || !check_generations() ||
	    !check_expiry())
		return 1;
	return 0;
}
