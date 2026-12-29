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
static void prepare(struct fixture *f)
{
	*f = (struct fixture){
		.channel = {
			.authenticated = observer_client,
			.expires = { 7, 30 },
			.timebase = mapping,
		},
		.identity = {
			.channel = &f->channel,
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
			.runtime = &f->runtime,
			.qualification = &f->qualification,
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
	f->runtime.active = f->verified;
}

static bool enroll(struct fixture *f, entelea_result_t expected)
{
	unsigned char saved[sizeof(f->registry)];
	bool registered = f->registry.registered;

	memcpy(saved, &f->registry, sizeof(saved));
	CHECK(entelea_app_register(&f->registry, &f->verified, &f->context) ==
	      expected);
	if (registered || expected != ENTELEA_OK)
		CHECK(!memcmp(saved, &f->registry, sizeof(saved)));
	else
		CHECK(f->registry.registered);
	return true;
}

/* 逐字节检查失败保持。成功时按字段检查，避免比较结构体填充。 */
static bool lookup(const struct fixture *f, entelea_result_t expected)
{
	struct entelea_app_match out;
	unsigned char saved[sizeof(out)];
	unsigned char registry[sizeof(f->registry)];

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	memcpy(registry, &f->registry, sizeof(registry));
	CHECK(entelea_app_resolve(&f->registry, &f->query, &f->channel,
				  &f->identity, &f->context, &out) == expected);
	CHECK(!memcmp(registry, &f->registry, sizeof(registry)));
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
	      f->runtime.active.instance.generation);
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
	struct fixture f;
	struct entelea_app_match out;

	prepare(&f);
	CHECK(entelea_app_register(NULL, &f.verified, &f.context) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_register(&f.registry, NULL, &f.context) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_register(&f.registry, &f.verified, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(NULL, &f.query, &f.channel, &f.identity,
				  &f.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&f.registry, NULL, &f.channel, &f.identity,
				  &f.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&f.registry, &f.query, NULL, &f.identity,
				  &f.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&f.registry, &f.query, &f.channel, NULL,
				  &f.context, &out) == ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&f.registry, &f.query, &f.channel,
				  &f.identity, NULL, &out) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_app_resolve(&f.registry, &f.query, &f.channel,
				  &f.identity, &f.context, NULL) ==
	      ENTELEA_E_INVALID);
	f.context.runtime = NULL;
	CHECK(enroll(&f, ENTELEA_E_INVALID) && lookup(&f, ENTELEA_E_INVALID));
	f.context.runtime = &f.runtime;
	f.context.qualification = NULL;
	CHECK(enroll(&f, ENTELEA_E_INVALID) && lookup(&f, ENTELEA_E_INVALID));
	return true;
}

static bool check_registration(void)
{
	struct fixture f;

	prepare(&f);
	CHECK(lookup(&f, ENTELEA_E_UNAVAILABLE));
	f.qualification.granted = false;
	CHECK(enroll(&f, ENTELEA_E_PERM));
	f.qualification.granted = true;
	f.runtime.ready = false;
	CHECK(enroll(&f, ENTELEA_E_UNAVAILABLE));
	f.runtime.ready = true;
	f.verified.instance.generation = 0;
	CHECK(enroll(&f, ENTELEA_E_INVALID));
	f.verified.instance.generation = 53;
	f.verified.scope_id = 0;
	CHECK(enroll(&f, ENTELEA_E_INVALID));
	f.verified.scope_id = 37;
	f.verified.operation.output_binding = SIGNAL_QUALITY;
	CHECK(enroll(&f, ENTELEA_E_INVALID));
	f.verified.operation.output_binding = SLIP_INDICATION;
	f.verified.operation.read_only = false;
	CHECK(enroll(&f, ENTELEA_E_PERM));
	f.verified.operation.read_only = true;
	CHECK(enroll(&f, ENTELEA_OK) && enroll(&f, ENTELEA_OK));

	/* 登记后修改原缓冲区不能改变登记，也不能借重复登记改绑。 */
	f.verified.operation.output_binding = SIGNAL_QUALITY;
	CHECK(lookup(&f, ENTELEA_OK) && enroll(&f, ENTELEA_E_CONFLICT));
	f.verified = f.runtime.active;
	f.verified.scope_id++;
	CHECK(enroll(&f, ENTELEA_E_CONFLICT));
	f.verified.scope_id = 0;
	CHECK(enroll(&f, ENTELEA_E_INVALID));
	f.verified = f.runtime.active;
	f.verified.operation.output_binding = 0;
	CHECK(enroll(&f, ENTELEA_E_INVALID));
	f.verified = f.runtime.active;
	f.verified.instance.slot = 0;
	CHECK(enroll(&f, ENTELEA_E_INVALID));
	f.verified = f.runtime.active;
	f.verified.instance.generation++;
	CHECK(enroll(&f, ENTELEA_E_STALE));

	/* 即使新的载荷也已获资格，不能借同一实例沿用先前的登记。 */
	f.runtime.active.package.payload.bytes[4] ^= 1;
	f.verified = f.runtime.active;
	f.qualification.package = f.verified.package;
	CHECK(enroll(&f, ENTELEA_E_CONFLICT));
	CHECK(lookup(&f, ENTELEA_E_INVALID_SIG));
	return true;
}

static bool check_caller(void)
{
	struct fixture f;

	prepare(&f);
	CHECK(enroll(&f, ENTELEA_OK));
	f.query.identity_supplied = true;
	CHECK(lookup(&f, ENTELEA_E_PERM));
	f.query.identity_supplied = false;
	f.identity.principal.subject_id++;
	CHECK(lookup(&f, ENTELEA_E_PERM));
	f.identity.principal = observer_client;
	f.identity.principal.revocation_epoch++;
	CHECK(lookup(&f, ENTELEA_E_STALE));
	f.identity.principal = observer_client;

	/* 凭据与当前登记互相匹配，仍不能跨设备或越范围查目标。 */
	f.channel.authenticated.device_id++;
	f.identity.principal = f.channel.authenticated;
	CHECK(lookup(&f, ENTELEA_E_PERM));
	f.channel.authenticated = observer_client;
	f.channel.authenticated.scope_id++;
	f.identity.principal = f.channel.authenticated;
	CHECK(lookup(&f, ENTELEA_E_PERM));
	return true;
}

static bool check_meaning(void)
{
	/* 只比较引用。两个离线样例分数相同，未实际调用估计器。 */
	const struct {
		uint64_t binding;
		double score;
	} slip = { SLIP_INDICATION, 0.82 }, quality = { SIGNAL_QUALITY, 0.82 };
	struct fixture f;

	prepare(&f);
	CHECK(enroll(&f, ENTELEA_OK));
	CHECK(slip.score == quality.score);
	f.query.operation.output_binding = slip.binding;
	CHECK(lookup(&f, ENTELEA_OK));
	f.query.operation.output_binding = quality.binding;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	f.query.operation.output_binding = slip.binding;
	f.query.operation.input_binding = REVERSED_WINDOW;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	f.query.operation.input_binding = TACTILE_WINDOW;

	/* 即使查询与旧登记一致，每次也要查实际端点的含义。 */
	f.runtime.active.operation.output_binding = quality.binding;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	f.runtime.active.operation = f.verified.operation;
	f.runtime.active.operation.input_binding = REVERSED_WINDOW;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	f.runtime.active.operation.input_binding = 0;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	f.runtime.active.operation = f.verified.operation;
	f.runtime.active.operation.read_only = false;
	CHECK(lookup(&f, ENTELEA_E_PERM));
	return true;
}

static bool check_target(void)
{
	struct fixture f;
	struct entelea_app_query *q = &f.query;

	prepare(&f);
	CHECK(enroll(&f, ENTELEA_OK));
	q->target_kind = ENTELEA_ACTION_PLATFORM_OPERATION;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	q->target_kind = ENTELEA_ACTION_SYSTEM_OPERATION;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	q->target_kind = ENTELEA_ACTION_APP_OPERATION;
	q->app_id = 0;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	q->app_id = 42;
	CHECK(lookup(&f, ENTELEA_E_UNSUPPORTED));
	q->app_id = 41;
	q->operation.operation_id = 0;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	q->operation.operation_id = 55;
	CHECK(lookup(&f, ENTELEA_E_UNSUPPORTED));
	q->operation.operation_id = 54;
	q->operation.interface_version = 42;
	CHECK(lookup(&f, ENTELEA_E_UNSUPPORTED));
	q->operation.interface_version = 0;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	q->operation.interface_version = 2;
	q->operation.read_only = false;
	CHECK(lookup(&f, ENTELEA_E_PERM));
	q->operation.read_only = true;

	f.runtime.active.scope_id++;
	CHECK(lookup(&f, ENTELEA_E_PERM));
	f.runtime.active.scope_id = 0;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	f.runtime.active = f.verified;
	f.runtime.active.package.archive.bytes[31] ^= 1;
	CHECK(lookup(&f, ENTELEA_E_INVALID_SIG));
	f.runtime.active = f.verified;
	f.qualification.revoked = true;
	CHECK(lookup(&f, ENTELEA_E_STALE) && enroll(&f, ENTELEA_E_STALE));
	f.qualification.revoked = false;
	f.runtime.ready = false;
	CHECK(lookup(&f, ENTELEA_E_UNAVAILABLE));
	return true;
}

static bool check_generations(void)
{
	struct fixture f;
	struct entelea_app_ref *requested = &f.query.instance;
	struct entelea_app_ref *active = &f.runtime.active.instance;
	uint64_t *fields[] = {
		&requested->manager_generation, &requested->slot,
		&requested->generation,
	};
	size_t i;

	prepare(&f);
	CHECK(enroll(&f, ENTELEA_OK) && lookup(&f, ENTELEA_OK));
	/* 仅指定代际也不能当作未指定目标。 */
	requested->generation = active->generation;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
	*requested = *active;
	CHECK(lookup(&f, ENTELEA_OK));
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		*fields[i] += UINT64_C(1) << 32;
		CHECK(lookup(&f, ENTELEA_E_STALE));
		*fields[i] = 0;
		CHECK(lookup(&f, ENTELEA_E_INVALID));
		*requested = *active;
	}

	/* 旧登记遇到实际换代，即使没有指定目标也不得自动切换。 */
	f.query.instance = (struct entelea_app_ref){ 0 };
	active->generation = UINT64_MAX;
	CHECK(lookup(&f, ENTELEA_E_STALE));
	active->generation = 0;
	CHECK(lookup(&f, ENTELEA_E_INVALID));

	/* 新一轮登记后，新查找可用，带旧引用的复核必须拒绝。 */
	prepare(&f);
	*requested = *active;
	active->generation = UINT64_MAX;
	f.verified.instance = *active;
	CHECK(enroll(&f, ENTELEA_OK) && lookup(&f, ENTELEA_E_STALE));
	*requested = *active;
	CHECK(lookup(&f, ENTELEA_OK));
	return true;
}

static bool check_expiry(void)
{
	struct fixture f;
	struct entelea_timebase current = mapping;

	prepare(&f);
	CHECK(enroll(&f, ENTELEA_OK) && lookup(&f, ENTELEA_OK));
	f.context.now = boundary;
	CHECK(lookup(&f, ENTELEA_E_UNAVAILABLE));
	CHECK(enroll(&f, ENTELEA_E_UNAVAILABLE));
	/* 刷新健康证明不延长包资格，续期包资格也不能代替换证。 */
	f.runtime.healthy_until.ticks = 40;
	CHECK(lookup(&f, ENTELEA_OK));
	f.context.now.ticks = 25;
	CHECK(lookup(&f, ENTELEA_E_STALE));
	f.qualification.expires.ticks = 35;
	CHECK(lookup(&f, ENTELEA_OK));
	f.context.now.ticks = 30;
	CHECK(lookup(&f, ENTELEA_E_STALE));

	prepare(&f);
	CHECK(enroll(&f, ENTELEA_OK));
	f.context.current = NULL;
	CHECK(lookup(&f, ENTELEA_E_UNAVAILABLE));
	f.context.current = &current;
	current.valid = false;
	CHECK(lookup(&f, ENTELEA_E_STALE));
	current = mapping;
	f.qualification.timebase.epoch++;
	CHECK(lookup(&f, ENTELEA_E_STALE));
	f.qualification.timebase = mapping;
	f.runtime.timebase.epoch++;
	CHECK(lookup(&f, ENTELEA_E_STALE));
	f.runtime.timebase = mapping;
	f.runtime.healthy_until.clock_id++;
	CHECK(lookup(&f, ENTELEA_E_INVALID));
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
