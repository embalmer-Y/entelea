/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

#include <entelea/counter.h>

/* 身份来自宿主通道。即使只排队或查询，也不能凭消息里的主体号代领。 */
static entelea_result_t caller(struct entelea_broker *b,
			       const struct entelea_broker_context *c,
			       struct entelea_principal *who)
{
	entelea_result_t rc = broker_identify(b, c, who);

	if (rc)
		return rc;
	if (c->source_id != b->storage->source_id)
		return ENTELEA_E_PERM;
	return b->storage->runtime ? ENTELEA_OK : ENTELEA_E_UNAVAILABLE;
}

/*
 * 主体身份由通道解析，提案内的凭据号和摘要只用于核对绑定。
 * 这一步通过后仍需按实际操作判权。
 */
entelea_result_t broker_binding(const struct entelea_broker_context *c,
				const struct entelea_broker_proposal *p)
{
	if (!p->key || p->key != c->policy->key_id)
		return ENTELEA_E_PERM;
	if (memcmp(c->policy->auth_digest, p->auth, 32) ||
	    memcmp(c->policy->scope_digest, p->scope_digest, 32))
		return ENTELEA_E_INVALID_SIG;
	return ENTELEA_OK;
}

/*
 * 取消请求已有自己的授权和去重键。这里另外核对被取消请求的
 * 设备、来源和实例代际，避免同号或实例槽复用导致误停。
 */
static entelea_result_t control(struct entelea_broker *b,
				const struct entelea_broker_proposal *p)
{
	struct entelea_admission_entry *target;

	target = broker_find(b, p->cancel_id, 0);

	if (!target || target->proposal.cancel_id ||
	    target->view.ref.generation != p->cancel_generation ||
	    target->view.ref.source != p->cancel_source ||
	    target->view.ref.device != p->target.device)
		return ENTELEA_E_PERM;
	if (target->disputed)
		return ENTELEA_E_CONFLICT;
	if (target->receipt.result != ENTELEA_PENDING || target->view.reason)
		return ENTELEA_E_STATE;
	if (!target->cooperative)
		return ENTELEA_E_UNSUPPORTED;
	return ENTELEA_OK;
}

/*
 * 受理分为核对身份、识别重投、校验新提案和持久化四步。
 * 同一独占区覆盖查重到写入，防止两个提交者同时占用最后一槽。
 */
entelea_result_t broker_submit_locked(struct entelea_broker *b,
				      const struct entelea_principal *owner,
				      const struct entelea_broker_proposal *p,
				      struct entelea_admission *out)
{
	struct entelea_admission_entry *prior, e = { 0 };
	const struct entelea_broker_storage *s = b->storage;
	struct broker_bytes bytes;
	entelea_result_t rc;
	uint8_t digest[32];

	rc = broker_shape(p);
	if (rc)
		return rc;
	if (b->blocked || !s || !s->runtime)
		return ENTELEA_E_STATE;
	if (p->subject != owner->subject_id || p->target.device != s->device_id)
		return ENTELEA_E_PERM;
	rc = broker_writer(b);
	if (!rc)
		rc = broker_encode(p, &bytes);
	if (rc)
		return rc;
	if (s->journal->sha256(bytes.data, bytes.size, e.digest))
		return ENTELEA_E_IO;
	prior = broker_find(b, p->request.request_id, p->idempotency_key);

	/*
	 * 命中任一索引后只返回原记录。不能重新获得执行权，
	 * 也不能让其他主体通过冲突错误探测一份不属于自己的回执。
	 */
	if (prior) {
		if (prior->owner.subject_id != owner->subject_id)
			return ENTELEA_E_PERM;
		if (!broker_same(&prior->owner, owner) ||
		    memcmp(prior->digest, e.digest, 32))
			return ENTELEA_E_CONFLICT;
		out->receipt = prior->receipt;
		out->replay = true;
		return ENTELEA_OK;
	}
	if (s->journal->sha256(p->arguments, p->length, digest))
		return ENTELEA_E_IO;
	if (memcmp(digest, p->digest, 32))
		return ENTELEA_E_INVALID_SIG;
	e.owner = *owner;
	e.proposal = *p;

	/*
	 * 两种格式共用旧索引的键位置。只有只读格式还需要还原
	 * 完整调用，再交给已有的 App 登记和窗口校验。
	 */
	e.call.idempotency_key = p->idempotency_key;
	if (!p->scope.purpose &&
	    entelea_action_envelope_decode(bytes.data, bytes.size, &e.call))
		return ENTELEA_E_INVALID;
	rc = broker_check(b, &e, true);
	if (!rc && p->cancel_id)
		rc = control(b, p);
	if (rc)
		return rc;

	/*
	 * 此处冻结原执行引用。服务重启会更换写入权，
	 * 迟到的执行或清理证据仍须携带这里保存的原始代次。
	 */
	e.view.ref = (struct entelea_broker_ref){
		s->device_id, s->source_id, p->request.request_id,
		p->target.generation, s->runtime->writer
	};
	rc = entelea_action_receipt_init(p->request.request_id,
					 s->source_id, &e.receipt);
	if (!rc)
		rc = broker_accept(b, &e, &bytes);
	if (!rc) {
		out->receipt = e.receipt;
		out->replay = false;
	}
	return rc;
}

entelea_result_t
entelea_broker_submit(struct entelea_broker *b,
		      const struct entelea_broker_context *c,
		      const struct entelea_broker_proposal *p,
		      struct entelea_admission *out)
{
	struct entelea_principal who;
	entelea_result_t rc;

	if (!b || !c || !p || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;
	rc = broker_shape(p);
	if (!rc)
		rc = caller(b, c, &who);
	if (!rc)
		rc = broker_binding(c, p);
	if (!rc)
		rc = broker_submit_locked(b, &who, p, out);
	return broker_leave(b, rc);
}

entelea_result_t
entelea_broker_cancel(struct entelea_broker *b,
		      const struct entelea_broker_context *c,
		      const struct entelea_broker_proposal *p,
		      struct entelea_admission *out)
{
	if (!p || p->flags != ENTELEA_OP_CANCEL)
		return ENTELEA_E_INVALID;
	return entelea_broker_submit(b, c, p, out);
}

/* 只尝试一次获取互斥权。慢路径正在写介质时立即返回忙，绝不自旋。 */
entelea_result_t
entelea_broker_enqueue(struct entelea_broker *b,
		       const struct entelea_broker_context *c,
		       const struct entelea_broker_proposal *p,
		       struct entelea_broker_ticket *ticket)
{
	struct entelea_principal who;
	struct entelea_broker_pending *q;
	entelea_result_t rc;
	uint64_t number;
	size_t i, end;

	if (!b || !c || !p || !ticket)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;
	rc = broker_shape(p);
	if (!rc)
		rc = caller(b, c, &who);
	if (!rc)
		rc = broker_binding(c, p);
	if (rc || b->blocked)
		return broker_leave(b, rc ? rc : ENTELEA_E_STATE);
	if (p->subject != who.subject_id)
		return broker_leave(b, ENTELEA_E_PERM);
	if (b->writer != b->storage->runtime->writer)
		return broker_leave(b, ENTELEA_E_STALE);
	/* 互斥区内只试算。找不到本类空位时不消耗排队号。 */
	rc = entelea_counter_next(b->serial, &number);
	if (rc)
		return broker_leave(b, rc);

	/*
	 * 两类排队位互不挤占。即使普通队列全部等候领取，
	 * 已有任务的取消提案仍有专用位置。
	 */
	i = p->cancel_id ? ENTELEA_BROKER_QUEUE : 0;
	end = i + (p->cancel_id ? ENTELEA_BROKER_CONTROLS :
		   ENTELEA_BROKER_QUEUE);
	for (; i < end; i++) {
		q = &b->queue[i];
		if (q->number)
			continue;
		q->owner = who;
		q->proposal = *p;
		b->serial = number;
		q->number = number;
		q->status = ENTELEA_PENDING;
		ticket->number = q->number;
		ticket->writer = b->storage->runtime->writer;
		return broker_leave(b, ENTELEA_OK);
	}
	return broker_leave(b, ENTELEA_E_BUSY);
}

/* 不能按空位下标调度，否则反复复用低位会饿死高位。 */
entelea_result_t broker_dequeue(struct entelea_broker *b, bool control)
{
	struct entelea_broker_pending *first = NULL;
	struct entelea_admission a;
	size_t i;

	for (i = 0; i < sizeof(b->queue) / sizeof(b->queue[0]); i++) {
		struct entelea_broker_pending *q = &b->queue[i];

		if (q->number && q->status == ENTELEA_PENDING &&
		    !!q->proposal.cancel_id == control &&
		    (!first || first->number > q->number))
			first = q;
	}
	if (!first)
		return ENTELEA_PENDING;

	/*
	 * 排队时只复制主体和提案。这里重新取得实时许可，
	 * 入队后发生的撤权或配置变更必须影响最终判定。
	 */
	first->status = broker_submit_locked(b, &first->owner,
					     &first->proposal, &a);
	if (!first->status) {
		first->receipt = a.receipt;
		first->replay = a.replay;
	}
	return first->status;
}

/*
 * 领取只转交当时的受理判定，不触发新一次准入。未决或无权领取时
 * 保留排队项。原调用的后续进展需要按请求号另行查询。
 */
entelea_result_t
entelea_broker_take(struct entelea_broker *b,
		    const struct entelea_broker_context *c,
		    struct entelea_broker_ticket ticket,
		    struct entelea_admission *out)
{
	struct entelea_principal who;
	entelea_result_t rc;
	size_t i;

	if (!b || !c || !out || !ticket.writer || !ticket.number)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;
	rc = caller(b, c, &who);
	if (rc || ticket.writer != b->storage->runtime->writer)
		return broker_leave(b, rc ? rc : ENTELEA_E_STALE);
	for (i = 0; i < sizeof(b->queue) / sizeof(b->queue[0]); i++) {
		struct entelea_broker_pending *q = &b->queue[i];

		if (q->number != ticket.number)
			continue;
		if (!broker_same(&who, &q->owner))
			return broker_leave(b, ENTELEA_E_PERM);
		rc = broker_binding(c, &q->proposal);
		if (rc)
			return broker_leave(b, rc);
		rc = q->status;
		if (!rc) {
			out->receipt = q->receipt;
			out->replay = q->replay;
		}
		/* 明确拒绝也算已领取。若写入应答不明，先按原请求号对账。 */
		if (rc != ENTELEA_PENDING)
			*q = (struct entelea_broker_pending){ 0 };
		return broker_leave(b, rc);
	}
	return broker_leave(b, ENTELEA_E_STALE);
}

entelea_result_t
entelea_broker_inspect(struct entelea_broker *b,
		       const struct entelea_broker_context *c, uint64_t id,
		       struct entelea_broker_view *out)
{
	struct entelea_admission_entry *e;
	struct entelea_principal who;
	entelea_result_t rc;

	if (!b || !c || !id || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(b))
		return ENTELEA_E_BUSY;
	rc = caller(b, c, &who);
	e = broker_find(b, id, 0);
	if (rc || !e || !broker_same(&who, &e->owner))
		return broker_leave(b, rc ? rc : ENTELEA_E_PERM);
	*out = e->view;
	out->receipt = e->receipt;
	out->uncertain |= b->blocked;
	/* 候选成功可能还缺回读。长度和整个缓冲区都必须裁掉。 */
	if (e->receipt.result != ENTELEA_OK ||
	    c->policy->key_id != e->proposal.key ||
	    memcmp(c->policy->auth_digest, e->proposal.auth, 32) ||
	    memcmp(c->policy->scope_digest, e->proposal.scope_digest, 32)) {
		out->length = 0;
		memset(out->data, 0, sizeof(out->data));
	}
	return broker_leave(b, ENTELEA_OK);
}
