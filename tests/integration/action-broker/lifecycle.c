/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"
#include <broker_fixture.h>
#include <ledger_history.h>
#include <entelea/bytes.h>

#include <inttypes.h>
#include <process.h>
#include <windows.h>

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
 * @f: 独立的通道、只读实例、时钟、双副本介质和被测服务。
 * @extra: 补足原四槽介质到 96 条物理记录，供多事件和重启测试使用。
 * @rt: 暴露给 Broker 的可信回调集合，测试直接控制其外部输入。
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
	struct fixture f;
	struct test_slot extra[92][2];
	struct entelea_broker_runtime rt;
	struct registration table[12];
	struct entelea_broker_evidence next;
	uint64_t writer, jump;
	unsigned int calls[7], executed, commits;
	entelea_result_t error[7], trust;
	bool reject, supported, aligned;
};

static struct lab lab;
static struct fixture *const f = &lab.f;

static entelea_result_t registered(void *ctx, uint64_t device, uint64_t source,
				   uint64_t writer)
{
	struct lab *l = ctx;

	if (device != l->f.channel.authenticated.device_id || source != 7)
		return ENTELEA_E_PERM;
	return writer == l->writer ? ENTELEA_OK : ENTELEA_E_STALE;
}

static entelea_result_t resolve(void *ctx, const struct entelea_principal *who,
				const struct entelea_broker_proposal *p,
				struct entelea_broker_context *current,
				struct entelea_broker_rule *rule)
{
	struct lab *l = ctx;
	uint64_t id = p->request.request_id;

	if (id < 41 || id > 52 || who->subject_id != 31)
		return ENTELEA_E_PERM;
	*current = l->f.context;
	current->approval = &l->table[id - 41].approval;
	*rule = l->table[id - 41].rule;
	return ENTELEA_OK;
}

/* 只有独立承重与姿态观测同时达标，测试观测端才认可正向证明。 */
static entelea_result_t
verify(void *ctx, const struct entelea_broker_evidence *p)
{
	struct lab *l = ctx;

	if (p->kind == ENTELEA_READBACK && (!l->aligned || !l->supported))
		return ENTELEA_E_INVALID_SIG;
	return l->trust;
}

/*
 * 先记录端口调用和实际接手，再返回注入的错误。这样同一个 E_IO
 * 既可表示未接手，也可表示动作已经发生但回音丢失。测试应根据
 * 独立计数与后续证明判断结果，不能从回调返回码推断执行次数。
 */
static entelea_result_t invoke(void *ctx, uint32_t op,
			       const struct entelea_broker_job *job,
			       struct entelea_broker_evidence *out)
{
	struct lab *l = ctx;

	if (!op || op > ENTELEA_COMMIT_ITEM || !job->proposal ||
	    job->proposal->request.request_id != job->ref.request)
		return ENTELEA_E_INVALID;
	l->calls[op]++;
	if (op == ENTELEA_DISPATCH && !l->reject)
		l->executed++;
	if (op == ENTELEA_COMMIT_ITEM && job->item)
		l->commits++;
	if (op == ENTELEA_POLL) {
		/*
		 * 先推进时间再决定返回证据、错误或待处理，
		 * 让三种路径都能跨过截止刻度。
		 */
		if (l->jump)
			l->f.current.now.ticks = l->jump;
		if (l->error[op])
			return l->error[op];
		if (l->next.ref.request != job->ref.request)
			return ENTELEA_PENDING;
		*out = l->next;
		l->next = (struct entelea_broker_evidence){ 0 };
	}
	return l->error[op];
}

static bool setup(size_t slots)
{
	struct entelea_call_budget cap = { 800, 32768 };
	size_t i;

	memset(&lab, 0, sizeof(lab));
	CHECK(prepare_capacity(f, slots, 96, cap));
	f->medium.extra = lab.extra;
	lab.writer = 101;
	lab.rt = (struct entelea_broker_runtime){
		.context = &lab, .writer = lab.writer,
		.registered = registered, .resolve = resolve,
		.invoke = invoke, .verify = verify,
	};
	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		lab.rt.limit.value[i] = UINT64_MAX;
	f->current.now.ticks = 12;
	f->storage.runtime = &lab.rt;
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	return true;
}

static struct entelea_broker_proposal proposal(uint64_t id, uint32_t kind,
					       uint64_t flags)
{
	struct entelea_broker_proposal p;

	broker_import(&f->call, &p);
	p.request.request_id = id;
	p.request.target_kind = kind;
	p.idempotency_key = id + 100;
	p.flags = flags;
	p.scope = (struct entelea_broker_scope){ 1, 2, 3, 4, 5, 6 };
	p.budget.value[ENTELEA_COST_UNITS] = 4;
	if (flags & ENTELEA_OP_PHYSICAL) {
		p.effect = 2;
		p.observation = 88;
		p.prediction = 66;
	}
	if (flags & ENTELEA_OP_CANCEL) {
		p.cancel_id = 41;
		p.cancel_source = 7;
		p.cancel_generation = 53;
	}
	return p;
}

/*
 * 测试准备阶段为一份指定提案计算审批摘要并保存目录副本。
 * 用例随后可独立改提案、目录或凭据。运行期 resolve 只查原快照，
 * 不会因为收到一份篡改过的提案就同步更新授权。
 */
static bool issue(const struct entelea_broker_proposal *p)
{
	struct registration *a = &lab.table[p->request.request_id - 41];
	struct entelea_broker_rule *r = &a->rule;
	struct broker_bytes bytes;
	size_t i;

	CHECK(!broker_encode(p, &bytes));
	a->approval = f->approval;
	CHECK(!test_sha256(bytes.data, bytes.size, a->approval.call_digest));
	*r = (struct entelea_broker_rule){
		.target = p->target, .kind = p->request.target_kind,
		.risk = p->risk, .effect = p->effect, .flags = p->flags,
		.revision = 5, .parent = p->parent, .root = p->root,
		.model = p->model, .prediction = p->prediction,
		.missing_reason = p->prediction ? 0U : 1U,
		.observation = p->observation, .window = 4, .stop_window = 3,
		.interval = 2, .work = p->work, .channel = 55, .sensor = 56,
		.executor = observer_client, .command = { 9 },
		.cooperative = true, .enabled = true,
	};
	r->required.scope = p->scope;
	r->required.count = p->count;
	r->required.limit = p->budget;
	memcpy(r->required.resources, p->resources, sizeof(p->resources));
	for (i = 0; i < 4; i++)
		r->grants[i] = r->required;
	return true;
}

static bool submit(const struct entelea_broker_proposal *p, entelea_result_t rc)
{
	struct entelea_admission out;
	uint8_t saved[sizeof(out)];
	entelea_result_t actual;

	memset(&out, 0xa5, sizeof(out));
	memcpy(saved, &out, sizeof(out));
	actual = entelea_broker_submit(&f->broker, &f->context, p, &out);
	if (actual != rc)
		fprintf(stderr, "submit expected=%d actual=%d\n", rc, actual);
	CHECK(actual == rc);
	if (rc)
		CHECK(!memcmp(saved, &out, sizeof(out)));
	else
		CHECK(out.receipt.request_id == p->request.request_id);
	return true;
}

/*
 * 引用中的 101 是最初交接的写入代次。模拟重启时刻意保持它，
 * 用于验证新写入者能补记旧执行的事实，且不能改写其归属。
 */
static struct entelea_broker_evidence event(uint64_t id, uint64_t seq,
					    uint32_t kind)
{
	return (struct entelea_broker_evidence){
		.ref = { f->storage.device_id, 7, id, 53, 101 },
		.sequence = seq, .kind = kind, .ticks = f->current.now.ticks,
		.epoch = 3, .clock_id = 7, .revision = 5, .command = { 9 },
	};
}

static entelea_result_t send_proof(struct entelea_broker_evidence *p)
{
	return entelea_broker_reconcile(&f->broker, &f->context, p);
}

static bool inspect(uint64_t id, entelea_result_t result, uint32_t effect)
{
	struct entelea_broker_view v;

	CHECK(!entelea_broker_inspect(&f->broker, &f->context, id, &v));
	CHECK(v.receipt.result == result && v.receipt.effect == effect);
	/* 回执由 Broker 提供。交接、执行和逐项提交次数由后端独立记录。 */
	printf("id=%" PRIu64 " state=%u rc=%d effect=%u seq=%" PRIu64
	       " dispatch=%u executed=%u items=%u held=%zu cpu=%" PRIu64
	       " cleaned=%d released=%d\n",
	       id, v.receipt.state, v.receipt.result, v.receipt.effect,
	       v.sequence, lab.calls[ENTELEA_DISPATCH], lab.executed,
	       lab.commits, f->broker.held_slots, f->broker.held.cpu_us,
	       v.cleaned, v.released);
	return true;
}

/*
 * 同一只读请求先走旧受理入口，再从通用入口重投。
 * 结果消费应答丢失后允许重复确认，交接和实际执行必须始终各一次。
 */
static bool observer(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence proof;
	struct entelea_broker_view v;
	struct entelea_admission a;

	CHECK(setup(1));
	CHECK(!entelea_broker_decode(message, sizeof(message), &p));
	CHECK(issue(&p));
	CHECK(!entelea_broker_admit(&f->broker, &f->context, &f->call, &a));
	CHECK(!a.replay && a.receipt.result == ENTELEA_PENDING);
	CHECK(!entelea_broker_submit(&f->broker, &f->context, &p, &a));
	CHECK(a.replay && f->broker.count == 1);
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!entelea_broker_step(&f->broker));
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(lab.executed == 1 && lab.calls[ENTELEA_DISPATCH] == 1);
	proof = event(41, 1, ENTELEA_RESULT);
	proof.length = 1;
	proof.data[0] = 9;
	proof.usage.value[0] = 7;
	lab.next = proof;
	lab.error[ENTELEA_ACK_RESULT] = ENTELEA_E_IO;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_IO);
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &v));
	CHECK(!v.receipt.result && v.length == 1 && v.data[0] == 9);
	CHECK(inspect(41, ENTELEA_OK, 0));
	CHECK(!v.acknowledged && !v.released && f->broker.held_slots == 1);
	CHECK(!send_proof(&proof));
	proof.data[0]++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof = event(41, 2, ENTELEA_CLEANED);
	proof.usage.value[0] = 7;
	lab.error[ENTELEA_ACK_RESULT] = 0;
	lab.next = proof;
	CHECK(!entelea_broker_step(&f->broker));
	CHECK(lab.calls[ENTELEA_ACK_RESULT] == 2);
	CHECK(!send_proof(&proof));
	CHECK(f->broker.held_slots == 0 && f->broker.held.cpu_us == 7);
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(!entelea_broker_submit(&f->broker, &f->context, &p, &a));
	CHECK(a.replay && !a.receipt.result);
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &v));
	CHECK(v.released && v.data[0] == 9 && v.usage.value[0] == 7);
	CHECK(inspect(41, ENTELEA_OK, 0));
	CHECK(lab.executed == 1 && f->broker.held.cpu_us == 7);
	p.arguments[0]++;
	CHECK(submit(&p, ENTELEA_E_CONFLICT));
	p.subject++;
	CHECK(submit(&p, ENTELEA_E_PERM));
	return true;
}

/*
 * 先制造已提交、已返回结果但缺少独立回读的中间态。此时连
 * 候选结果字节也不能对外可见。逐个纠正承重、姿态、通道和引用，
 * 最后一份完全匹配的测量才可令效果变为 CONFIRMED。
 */
static bool physical(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence proof;
	struct entelea_broker_view v;

	CHECK(setup(1));
	p = proposal(41, 2, ENTELEA_OP_PHYSICAL | ENTELEA_OP_PREDICTION);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	proof = event(41, 1, ENTELEA_SUBMITTED);
	proof.submission = 87;
	proof.command[0]++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.command[0]--;
	CHECK(!send_proof(&proof));
	proof = event(41, 2, ENTELEA_RESULT);
	proof.length = 1;
	proof.data[0] = 9;
	CHECK(!send_proof(&proof));
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &v));
	CHECK(v.receipt.result == ENTELEA_PENDING && !v.data[0] && !v.length);
	f->current.now.ticks = 13;
	proof = event(41, 3, ENTELEA_READBACK);
	proof.submission = 87;
	proof.channel = 55;
	proof.sensor = 56;
	proof.observation = 88;
	proof.confirmed = true;
	lab.supported = true;
	CHECK(send_proof(&proof) == ENTELEA_E_INVALID_SIG);
	lab.aligned = true;
	proof.channel++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.channel--;
	proof.sensor++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.sensor--;
	proof.ref.device++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.ref.device--;
	proof.submission++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.submission--;
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!send_proof(&proof));
	CHECK(inspect(41, 0, ENTELEA_RECEIPT_EFFECT_CONFIRMED));
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(inspect(41, 0, ENTELEA_RECEIPT_EFFECT_CONFIRMED));
	return true;
}

/*
 * 轮询前一律在刻度 19。依次模拟可信成功、待处理、查询出错和
 * 旧执行代次四条路径。即使推进接口优先报告端口或证据错误，
 * 在刻度 20 和 21 查到的任务结论也都必须是超时。
 */
static bool deadline(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence proof;
	uint64_t tick;
	size_t path;

	for (tick = 19; tick <= 21; tick++) {
		for (path = 0; path < 4; path++) {
			entelea_result_t rc;

			CHECK(setup(1));
			p = proposal(41, 2, 0);
			CHECK(issue(&p) && submit(&p, 0));
			CHECK(!entelea_broker_step(&f->broker));
			f->current.now.ticks = 19;
			lab.jump = tick;
			if (!path || path == 3) {
				lab.next = event(41, 1, ENTELEA_RESULT);
				if (path == 3)
					lab.next.ref.writer++;
			}
			if (path == 2)
				lab.error[ENTELEA_POLL] = ENTELEA_E_IO;
			rc = entelea_broker_step(&f->broker);
			if (path == 2)
				CHECK(rc == ENTELEA_E_IO);
			else if (path == 3)
				CHECK(rc == ENTELEA_E_CONFLICT);
			else if (tick >= 20)
				CHECK(rc == ENTELEA_E_TIMEOUT);
			else
				CHECK(rc == (path ? ENTELEA_E_UNAVAILABLE : 0));
			CHECK(inspect(41, tick >= 20 ? ENTELEA_E_TIMEOUT :
				      path ? ENTELEA_PENDING : 0, 0));
			CHECK(lab.calls[ENTELEA_INTERRUPT] == (tick >= 20));
			CHECK(f->broker.held_slots == 1);
		}
	}
	/* 原结果已超时。换写入代次后，迟到证据仍关联原始执行代次。 */
	lab.rt.writer = ++lab.writer;
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	p = proposal(42, 2, 0);
	p.request.deadline.ticks = 23;
	CHECK(issue(&p) && submit(&p, ENTELEA_E_BUSY));
	proof = event(41, 1, ENTELEA_STOPPED);
	CHECK(!send_proof(&proof) && f->broker.held_slots == 1);
	proof = event(41, 2, ENTELEA_CLEANED);
	proof.ref.writer++;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	proof.ref.writer--;
	CHECK(!send_proof(&proof) && !send_proof(&proof));
	CHECK(!f->broker.held_slots && submit(&p, 0));
	CHECK(inspect(41, ENTELEA_E_TIMEOUT, 0));
	CHECK(setup(1));
	p = proposal(41, 2, ENTELEA_OP_PHYSICAL);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	proof = event(41, 1, ENTELEA_SUBMITTED);
	proof.submission = 1;
	CHECK(!send_proof(&proof));
	f->current.now.ticks += 4;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_TIMEOUT);
	CHECK(inspect(41, ENTELEA_E_TIMEOUT, ENTELEA_RECEIPT_EFFECT_UNKNOWN));
	CHECK(setup(1));
	p = proposal(41, 1, 0);
	CHECK(issue(&p) && submit(&p, 0));
	f->current.now.ticks = 11;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_STALE);
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 0) && !lab.executed);
	return true;
}

/*
 * 对照交接前和交接后的取消。取消请求有独立回执，停止回音、
 * 停止证明及清理证明分步到达。最后再提交一次，确认实例仍可用。
 */
static bool cancellation(void)
{
	struct entelea_broker_proposal p, c;
	struct entelea_broker_evidence proof;
	struct entelea_admission a;
	unsigned int running;

	for (running = 0; running <= 1; running++) {
		CHECK(setup(1));
		p = proposal(41, 1, 0);
		c = proposal(42, 3, ENTELEA_OP_CANCEL);
		CHECK(issue(&p) && submit(&p, 0) && issue(&c));
		if (running)
			CHECK(!entelea_broker_step(&f->broker));
		lab.table[1].rule.enabled = false;
		CHECK(submit(&c, ENTELEA_E_PERM));
		lab.table[1].rule.enabled = true;
		CHECK(!entelea_broker_cancel(&f->broker, &f->context, &c, &a));
		CHECK(a.receipt.result == ENTELEA_PENDING);
		CHECK(!entelea_broker_step(&f->broker));
		CHECK(inspect(41, ENTELEA_E_CANCELLED, running ? 2 : 0));
		CHECK(lab.calls[ENTELEA_INTERRUPT] == running);
		CHECK(lab.executed == running);
		if (running) {
			CHECK(inspect(42, ENTELEA_PENDING, 0));
			f->current.now.ticks += 3;
			CHECK(entelea_broker_step(&f->broker) ==
			      ENTELEA_E_TIMEOUT);
			CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
			proof = event(41, 1, ENTELEA_STOPPED);
			CHECK(!send_proof(&proof));
			CHECK(!entelea_broker_step(&f->broker));
			CHECK(f->broker.held_slots == 1);
			proof = event(41, 2, ENTELEA_RESULT);
			CHECK(!send_proof(&proof));
			lab.next = event(41, 3, ENTELEA_CLEANED);
			CHECK(!entelea_broker_step(&f->broker));
			CHECK(inspect(41, ENTELEA_E_CANCELLED, 2));
		}
		CHECK(inspect(42, 0, 0) && !f->broker.held_slots);
		p = proposal(43, 1, 0);
		CHECK(issue(&p) && submit(&p, 0));
		CHECK(!entelea_broker_step(&f->broker));
		CHECK(lab.executed == running + 1);
	}
	CHECK(setup(1));
	p = proposal(41, 1, 0);
	CHECK(issue(&p));
	lab.table[0].rule.cooperative = false;
	CHECK(submit(&p, 0) && issue(&c));
	CHECK(submit(&c, ENTELEA_E_UNSUPPORTED));
	return true;
}

/*
 * 先拒绝越界用途，再在允许提交的那一项注入回音丢失。
 * 重报许可不能触发第二次提交，实际提交证据另行到达。
 * 下一项分别受频率、累计用量和模型换代约束。
 */
static bool streams(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence a;

	CHECK(setup(1));
	p = proposal(41, 2, ENTELEA_OP_STREAM | ENTELEA_OP_EXPORT);
	CHECK(issue(&p) && submit(&p, ENTELEA_E_PERM));
	lab.table[0].rule.egress = true;
	CHECK(submit(&p, 0) && !entelea_broker_step(&f->broker));
	a = event(41, 1, ENTELEA_NEXT_ITEM);
	a.scope = p.scope;
	a.scope.destination++;
	a.submission = 1;
	a.usage.value[ENTELEA_COST_UNITS] = 1;
	CHECK(send_proof(&a) == ENTELEA_E_PERM);
	a.scope = p.scope;
	lab.error[ENTELEA_COMMIT_ITEM] = ENTELEA_E_IO;
	CHECK(send_proof(&a) == ENTELEA_E_IO);
	CHECK(!send_proof(&a) && lab.commits == 1);
	a.sequence++;
	a.kind = ENTELEA_SUBMITTED;
	CHECK(!send_proof(&a));
	a.sequence++;
	a.kind = ENTELEA_NEXT_ITEM;
	a.submission++;
	a.usage.value[ENTELEA_COST_UNITS]++;
	CHECK(send_proof(&a) == ENTELEA_E_PERM);
	a.ticks = f->current.now.ticks = 14;
	a.usage.value[ENTELEA_COST_UNITS] = 5;
	CHECK(send_proof(&a) == ENTELEA_E_CONFLICT);
	a.usage.value[ENTELEA_COST_UNITS] = 2;
	lab.table[0].rule.model++;
	CHECK(send_proof(&a) == ENTELEA_E_STALE);
	CHECK(lab.commits == 1 && lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 2));
	return true;
}

/*
 * 每次只改变一项独立依据。先让两份授权各缺一个条件，
 * 再逐份恢复。受理后撤销维护授权仍须在交接前被拦截。
 */
static bool authority(void)
{
	struct entelea_broker_proposal p, changed;
	struct entelea_broker_rule *r = &lab.table[0].rule;
	struct entelea_broker_view view;
	uint8_t saved[sizeof(view)];

	CHECK(setup(1));
	p = proposal(41, 3, ENTELEA_OP_STOP | ENTELEA_OP_PROTECTED);
	CHECK(issue(&p) && submit(&p, ENTELEA_E_PERM));
	r->maintenance = true;
	r->grants[0].scope.destination++;
	r->grants[1].scope.category++;
	CHECK(submit(&p, ENTELEA_E_PERM));
	r->grants[0] = r->required;
	CHECK(submit(&p, ENTELEA_E_PERM));
	r->grants[1] = r->required;
	CHECK(submit(&p, 0));
	r->maintenance = false;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_PERM);
	CHECK(!lab.executed && inspect(41, ENTELEA_E_CANCELLED, 0));
	changed = p;
	changed.target.generation++;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	changed = p;
	changed.target.output++;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	changed = p;
	changed.parent = changed.root = 7;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	changed = p;
	changed.request.request_id++;
	CHECK(submit(&changed, ENTELEA_E_CONFLICT));
	memset(&view, 0x44, sizeof(view));
	memcpy(saved, &view, sizeof(view));
	f->context.source_id++;
	CHECK(entelea_broker_inspect(&f->broker, &f->context, 41, &view) ==
	      ENTELEA_E_PERM);
	CHECK(!memcmp(saved, &view, sizeof(view)));
	f->context.source_id--;
	CHECK(setup(1));
	p = proposal(41, 2, ENTELEA_OP_WORK | ENTELEA_OP_PREDICTION);
	p.work = 6;
	p.prediction = 7;
	p.model = 8;
	p.budget.value[ENTELEA_COST_FEE] = 23;
	CHECK(issue(&p));
	r->work++;
	CHECK(submit(&p, ENTELEA_E_PERM));
	r->work--;
	r->prediction = 0;
	CHECK(submit(&p, ENTELEA_E_PERM));
	r->prediction = 7;
	r->grants[3].limit.value[ENTELEA_COST_FEE]--;
	CHECK(submit(&p, ENTELEA_E_PERM));
	r->grants[3] = r->required;
	r->model++;
	CHECK(submit(&p, ENTELEA_E_STALE));
	r->model--;
	r->kind = 1;
	CHECK(submit(&p, ENTELEA_E_UNSUPPORTED));
	r->kind = 2;
	changed = p;
	changed.arguments[0]++;
	CHECK(submit(&changed, ENTELEA_E_INVALID_SIG));
	changed = p;
	changed.origin = 3;
	CHECK(submit(&changed, ENTELEA_E_PERM));
	changed = p;
	changed.epoch++;
	CHECK(issue(&changed) && submit(&changed, ENTELEA_E_STALE));
	CHECK(issue(&p));
	lab.table[0].approval.expires = f->current.now;
	CHECK(submit(&p, ENTELEA_E_STALE));
	lab.writer++;
	CHECK(submit(&p, ENTELEA_E_STALE));
	lab.rt.writer = 0;
	CHECK(submit(&p, ENTELEA_E_RANGE));
	CHECK(!lab.executed && !lab.commits);
	return true;
}

/*
 * 同样的交接错误，分别配合未接手和已执行两种事实。
 * 重启前后都必须只查询原任务，最终由可信证明决定结算方式。
 */
static bool handoff(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence a;
	size_t i;

	for (i = 0; i < 2; i++) {
		CHECK(setup(1));
		p = proposal(41, 1, 0);
		p.request.idempotent = i == 0;
		lab.reject = !i;
		lab.error[ENTELEA_DISPATCH] = ENTELEA_E_IO;
		CHECK(issue(&p) && submit(&p, 0));
		CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_IO);
		CHECK(submit(&p, 0) && inspect(41, ENTELEA_PENDING, 0));
		CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_UNAVAILABLE);
		CHECK(!entelea_broker_recover(&f->broker, &f->storage));
		CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_UNAVAILABLE);
		CHECK(lab.calls[ENTELEA_DISPATCH] == 1 && lab.executed == i);
		a = event(41, 1, i ? ENTELEA_RESULT : ENTELEA_NOT_DELIVERED);
		lab.trust = ENTELEA_E_INVALID_SIG;
		CHECK(send_proof(&a) == ENTELEA_E_INVALID_SIG);
		lab.trust = 0;
		CHECK(!send_proof(&a));
		CHECK(inspect(41, i ? 0 : ENTELEA_E_NOT_SENT, 0));
		CHECK(f->broker.held_slots == i);
	}
	return true;
}

/* 受理、调度权、终态三个提交点，分别注入同一组故障。 */
static bool fault_matrix(void)
{
	static const enum test_fault faults[] = {
		NO_WRITE, PARTIAL, AUDIT_FULL, LOST_BEFORE_COMMIT,
		LOST_AFTER_COMMIT, SPLIT_COMMIT, BAD_READBACK
	};
	struct entelea_broker_proposal p;
	struct entelea_broker_view v;
	size_t i, phase;

	/*
	 * phase 依次表示写受理、写运行态、写执行结果。
	 * 每次先正常到达待测边界，再开启故障，避免在上一步提前失败。
	 */
	for (phase = 0; phase < 3; phase++) {
		for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
			enum test_fault fault = faults[i];
			entelea_result_t rc = ENTELEA_E_IO;
			bool committed = fault == LOST_AFTER_COMMIT;

			CHECK(setup(1));
			p = proposal(41, 2, 0);
			CHECK(issue(&p));
			if (phase)
				CHECK(submit(&p, 0));
			if (phase == 2) {
				CHECK(!entelea_broker_step(&f->broker));
				lab.next = event(41, 1, ENTELEA_RESULT);
				lab.next.length = 1;
				lab.next.data[0] = 9;
			}
			f->medium.fault = fault;
			if (fault == AUDIT_FULL)
				rc = ENTELEA_E_NOMEM;
			if (fault == BAD_READBACK)
				rc = ENTELEA_E_CORRUPT;
			if (!phase)
				CHECK(submit(&p, rc));
			else
				CHECK(entelea_broker_step(&f->broker) == rc);
			CHECK(f->broker.blocked && f->broker.held_slots == 1);
			CHECK(!lab.calls[ENTELEA_ACK_RESULT]);
			CHECK(lab.executed == (phase == 2));
			if (phase == 2) {
				rc = entelea_broker_inspect(
					&f->broker, &f->context, 41, &v);
				CHECK(!rc);
				CHECK(!v.length && v.uncertain);
				CHECK(v.receipt.result == ENTELEA_PENDING);
			}
			f->medium.fault = NORMAL;
			rc = entelea_broker_recover(&f->broker, &f->storage);
			if (fault == SPLIT_COMMIT) {
				CHECK(rc == ENTELEA_E_CONFLICT);
				CHECK(f->broker.blocked);
				CHECK(f->broker.held_slots);
				continue;
			}
			CHECK(!rc);
			CHECK(f->broker.count == (phase || committed));

			/*
			 * 应答丢失可能发生在提交之后。恢复只承认两个副本
			 * 已确认的内容，不能用上一次接口是否报错判断是否生效。
			 */
			if (phase || committed)
				CHECK(inspect(41, phase == 2 && committed ?
					      0 : ENTELEA_PENDING, 0));
			if (phase == 2 && committed) {
				CHECK(!entelea_broker_step(&f->broker));
				CHECK(lab.calls[ENTELEA_ACK_RESULT] == 1);
			}
			CHECK(lab.executed == (phase == 2));
		}
	}
	puts("3 durable boundaries x 7 injected faults");
	return true;
}

/*
 * 旧输入来自改动前的双副本介质，测试本身不生成旧编码。
 * 可以只装入前几条，复现发生在两次提交之间的升级。
 */
static const struct entelea_bytes history[] = {
	{ old_accepted, sizeof(old_accepted) },
	{ old_running, sizeof(old_running) },
	{ old_timeout, sizeof(old_timeout) },
	{ old_failure, sizeof(old_failure) },
};

static void install(size_t index, struct entelea_bytes bytes)
{
	struct test_slot *s = &f->medium.copies[0][index];

	memcpy(s->data, bytes.data, bytes.size);
	s->length = bytes.size;
	f->medium.copies[1][index] = *s;
	f->medium.heads[0] = f->medium.heads[1] = index + 1;
}

static bool restore_history(size_t count)
{
	struct entelea_broker_proposal p;
	size_t i;

	CHECK(setup(1));
	p = proposal(41, 2, 0);
	CHECK(issue(&p));
	for (i = 0; i < count; i++)
		install(i, history[i]);
	lab.rt.writer = ++lab.writer;
	/* 交接发生于 12，关闭和迟到结果都在 20。 */
	f->current.now.ticks = count == 2 ? 12 : 20;
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(!f->medium.commits && !lab.executed);
	return true;
}

/* 旧关闭原因 -9 与迟到的执行结果 -8 分开恢复。后者仍要确认消费。 */
static bool upgrade(void)
{
	struct entelea_broker_evidence proof;
	struct entelea_broker_view view;
	size_t i, copy;

	CHECK(restore_history(4));
	CHECK(inspect(41, ENTELEA_E_TIMEOUT, 0));
	CHECK(f->broker.held_slots == 1);
	proof = event(41, 1, ENTELEA_RESULT);
	proof.result = ENTELEA_E_IO;
	proof.usage.value[0] = 7;
	/* 跨格式重投仍须验证来源，不能仅凭相同摘要绕过验证。 */
	lab.trust = ENTELEA_E_INVALID_SIG;
	CHECK(send_proof(&proof) == ENTELEA_E_INVALID_SIG);
	lab.trust = ENTELEA_OK;
	CHECK(!send_proof(&proof));
	proof.result = ENTELEA_E_TIMEOUT;
	CHECK(send_proof(&proof) == ENTELEA_E_CONFLICT);
	CHECK(!f->medium.commits && !lab.executed);

	/* 清理与确认写入新格式。原四条记录及两份副本保持原样。 */
	lab.next = event(41, 2, ENTELEA_CLEANED);
	lab.next.usage.value[0] = 7;
	CHECK(!entelea_broker_step(&f->broker));
	CHECK(lab.calls[ENTELEA_ACK_RESULT] == 1 && f->medium.commits == 2);
	for (copy = 0; copy < 2; copy++) {
		for (i = 0; i < 4; i++) {
			const struct test_slot *s = &f->medium.copies[copy][i];

			CHECK(s->length == history[i].size);
			CHECK(!memcmp(s->data, history[i].data, s->length));
		}
		CHECK(lab.extra[0][copy].data[0] == 3);
		CHECK(lab.extra[1][copy].data[0] == 3);
	}
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &view));
	CHECK(view.receipt.result == ENTELEA_E_TIMEOUT && view.sequence == 2);
	CHECK(view.acknowledged && view.released && !f->broker.held_slots);
	CHECK(view.usage.value[0] == 7 && f->broker.held.cpu_us == 7);
	CHECK(send_proof(&proof) == ENTELEA_E_STALE);
	proof = event(41, 2, ENTELEA_CLEANED);
	proof.usage.value[0] = 7;
	CHECK(!send_proof(&proof));
	CHECK(!lab.executed && !lab.calls[ENTELEA_DISPATCH]);
	CHECK(f->medium.commits == 2 && f->broker.held.cpu_us == 7);
	return true;
}

/*
 * 故障注入后重算两层校验，两个副本给出同一份故障记录。
 * 多段用例只改段头，整笔摘要不变。参数仅取前四个测试槽。
 */
static bool reseal(size_t index, bool single)
{
	struct test_slot *s = &f->medium.copies[0][index];
	size_t size = s->length - 32;

	if (single)
		CHECK(!test_sha256(s->data + 66, size - 66, s->data + 34));
	CHECK(!test_sha256(s->data, size, s->data + size));
	f->medium.copies[1][index] = *s;
	return true;
}

static bool corrupt_history(void)
{
	CHECK(entelea_broker_recover(&f->broker, &f->storage) ==
	      ENTELEA_E_CORRUPT);
	CHECK(f->broker.blocked && f->broker.held_slots == 1);
	CHECK(!lab.executed && !lab.calls[ENTELEA_DISPATCH]);
	return true;
}

/* 每项偏差都从独立的健康账本开始，只改变指定条件。 */
enum damage {
	BAD_RESULT,
	SHORT_BODY,
	EXTRA_BYTE,
	UNKNOWN_FORMAT,
	WIDE_OLD_RESULT,
};

static bool damage_result(enum damage fault)
{
	struct entelea_broker_evidence proof;
	struct test_slot *s = &f->medium.copies[0][3];

	if (fault == WIDE_OLD_RESULT) {
		CHECK(restore_history(4));
		/* 低位仍为合法值 8，不能在检查前丢掉高位。 */
		s->data[s->length - 48] = 1;
	} else {
		CHECK(restore_history(3));
		proof = event(41, 1, ENTELEA_RESULT);
		proof.result = ENTELEA_E_IO;
		CHECK(!send_proof(&proof));
		CHECK(s->data[0] == 3 && s->length == 482);
		if (fault == BAD_RESULT) {
			/* 将 -8 改成表外的 -17。 */
			s->data[s->length - 41] = 0xef;
		} else if (fault == UNKNOWN_FORMAT) {
			s->data[0] = 99;
		} else {
			/* 单段长度 384，调整总长末字节不会进位或借位。 */
			int delta = fault == SHORT_BODY ? -1 : 1;

			s->length = (size_t)(482 + delta);
			s->data[25] = (uint8_t)(128 + delta);
		}
	}
	CHECK(reseal(3, true) && corrupt_history());
	return true;
}

static bool ledger_formats(void)
{
	const uint8_t timeout[] = { 0xff, 0xff, 0xff, 0xf7 };
	const uint8_t failure[] = { 0xff, 0xff, 0xff, 0xf8 };
	struct entelea_broker_evidence proof;
	struct test_slot *s;
	struct entelea_broker_proposal p;

	/* 升级时只完成了交接，之后由原任务的证明触发终态。 */
	CHECK(restore_history(2));
	proof = event(41, 1, ENTELEA_RESULT);
	proof.result = ENTELEA_E_IO;
	CHECK(!send_proof(&proof));
	s = &f->medium.copies[0][2];
	CHECK(s->data[0] == 3 && s->length == sizeof(old_failure) - 8);
	/* 最后一个字段是八字节结果长度，此后只有介质封印。 */
	CHECK(!memcmp(s->data + s->length - 44, failure, sizeof(failure)));
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(inspect(41, ENTELEA_E_IO, 0) && !lab.executed);

	CHECK(damage_result(BAD_RESULT) && damage_result(SHORT_BODY));
	CHECK(damage_result(EXTRA_BYTE) && damage_result(UNKNOWN_FORMAT));
	CHECK(damage_result(WIDE_OLD_RESULT));

	/* 新格式关闭原因从 66 字节段头之后的第 88 字节偏移开始。 */
	CHECK(setup(1));
	p = proposal(41, 2, 0);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	f->current.now.ticks = 20;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_TIMEOUT);
	s = &f->medium.copies[0][2];
	CHECK(s->data[0] == 3 && s->length == sizeof(old_timeout) - 4);
	CHECK(!memcmp(s->data + 154, timeout, sizeof(timeout)));
	/* 关闭原因在事件头。表外值属于编码损坏，不是执行引用冲突。 */
	s->data[157] = 0xef;
	CHECK(reseal(2, true));
	CHECK(entelea_broker_recover(&f->broker, &f->storage) ==
	      ENTELEA_E_CORRUPT);
	CHECK(f->broker.blocked && f->broker.held_slots == 1);
	CHECK(lab.executed == 1 && lab.calls[ENTELEA_DISPATCH] == 1);

	/* 版本回退。旧交接本身完全合法，且能绑定同一个请求。 */
	CHECK(setup(1));
	CHECK(issue(&p) && submit(&p, 0));
	install(1, history[1]);
	CHECK(corrupt_history());
	return true;
}

static bool recovery(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence a;
	struct entelea_admission out;
	size_t i;

	CHECK(setup(1));
	/* 用真实旧受理入口制造旧记录，再用新写入者装配并对账。 */
	f->storage.runtime = NULL;
	CHECK(!entelea_broker_admit(&f->broker, &f->context, &f->call, &out));
	f->storage.runtime = &lab.rt;
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_UNAVAILABLE);
	CHECK(!lab.executed && f->broker.held_slots == 1);
	a = event(41, 1, ENTELEA_RESULT);
	a.ref.writer = 0;
	a.revision = 0;
	a.command[0] = 0;
	CHECK(send_proof(&a) == ENTELEA_E_CONFLICT);
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	a.kind = ENTELEA_NOT_DELIVERED;
	a.sequence++;
	CHECK(send_proof(&a) == ENTELEA_E_CONFLICT);
	CHECK(f->broker.held_slots == 1 && !lab.executed);
	CHECK(setup(1));
	p = proposal(41, 2, 0);
	p.length = sizeof(p.arguments);
	CHECK(!test_sha256(p.arguments, p.length, p.digest));
	p.count = 8;
	for (i = 0; i < 8; i++)
		p.resources[i] = (struct entelea_resource_request){
			UINT64_MAX - 7 + i, UINT64_MAX, UINT64_MAX, UINT64_MAX
		};
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(f->medium.heads[0] == 2 && f->broker.count == 1);
	/* 首段标作旧版，续段仍为新版。不能在同一笔中升级。 */
	f->medium.copies[0][0].data[0] = 2;
	CHECK(reseal(0, false) && corrupt_history());
	f->medium.copies[0][0].data[0] = 3;
	CHECK(reseal(0, false));
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(inspect(41, ENTELEA_PENDING, 0) && !lab.executed);
	a = event(41, 1, ENTELEA_NOT_DELIVERED);
	CHECK(!send_proof(&a) && inspect(41, ENTELEA_E_CANCELLED, 0));
	/* 冷启动只看见第一段时没有已发布回执。热恢复不能降低高水位。 */
	f->medium.heads[0] = f->medium.heads[1] = 1;
	CHECK(entelea_broker_recover(&f->broker, &f->storage) ==
	      ENTELEA_E_CONFLICT);
	f->broker = (struct entelea_broker){ 0 };
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(!f->broker.count && !f->broker.held_slots);
	CHECK(submit(&p, 0));
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(f->broker.count == 1 && f->broker.committed_floor == 3);
	CHECK(f->medium.copies[0][2].length > 66 + 32);
	f->medium.copies[0][2].data[66] ^= 1;
	CHECK(entelea_broker_recover(&f->broker, &f->storage) ==
	      ENTELEA_E_CORRUPT);
	CHECK(f->broker.blocked && f->broker.held_slots == 1);
	return true;
}

/*
 * 让读提交点的回调始终失败。此时仍能排满普通队列，
 * 证明排队未依赖账本读取。恢复介质后优先受理独立控制项。
 */
static bool queue(void)
{
	struct entelea_broker_proposal p, c;
	struct entelea_broker_ticket t[8], control, spare = { 8, 9 };
	struct entelea_admission a;
	size_t i;

	CHECK(setup(1));
	p = proposal(41, 1, 0);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	f->medium.fault = HEAD_IO;
	for (i = 0; i < 8; i++) {
		p = proposal(i + 43, 2, 0);
		CHECK(issue(&p));
		CHECK(!entelea_broker_enqueue(&f->broker, &f->context, &p,
					      &t[i]));
	}
	CHECK(entelea_broker_enqueue(&f->broker, &f->context, &p, &spare) ==
	      ENTELEA_E_BUSY);
	CHECK(spare.writer == 8 && spare.number == 9);
	CHECK(f->broker.serial == 8);
	CHECK(entelea_broker_take(&f->broker, &f->context, t[0], &a) ==
	      ENTELEA_PENDING);
	c = proposal(42, 3, ENTELEA_OP_CANCEL);
	CHECK(issue(&c));
	CHECK(!entelea_broker_enqueue(&f->broker, &f->context, &c, &control));
	f->medium.fault = NORMAL;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_BUSY);
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1 && lab.executed == 1);
	CHECK(!entelea_broker_take(&f->broker, &f->context, control, &a));
	CHECK(a.receipt.request_id == 42);
	CHECK(entelea_broker_take(&f->broker, &f->context, t[0], &a) ==
	      ENTELEA_E_BUSY);
	CHECK(entelea_broker_take(&f->broker, &f->context, t[0], &a) ==
	      ENTELEA_E_STALE);
	f->broker.serial = UINT64_MAX - 1;
	CHECK(!entelea_broker_enqueue(&f->broker, &f->context, &p, &spare));
	CHECK(spare.number == UINT64_MAX);
	spare = (struct entelea_broker_ticket){ 8, 9 };
	CHECK(entelea_broker_enqueue(&f->broker, &f->context, &p, &spare) ==
	      ENTELEA_E_RANGE);
	CHECK(spare.writer == 8 && spare.number == 9);
	CHECK(f->broker.serial == UINT64_MAX);
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(entelea_broker_take(&f->broker, &f->context, t[1], &a) ==
	      ENTELEA_E_STALE);
	return true;
}

struct contender {
	struct entelea_broker_proposal p;
	HANDLE start;
	entelea_result_t rc;
};

static unsigned int __stdcall compete(void *context)
{
	struct contender *c = context;
	struct entelea_admission a;

	if (WaitForSingleObject(c->start, 5000) != WAIT_OBJECT_0)
		return 1;
	c->rc = entelea_broker_submit(&f->broker, &f->context, &c->p, &a);
	return 0;
}

/*
 * 两个真实线程各有完整许可，且设备仍有普通槽。两项都请求
 * 同一父级的全部余额。竞争结束后再次提交败者，排除仅因锁忙
 * 而未发现预算重复分配的假通过。
 */
static bool delegation(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence a;
	struct contender args[2];
	HANDLE start, threads[2];
	unsigned int i, winner;
	DWORD code;

	CHECK(setup(4));
	p = proposal(41, 1, 0);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	start = CreateEventW(NULL, TRUE, FALSE, NULL);
	CHECK(start);
	for (i = 0; i < 2; i++) {
		p = proposal(42 + i, 2, ENTELEA_OP_STREAM);
		p.parent = p.root = 41;
		CHECK(issue(&p));
		args[i] = (struct contender){ .p = p, .start = start };
	}
	CHECK(submit(&p, ENTELEA_E_PERM));
	lab.table[0].rule.delegation = lab.table[1].rule.required;
	for (i = 0; i < 2; i++) {
		threads[i] = (HANDLE)_beginthreadex(NULL, 0, compete, &args[i],
						    0, NULL);
		if (!threads[i]) {
			SetEvent(start);
			if (i) {
				WaitForSingleObject(threads[0], INFINITE);
				CloseHandle(threads[0]);
			}
			CloseHandle(start);
			return false;
		}
	}
	CHECK(SetEvent(start));
	CHECK(WaitForMultipleObjects(2, threads, TRUE, 10000) == WAIT_OBJECT_0);
	for (i = 0; i < 2; i++) {
		CHECK(GetExitCodeThread(threads[i], &code) && !code);
		CHECK(CloseHandle(threads[i]));
	}
	CHECK(CloseHandle(start));
	winner = args[0].rc ? 1U : 0U;
	CHECK(!args[winner].rc && args[1 - winner].rc == ENTELEA_E_BUSY);
	CHECK(submit(&args[1 - winner].p, ENTELEA_E_BUSY));
	CHECK(f->broker.held_slots == 2 && f->broker.held.cpu_us == 100);
	CHECK(!entelea_broker_step(&f->broker));
	a = event(42 + winner, 1, ENTELEA_NEXT_ITEM);
	a.submission = 1;
	a.scope = p.scope;
	a.usage.value[ENTELEA_COST_UNITS] = 1;
	lab.table[0].rule.enabled = false;
	CHECK(send_proof(&a) == ENTELEA_E_PERM);
	CHECK(!lab.commits && lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(inspect(42 + winner, ENTELEA_E_CANCELLED, 2));

	/* 子操作已完成时父操作仍可单独失败，不能合并两个结果。 */
	CHECK(setup(2));
	p = proposal(41, 1, 0);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	p = proposal(42, 2, 0);
	p.parent = p.root = 41;
	CHECK(issue(&p));
	lab.table[0].rule.delegation = lab.table[1].rule.required;
	CHECK(submit(&p, 0) && !entelea_broker_step(&f->broker));
	a = event(42, 1, ENTELEA_RESULT);
	CHECK(!send_proof(&a));
	a = event(41, 1, ENTELEA_RESULT);
	a.result = ENTELEA_E_IO;
	CHECK(!send_proof(&a));
	CHECK(inspect(42, 0, 0) && inspect(41, ENTELEA_E_IO, 0));
	return true;
}

/*
 * 先保留第一台设备的执行引用，再用第二台设备受理同号请求。
 * 认证成功也不能把一台设备的证明挂到另一台设备的账本上。
 */
static bool devices(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence a;
	struct entelea_broker_view prior, other;

	CHECK(setup(1));
	p = proposal(41, 2, 0);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &prior));
	a = event(41, 1, ENTELEA_RESULT);
	CHECK(setup(1));
	f->channel.authenticated.device_id++;
	f->identity.principal = f->channel.authenticated;
	f->policy.principal = f->channel.authenticated;
	f->approval.principal = f->channel.authenticated;
	f->storage.device_id++;
	p.target.device++;
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &other));
	CHECK(prior.ref.request == other.ref.request);
	CHECK(prior.ref.device != other.ref.device);
	CHECK(send_proof(&a) == ENTELEA_E_CONFLICT);
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	a.ref = other.ref;
	CHECK(!send_proof(&a));
	a.result = ENTELEA_E_IO;
	CHECK(send_proof(&a) == ENTELEA_E_CONFLICT);
	return true;
}

/*
 * 分别在受理前耗尽关键预留、在撤权后让审计写满。
 * 前者不能占槽，后者必须尝试停止并保留占用直到恢复和清理。
 */
static bool pressure(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence a;

	CHECK(setup(1));
	f->journal.capacity = 3;
	p = proposal(41, 1, 0);
	CHECK(issue(&p) && submit(&p, ENTELEA_E_NOMEM));
	CHECK(!f->broker.held_slots && !f->medium.commits);
	f->journal.capacity = 96;
	CHECK(submit(&p, 0) && !entelea_broker_step(&f->broker));
	lab.table[0].rule.enabled = false;
	f->medium.fault = AUDIT_FULL;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_NOMEM);
	CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
	CHECK(f->broker.blocked && f->broker.held_slots == 1);
	f->medium.fault = NORMAL;
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_PERM);
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 2));
	a = event(41, 1, ENTELEA_STOPPED);
	CHECK(!send_proof(&a));
	a = event(41, 2, ENTELEA_CLEANED);
	CHECK(!send_proof(&a) && !f->broker.held_slots);
	return true;
}

/*
 * 检查非法输入与排队后撤权，再核对保留容量、写入代次、
 * 最大结果长度和查询裁剪。最后用满普通索引，单独验证控制容量。
 */
static bool limits(void)
{
	struct entelea_broker_proposal p, other;
	struct entelea_broker_ticket ticket;
	struct entelea_admission out;
	struct entelea_broker_evidence proof;
	struct entelea_broker_view v;
	size_t i;

	CHECK(setup(1));
	p = proposal(41, 2, 0);
	CHECK(issue(&p));
	CHECK(entelea_broker_step(NULL) == ENTELEA_E_INVALID);
	CHECK(entelea_broker_enqueue(&f->broker, &f->context, &p, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_reconcile(&f->broker, &f->context, NULL) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_inspect(&f->broker, &f->context, 0, &v) ==
	      ENTELEA_E_INVALID);
	CHECK(entelea_broker_cancel(&f->broker, &f->context, &p, &out) ==
	      ENTELEA_E_INVALID);
	f->current.now = boundary;
	CHECK(submit(&p, ENTELEA_E_TIMEOUT));
	f->current.now = before;
	CHECK(!entelea_broker_enqueue(&f->broker, &f->context, &p, &ticket));
	lab.table[0].rule.enabled = false;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_PERM);
	CHECK(entelea_broker_take(&f->broker, &f->context, ticket, &out) ==
	      ENTELEA_E_PERM);
	CHECK(!f->broker.count && !lab.executed);
	lab.table[0].rule.enabled = true;

	/*
	 * 最小容量恰好容纳 1 条受理记录、8 条普通任务后续预留，
	 * 以及 2 组各 5 条控制预留。把这个边界与实际占用分开核对。
	 */
	f->journal.capacity = 19;
	CHECK(submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	lab.rt.writer = ++lab.writer;
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_STALE);
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	proof = event(41, 1, ENTELEA_RESULT);
	proof.length = 257;
	CHECK(send_proof(&proof) == ENTELEA_E_RANGE);
	proof.length = 256;
	proof.data[255] = 91;
	CHECK(!send_proof(&proof));
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &v));
	CHECK(v.length == 256 && v.data[255] == 91);
	f->policy.scope_digest[0]++;
	CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &v));
	CHECK(!v.length && !v.data[255]);
	CHECK(submit(&p, ENTELEA_E_INVALID_SIG));
	CHECK(setup(8));
	for (i = 0; i < 8; i++) {
		p = proposal(41 + i, 1, 0);
		CHECK(issue(&p) && submit(&p, 0));
	}
	other = proposal(49, 1, 0);
	CHECK(issue(&other) && submit(&other, ENTELEA_E_NOMEM));
	p = proposal(50, 3, ENTELEA_OP_CANCEL);
	CHECK(issue(&p) && submit(&p, 0));
	CHECK(!entelea_broker_step(&f->broker));
	CHECK(inspect(41, ENTELEA_E_CANCELLED, 0));
	CHECK(inspect(50, ENTELEA_OK, 0));
	CHECK(f->broker.held_slots == 7 && lab.executed == 1);
	return true;
}

/*
 * 尚未交接就收到可信的实际提交证明，说明账本与执行方存在矛盾。
 * 重启后也不得派发或以未交付为由取消，须保留原占用供核查。
 */
static bool quarantine(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_evidence a;

	CHECK(setup(1));
	p = proposal(41, 2, 0);
	CHECK(issue(&p) && submit(&p, 0));
	a = event(41, 1, ENTELEA_SUBMITTED);
	a.submission = 77;
	CHECK(send_proof(&a) == ENTELEA_E_CONFLICT);
	CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_UNAVAILABLE);
	CHECK(!lab.executed && f->broker.held_slots == 1);
	CHECK(!entelea_broker_recover(&f->broker, &f->storage));
	p = proposal(42, 3, ENTELEA_OP_CANCEL);
	CHECK(issue(&p) && submit(&p, ENTELEA_E_CONFLICT));
	CHECK(inspect(41, ENTELEA_PENDING, 0));
	CHECK(!lab.executed && f->broker.held_slots == 1);
	return true;
}

/* 第一笔刚超时，第二笔的冲突或关键写入失败不能被它遮住。 */
static bool precedence(void)
{
	struct entelea_broker_proposal p;
	struct entelea_broker_view v;
	size_t pass;

	for (pass = 0; pass < 2; pass++) {
		CHECK(setup(2));
		p = proposal(41, 2, 0);
		CHECK(issue(&p) && submit(&p, 0));
		CHECK(!entelea_broker_step(&f->broker));
		p = proposal(42, 2, 0);
		p.request.deadline.ticks = 22;
		CHECK(issue(&p) && submit(&p, 0));
		CHECK(!entelea_broker_step(&f->broker));
		f->current.now.ticks = 20;
		lab.next = event(42, 1, ENTELEA_RESULT);
		lab.next.ref.generation++;
		lab.error[ENTELEA_INTERRUPT] = ENTELEA_E_BUSY;
		if (pass)
			lab.error[ENTELEA_POLL] = ENTELEA_E_IO;
		CHECK(entelea_broker_step(&f->broker) ==
		      (pass ? ENTELEA_E_IO : ENTELEA_E_CONFLICT));
		CHECK(!entelea_broker_inspect(&f->broker, &f->context, 41, &v));
		CHECK(v.reason == ENTELEA_E_TIMEOUT);
		CHECK(v.stop_error == ENTELEA_E_BUSY);
		if (pass)
			CHECK(v.port_error == ENTELEA_E_IO);
		CHECK(lab.calls[ENTELEA_INTERRUPT] == 1);
		CHECK(inspect(42, ENTELEA_PENDING, 0));
		lab.error[ENTELEA_POLL] = 0;
		lab.next = event(42, 1, ENTELEA_RESULT);
		f->medium.fault = AUDIT_FULL;
		CHECK(entelea_broker_step(&f->broker) == ENTELEA_E_NOMEM);
		CHECK(lab.calls[ENTELEA_INTERRUPT] == 2);
		CHECK(!lab.calls[ENTELEA_ACK_RESULT] && f->broker.blocked);
	}
	return true;
}

int main(void)
{
	if (!observer())
		return 1;
	puts("PASS: Broker observer");
	if (!physical())
		return 1;
	puts("PASS: Broker physical");
	if (!deadline())
		return 1;
	puts("PASS: Broker deadline");
	if (!cancellation())
		return 1;
	puts("PASS: Broker cancellation");
	if (!streams())
		return 1;
	puts("PASS: Broker streams");
	if (!authority())
		return 1;
	puts("PASS: Broker authority");
	if (!handoff())
		return 1;
	puts("PASS: Broker handoff");
	if (!fault_matrix())
		return 1;
	puts("PASS: Broker fault_matrix");
	if (!recovery())
		return 1;
	puts("PASS: Broker recovery");
	if (!upgrade() || !ledger_formats())
		return 1;
	puts("PASS: Broker ledger upgrade and signed results");
	if (!queue())
		return 1;
	puts("PASS: Broker queue");
	if (!delegation())
		return 1;
	puts("PASS: Broker delegation");
	if (!devices())
		return 1;
	puts("PASS: Broker devices");
	if (!pressure())
		return 1;
	puts("PASS: Broker pressure");
	if (!limits())
		return 1;
	puts("PASS: Broker limits");
	if (!quarantine())
		return 1;
	puts("PASS: Broker quarantine");
	if (!precedence())
		return 1;
	puts("PASS: Broker precedence");
	return 0;
}
