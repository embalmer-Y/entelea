/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TEST_ACTION_FIXTURE_H
#define ENTELEA_TEST_ACTION_FIXTURE_H

#include "broker_internal.h"
#include <broker_fixture.h>

/*
 * 注册目录、许可、执行记录与证据分别存放。只有测试显式签发的调用
 * 才有对应摘要，运行时回调绝不把申请内容直接当作许可。
 */
struct registration {
	struct entelea_broker_rule rule;
	struct entelea_broker_approval approval;
};

/**
 * struct lab - 每个用例重新初始化的离线实验环境
 * @fixture: 独立的通道、只读实例、时钟、双副本介质和被测服务。
 * @extra: 补足原四槽介质到 96 条物理记录，供多事件和重启测试使用。
 * @ports: 暴露给 Broker 的可信回调集合，测试直接控制其外部输入。
 * @table: 测试预先签发的目录和审批快照，按请求号 41～52 选取。
 * @next: 下次轮询可取走的一份外部事实，只交给匹配的请求。
 * @writer: 独立登记的现任写入者，用来模拟服务持有旧代次。
 * @jump: 非零时在轮询期间改变时钟，复现返回时刚好过期的竞态。
 * @calls: 按端口操作编号累计尝试次数，含出错的调用。
 * @executed: 实际接手执行的次数，独立于交接回调是否返回成功。
 * @commits: 已到达逐项提交端口的次数，用于发现撤权后的错误提交。
 * @error: 每种端口的可注入返回码，可模拟工作已发生但回音丢失。
 * @trust: 外部证据验证的返回码，可单独使来源认证失败。
 * @reject: 模拟执行端明确没有接手，未交付还须另报可信证明。
 * @supported: 独立测量确认已有支撑承重。
 * @aligned: 独立测量确认姿态合格，不能只靠承重推断。
 */
struct lab {
	struct fixture fixture;
	struct test_slot extra[92][2];
	struct entelea_broker_runtime ports;
	struct registration table[12];
	struct entelea_broker_evidence next;
	uint64_t writer, jump;
	unsigned int calls[7], executed, commits;
	entelea_result_t error[7], trust;
	bool reject, supported, aligned;
};

static struct lab lab;
static struct fixture *const fixture = &lab.fixture;

static entelea_result_t registered(void *context,
				   uint64_t device, uint64_t source,
				   uint64_t writer)
{
	struct lab *state = context;

	if (device != state->fixture.channel.authenticated.device_id ||
	    source != 7)
		return ENTELEA_E_PERM;
	return writer == state->writer ? ENTELEA_OK : ENTELEA_E_STALE;
}

static entelea_result_t resolve(void *context,
				const struct entelea_principal *principal,
				const struct entelea_broker_proposal *proposal,
				struct entelea_broker_context *current,
				struct entelea_broker_rule *rule)
{
	struct lab *state = context;
	uint64_t request_id = proposal->request.request_id;

	if (request_id < 41 || request_id > 52 || principal->subject_id != 31)
		return ENTELEA_E_PERM;
	*current = state->fixture.context;
	current->approval = &state->table[request_id - 41].approval;
	*rule = state->table[request_id - 41].rule;
	return ENTELEA_OK;
}

/* 只有独立承重与姿态观测同时达标，测试观测端才认可正向证明。 */
static entelea_result_t
verify(void *context, const struct entelea_broker_evidence *evidence)
{
	struct lab *state = context;

	if (evidence->kind == ENTELEA_READBACK &&
	    (!state->aligned || !state->supported))
		return ENTELEA_E_INVALID_SIG;
	return state->trust;
}

/*
 * 先记录端口调用和实际接手，再返回注入的错误。这样同一个 E_IO
 * 既可表示未接手，也可表示动作已经发生但回音丢失。测试应根据
 * 独立计数与后续证明判断结果，不能从回调返回码推断执行次数。
 */
static entelea_result_t invoke(void *context, uint32_t operation,
			       const struct entelea_broker_job *job,
			       struct entelea_broker_evidence *out)
{
	struct lab *state = context;

	if (!operation || operation > ENTELEA_COMMIT_ITEM || !job->proposal ||
	    job->proposal->request.request_id != job->ref.request)
		return ENTELEA_E_INVALID;
	state->calls[operation]++;
	if (operation == ENTELEA_DISPATCH && !state->reject)
		state->executed++;
	if (operation == ENTELEA_COMMIT_ITEM && job->item)
		state->commits++;
	if (operation == ENTELEA_POLL) {
		/*
		 * 先推进时间再决定返回证据、错误或待处理，
		 * 让三种路径都能跨过截止刻度。
		 */
		if (state->jump)
			state->fixture.current.now.ticks = state->jump;
		if (state->error[operation])
			return state->error[operation];
		if (state->next.ref.request != job->ref.request)
			return ENTELEA_PENDING;
		*out = state->next;
		state->next = (struct entelea_broker_evidence){ 0 };
	}
	return state->error[operation];
}

static bool setup(size_t slots)
{
	struct entelea_call_budget cap = { 800, 32768 };
	size_t i;

	memset(&lab, 0, sizeof(lab));
	CHECK(prepare_capacity(fixture, slots, 96, cap));
	fixture->medium.extra = lab.extra;
	lab.writer = 101;
	lab.ports = (struct entelea_broker_runtime){
		.context = &lab, .writer = lab.writer,
		.registered = registered, .resolve = resolve,
		.invoke = invoke, .verify = verify,
	};
	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		lab.ports.limit.value[i] = UINT64_MAX;
	fixture->current.now.ticks = 12;
	fixture->storage.runtime = &lab.ports;
	CHECK(!entelea_broker_recover(&fixture->broker, &fixture->storage));
	return true;
}

static inline struct entelea_broker_proposal
make_proposal(uint64_t request_id, uint32_t kind, uint64_t flags)
{
	struct entelea_broker_proposal proposal;

	broker_import(&fixture->call, &proposal);
	proposal.request.request_id = request_id;
	proposal.request.target_kind = kind;
	proposal.idempotency_key = request_id + 100;
	proposal.flags = flags;
	proposal.scope = (struct entelea_broker_scope){ 1, 2, 3, 4, 5, 6 };
	proposal.budget.value[ENTELEA_COST_UNITS] = 4;
	if (flags & ENTELEA_OP_PHYSICAL) {
		proposal.effect = 2;
		proposal.observation = 88;
		proposal.prediction = 66;
	}
	if (flags & ENTELEA_OP_CANCEL) {
		proposal.cancel_id = 41;
		proposal.cancel_source = 7;
		proposal.cancel_generation = 53;
	}
	return proposal;
}

/*
 * 测试准备阶段为一份指定提案计算审批摘要并保存目录副本。
 * 用例随后可独立改提案、目录或凭据。运行期 resolve 只查原快照，
 * 不会因为收到一份篡改过的提案就同步更新授权。
 */
static inline bool issue(const struct entelea_broker_proposal *proposal)
{
	struct registration *registration =
		&lab.table[proposal->request.request_id - 41];
	struct entelea_broker_rule *rule = &registration->rule;
	struct broker_bytes bytes;
	size_t i;

	CHECK(!broker_encode(proposal, &bytes));
	registration->approval = fixture->approval;
	CHECK(!test_sha256(bytes.data, bytes.size,
			   registration->approval.call_digest));
	*rule = (struct entelea_broker_rule){
		.target = proposal->target,
			.kind = proposal->request.target_kind,
		.risk = proposal->risk, .effect = proposal->effect,
			.flags = proposal->flags,
		.revision = 5, .parent = proposal->parent,
			.root = proposal->root,
		.model = proposal->model, .prediction = proposal->prediction,
		.missing_reason = proposal->prediction ? 0U : 1U,
		.observation = proposal->observation, .window = 4,
			.stop_window = 3,
		.interval = 2, .work = proposal->work, .channel = 55,
			.sensor = 56,
		.executor = observer_client, .command = { 9 },
		.cooperative = true, .enabled = true,
	};
	rule->required.scope = proposal->scope;
	rule->required.count = proposal->count;
	rule->required.limit = proposal->budget;
	memcpy(rule->required.resources, proposal->resources,
	       sizeof(proposal->resources));
	for (i = 0; i < 4; i++)
		rule->grants[i] = rule->required;
	return true;
}

/*
 * 引用中的 101 是最初交接的写入代次。模拟重启时刻意保持它，
 * 用于验证新写入者能补记旧执行的事实，且不能改写其归属。
 */
static inline struct entelea_broker_evidence event(uint64_t request_id,
						   uint64_t seq, uint32_t kind)
{
	return (struct entelea_broker_evidence){
		.ref = { fixture->storage.device_id, 7, request_id, 53, 101 },
		.sequence = seq, .kind = kind,
			.ticks = fixture->current.now.ticks,
		.epoch = 3, .clock_id = 7, .revision = 5, .command = { 9 },
	};
}

#endif /* ENTELEA_TEST_ACTION_FIXTURE_H */
