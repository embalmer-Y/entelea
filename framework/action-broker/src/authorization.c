/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

/*
 * 同步端口只允许成功或已定义的负结果码。把未知码和意外的
 * PENDING 归为端口违反合同，不能直接写入失败回执。
 */
entelea_result_t broker_status(entelea_result_t rc)
{
	return rc <= 0 && entelea_result_is_valid(rc) ? rc : ENTELEA_E_STATE;
}

/*
 * 本机快照与宿主登记要同时匹配。前者阻止原地改配置后跳过恢复，
 * 后者阻止旧进程继续使用此前合法的来源号。最终写入还需介质核权。
 */
entelea_result_t broker_writer(const struct entelea_broker *b)
{
	const struct entelea_broker_storage *s = b->storage;
	const struct entelea_broker_runtime *r;

	if (!s || !s->runtime)
		return ENTELEA_E_UNAVAILABLE;
	r = s->runtime;
	if (!r->writer)
		return ENTELEA_E_RANGE;
	if (b->writer != r->writer)
		return ENTELEA_E_STALE;
	if (!r->registered)
		return ENTELEA_E_UNAVAILABLE;
	return broker_status(r->registered(r->context, s->device_id,
					   s->source_id, r->writer));
}

bool broker_scope(const struct entelea_broker_scope *a,
		  const struct entelea_broker_scope *b)
{
	return a->purpose == b->purpose && a->origin == b->origin &&
	       a->destination == b->destination && a->category == b->category &&
	       a->filter == b->filter && a->zone == b->zone;
}

bool broker_fits(const struct entelea_cost *need,
		 const struct entelea_cost *limit)
{
	size_t i;

	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		if (need->value[i] > limit->value[i])
			return false;
	return true;
}

/*
 * 只累加临时账。任一维度可能回绕时丢弃整次试算，
 * 不能把已经累加的前几项发布为服务的当前用量。
 */
static bool add(struct entelea_cost *sum, const struct entelea_cost *cost)
{
	size_t i;

	for (i = 0; i < ENTELEA_COST_COUNT; i++) {
		if (cost->value[i] > UINT64_MAX - sum->value[i])
			return false;
		sum->value[i] += cost->value[i];
	}
	return true;
}

/*
 * 父节点先于子节点入账。逆序累计一次就能核查整棵树，不能把同一份
 * 根预算同时作为子节点的新额度。执行端只上报自身用量，不含子树。
 * 回收后只有内存和进程可复用，消耗量留在父级和设备账上。
 */
entelea_result_t broker_account(struct entelea_broker *b)
{
	struct entelea_cost sum[ENTELEA_BROKER_TOTAL] = { 0 };
	struct entelea_cost total = { 0 };
	const struct entelea_broker_storage *s = b->storage;
	size_t slots = 0, i, j;

	for (i = b->count; i-- > 0;) {
		const struct entelea_admission_entry *e = &b->entries[i];
		const struct entelea_broker_proposal *p = &e->proposal;
		struct entelea_cost own = e->view.usage;

		/* 控制请求另有索引和存储预留，普通槽占满时仍能取消。 */
		if (p->cancel_id)
			continue;
		if (e->view.released) {
			own.value[ENTELEA_COST_MEMORY] = 0;
			own.value[ENTELEA_COST_PROCESS] = 0;
		} else {
			slots++;
			/* 逐项回报可能滞后，按许可和实报中的较大值暂占。 */
			for (j = 0; j < ENTELEA_COST_COUNT; j++)
				if (own.value[j] < e->reserved.value[j])
					own.value[j] = e->reserved.value[j];
		}
		if (!add(&sum[i], &own) || !broker_fits(&sum[i], &p->budget))
			return ENTELEA_E_BUSY;

		/*
		 * 子树先核对实际需求，再将未释放节点的整份上限计入
		 * 父级。这样两个兄弟请求不能分别花掉同一份余额。
		 */
		if (!e->view.released)
			sum[i] = p->budget;
		if (!p->parent) {
			if (!add(&total, &sum[i]))
				return ENTELEA_E_BUSY;
			continue;
		}
		for (j = 0; j < i; j++)
			if (b->entries[j].receipt.request_id == p->parent)
				break;
		if (j == i || b->entries[j].proposal.cancel_id)
			return ENTELEA_E_CONFLICT;
		if (!add(&sum[j], &sum[i]))
			return ENTELEA_E_BUSY;
	}
	if (slots > s->slots || !broker_fits(&total, &s->runtime->limit) ||
	    total.value[0] > s->capacity.cpu_us ||
	    total.value[1] > s->capacity.memory_bytes)
		return ENTELEA_E_BUSY;
	b->charged = total;
	b->held_slots = slots;
	b->held.cpu_us = total.value[0];
	b->held.memory_bytes = total.value[1];
	return ENTELEA_OK;
}

/*
 * 资源已按编号严格递增，逐位置比较才能同时排除缺项、额外项和
 * 不同修订号。先核对整组用途条件，避免从多份授权中各取一部分。
 */
static bool covers(const struct entelea_broker_grant *g,
		   const struct entelea_broker_proposal *p)
{
	size_t i;

	if (g->denied || !broker_scope(&g->scope, &p->scope) ||
	    g->count != p->count || !broker_fits(&p->budget, &g->limit))
		return false;
	for (i = 0; i < p->count; i++) {
		const struct entelea_resource_request *x = &g->resources[i];
		const struct entelea_resource_request *y = &p->resources[i];

		if (x->resource != y->resource || x->access != y->access ||
		    x->constraint != y->constraint ||
		    x->revision != y->revision)
			return false;
	}
	return true;
}

/* 核准的映射、限制和可观察效果来自操作目录。逐份检查完整元组。 */
static entelea_result_t match(const struct entelea_broker_proposal *p,
			      const struct entelea_broker_rule *r)
{
	const struct entelea_call_target *x = &p->target, *y = &r->target;
	size_t i;

	if (r->kind != p->request.target_kind || x->app != y->app ||
	    x->operation != y->operation || x->version != y->version)
		return ENTELEA_E_UNSUPPORTED;
	if (!r->revision || x->manager != y->manager || x->slot != y->slot ||
	    x->generation != y->generation || p->model != r->model)
		return ENTELEA_E_STALE;
	if (x->input != y->input || x->output != y->output)
		return ENTELEA_E_INVALID;
	if (!r->enabled || x->device != y->device || p->flags != r->flags ||
	    p->risk != r->risk || p->effect != r->effect ||
	    p->work != r->work || p->parent != r->parent ||
	    p->root != r->root || p->observation != r->observation ||
	    p->prediction != r->prediction || !covers(&r->required, p))
		return ENTELEA_E_PERM;
	for (i = 0; i < 4; i++)
		if (!covers(&r->grants[i], p))
			return ENTELEA_E_PERM;

	/*
	 * 显式拒绝优先。普通操作权限不能代替维护、后台或出口许可。
	 * 允许省略预测的操作也要留下可追溯的缺失原因。
	 */
	if (((p->flags & ENTELEA_OP_PROTECTED) && !r->maintenance) ||
	    ((p->flags & ENTELEA_OP_BACKGROUND) &&
	     (!r->background || p->parent)) ||
	    ((p->flags & ENTELEA_OP_EXPORT) &&
	     (!r->egress || !p->scope.destination || !p->scope.origin ||
	      !p->scope.filter || !p->scope.category)) ||
	    (!p->prediction && ((p->flags & ENTELEA_OP_PREDICTION) ||
				!r->missing_reason)))
		return ENTELEA_E_PERM;
	if (!r->stop_window || (p->effect == 2 &&
	    (!r->channel || !r->sensor || !r->window || !p->observation ||
	     !memcmp(r->command, (uint8_t[32]){ 0 }, 32))) ||
	    ((p->flags & ENTELEA_OP_STREAM) &&
	     (!r->interval || !p->budget.value[ENTELEA_COST_UNITS])))
		return ENTELEA_E_UNAVAILABLE;
	return ENTELEA_OK;
}

/*
 * 审批绑定完整规范调用。即使主体和许可编号未变，参数、目标、
 * 预算或委托链发生变化也不能沿用旧摘要。到达过期刻度即失效。
 */
static entelea_result_t approval(const struct entelea_broker_context *c,
				 const struct entelea_admission_entry *e)
{
	const struct entelea_broker_proposal *p = &e->proposal;
	const struct entelea_broker_policy *policy = c->policy;
	const struct entelea_broker_approval *a = c->approval;
	entelea_result_t rc;
	int order;

	if (!a || !a->active || !broker_same(&e->owner, &a->principal) ||
	    a->approval != p->approval || a->permit != p->permit ||
	    memcmp(e->digest, a->call_digest, 32) ||
	    p->profile != policy->profile || p->key != policy->key_id)
		return ENTELEA_E_PERM;
	if (p->epoch != policy->profile_epoch)
		return ENTELEA_E_STALE;
	rc = broker_binding(c, p);
	if (rc)
		return rc;
	rc = entelea_instant_compare(e->observed, &e->timebase, a->expires,
				     &a->timebase, &e->timebase, &order);
	if (rc || order >= 0)
		return rc ? rc : ENTELEA_E_STALE;
	if (!c->adapter_available && !p->cancel_id)
		return ENTELEA_E_UNSUPPORTED;
	return p->scope.purpose ? ENTELEA_OK : broker_observer(c, &e->call);
}

/* 解析出的指针不得跨回调保存。即使随后被拒，也保留有效采样供停止计时。 */
static entelea_result_t check_one(struct entelea_broker *b,
				  struct entelea_admission_entry *e,
				  struct entelea_broker_rule *r, bool first)
{
	const struct entelea_broker_runtime *rt = b->storage->runtime;
	struct entelea_broker_context c = { 0 };
	struct entelea_principal who;
	entelea_result_t rc;

	*r = (struct entelea_broker_rule){ 0 };
	if (!rt->resolve || !rt->verify || !rt->invoke)
		return ENTELEA_E_UNAVAILABLE;
	rc = broker_status(rt->resolve(rt->context, &e->owner, &e->proposal,
				       &c, r));
	if (rc)
		return rc;
	if (!c.current || !c.current->current)
		return ENTELEA_E_UNAVAILABLE;
	if (first) {
		/*
		 * 只在首次受理时固定时基。复查时不能用新映射覆盖旧值，
		 * 否则时钟重启或换代可能被误认为时间正常前进。
		 */
		e->timebase = *c.current->current;
		e->observed = c.current->now;
		e->born = e->observed.ticks;
	}
	rc = entelea_clock_check_progress(e->observed, &e->timebase,
					  c.current->now, c.current->current);
	if (rc)
		return rc;
	e->observed = c.current->now;
	rc = entelea_action_deadline_check(e->proposal.request.deadline,
					   &e->timebase, e->observed,
					   &e->timebase, &e->timebase);
	if (!rc)
		rc = broker_identify(b, &c, &who);
	if (rc)
		return rc;
	if (c.source_id != b->storage->source_id ||
	    !broker_same(&who, &e->owner))
		return ENTELEA_E_PERM;
	rc = approval(&c, e);
	if (!rc)
		rc = match(&e->proposal, r);
	if (rc)
		return rc;
	if (first) {
		/*
		 * 固化真正获准的操作和回读条件。后续若映射、限幅结果
		 * 或传感器代次改变，即使请求字节不变也不能继续执行。
		 */
		e->revision = r->revision;
		e->channel = r->channel;
		e->sensor = r->sensor;
		e->window = r->window;
		e->interval = r->interval;
		e->stop_window = r->stop_window;
		e->cooperative = r->cooperative;
		e->missing = r->missing_reason;
		memcpy(e->command, r->command, 32);
	} else if (e->revision != r->revision || e->channel != r->channel ||
		   e->sensor != r->sensor || e->window != r->window ||
		   e->interval != r->interval ||
		   e->stop_window != r->stop_window ||
		   e->cooperative != r->cooperative ||
		   memcmp(e->command, r->command, 32)) {
		return ENTELEA_E_STALE;
	}
	return ENTELEA_OK;
}

/*
 * 沿直接父请求逐层复核。每一步都要验证实际发起者是上一级的
 * 执行主体，并核对本级委托范围。知道根请求号不能跳过中间约束。
 * 深度从当前请求算起，损坏的循环引用也必须在固定次数内退出。
 */
entelea_result_t broker_check(struct entelea_broker *b,
			      struct entelea_admission_entry *e, bool first)
{
	struct entelea_broker_rule rule;
	entelea_result_t rc = broker_writer(b);
	size_t depth = 1;

	if (rc)
		return rc;
	rc = check_one(b, e, &rule, first);
	while (!rc && e->proposal.parent) {
		const struct entelea_broker_proposal *p = &e->proposal;
		struct entelea_admission_entry *a;
		entelea_instant_t end;

		a = broker_find(b, p->parent, 0);
		if (++depth > ENTELEA_BROKER_CAPACITY || !a || a == e ||
		    a->receipt.state != ENTELEA_RECEIPT_STATE_RUNNING ||
		    a->view.reason || a->done || a->restored ||
		    broker_cancelling(b, a->receipt.request_id) ||
		    (a->proposal.root ? a->proposal.root :
		     a->receipt.request_id) != p->root)
			return ENTELEA_E_PERM;
		end = a->proposal.request.deadline;
		if (e->timebase.clock_id != a->timebase.clock_id ||
		    e->timebase.epoch != a->timebase.epoch ||
		    e->timebase.ticks_per_second !=
		    a->timebase.ticks_per_second)
			return ENTELEA_E_STALE;

		/*
		 * 父级限时，子级必须同域且不晚于父级。子级全零时钟号
		 * 在这里也会不匹配，不能借缺省值绕过上游期限。
		 */
		if (end.clock_id &&
		    (end.clock_id != p->request.deadline.clock_id ||
		     end.ticks < p->request.deadline.ticks))
			return ENTELEA_E_PERM;
		rc = check_one(b, a, &rule, false);
		if (!rc && (!broker_same(&rule.executor, &e->owner) ||
			    !covers(&rule.delegation, p)))
			return ENTELEA_E_PERM;
		e = a;
	}
	return rc;
}
