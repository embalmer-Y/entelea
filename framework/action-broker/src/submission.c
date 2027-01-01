/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

#include <entelea/counter.h>

/* 身份来自宿主通道。即使只排队或查询，也不能凭消息里的主体号代领。 */
static entelea_result_t caller(struct entelea_broker *broker,
			       const struct entelea_broker_context *context,
			       struct entelea_principal *principal)
{
	entelea_result_t rc = broker_identify(broker, context, principal);

	if (rc)
		return rc;
	if (context->source_id != broker->storage->source_id)
		return ENTELEA_E_PERM;
	return broker->storage->runtime ? ENTELEA_OK : ENTELEA_E_UNAVAILABLE;
}

/*
 * 主体身份由通道解析，提案内的凭据号和摘要只用于核对绑定。
 * 这一步通过后仍需按实际操作判权。
 */
entelea_result_t broker_binding(const struct entelea_broker_context *context,
				const struct entelea_broker_proposal *proposal)
{
	if (!proposal->key || proposal->key != context->policy->key_id)
		return ENTELEA_E_PERM;
	if (memcmp(context->policy->auth_digest, proposal->auth, 32) ||
	    memcmp(context->policy->scope_digest, proposal->scope_digest, 32))
		return ENTELEA_E_INVALID_SIG;
	return ENTELEA_OK;
}

/*
 * 取消请求已有自己的授权和去重键。这里另外核对被取消请求的
 * 设备、来源和实例代际，避免同号或实例槽复用导致误停。
 */
static entelea_result_t control(struct entelea_broker *broker,
				const struct entelea_broker_proposal *proposal)
{
	struct entelea_admission_entry *target;

	target = broker_find(broker, proposal->cancel_id, 0);

	if (!target || target->proposal.cancel_id ||
	    target->view.ref.generation != proposal->cancel_generation ||
	    target->view.ref.source != proposal->cancel_source ||
	    target->view.ref.device != proposal->target.device)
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
 * 直接提交和排队在读取通道身份前先检查字段表示。这里核对当前绑定，
 * 不访问介质，也不提前申请执行额度。成功后才能使用 principal。
 */
static entelea_result_t
check_caller(struct entelea_broker *broker,
	     const struct entelea_broker_context *context,
	     const struct entelea_broker_proposal *proposal,
	     struct entelea_principal *principal)
{
	entelea_result_t rc = broker_shape(proposal);

	if (!rc)
		rc = caller(broker, context, principal);
	if (rc)
		return rc;
	return broker_binding(context, proposal);
}

/*
 * 命中请求号或去重键时，先核对主体号再区分冲突，避免通过错误码探测
 * 他人记录。原样重投只复制已提交回执，不重新占用额度或获得调度权。
 */
static entelea_result_t
read_replay(const struct entelea_admission_entry *prior,
	    const struct entelea_principal *owner, const uint8_t *digest,
	    struct entelea_admission *out)
{
	if (prior->owner.subject_id != owner->subject_id)
		return ENTELEA_E_PERM;
	if (!broker_same(&prior->owner, owner) ||
	    memcmp(prior->digest, digest, sizeof(prior->digest)))
		return ENTELEA_E_CONFLICT;
	out->receipt = prior->receipt;
	out->replay = true;
	return ENTELEA_OK;
}

/*
 * 仅为新请求核实参数摘要和当前许可。entry 是持锁调用者的临时副本，
 * 其中已保存整份提案的摘要。任何失败都不能把部分字段发布到索引。
 */
static entelea_result_t
authorize_new(struct entelea_broker *broker,
	      const struct entelea_principal *owner,
	      const struct entelea_broker_proposal *proposal,
	      const struct broker_bytes *bytes,
	      struct entelea_admission_entry *entry)
{
	const struct entelea_journal *journal = broker->storage->journal;
	uint8_t digest[sizeof(proposal->digest)];
	entelea_result_t rc;

	if (journal->sha256(proposal->arguments, proposal->length, digest))
		return ENTELEA_E_IO;
	if (memcmp(digest, proposal->digest, sizeof(digest)))
		return ENTELEA_E_INVALID_SIG;
	entry->owner = *owner;
	entry->proposal = *proposal;

	/* 两种格式共用去重键位置。只读格式还要还原原调用以核对登记。 */
	entry->call.idempotency_key = proposal->idempotency_key;
	if (!proposal->scope.purpose &&
	    entelea_action_envelope_decode(bytes->data, bytes->size,
					   &entry->call))
		return ENTELEA_E_INVALID;
	rc = broker_check(broker, entry, true);
	if (!rc && proposal->cancel_id)
		rc = control(broker, proposal);
	return rc;
}

/*
 * 容量预留属于本机受理事务，不能提前调用执行端的 PREPARE。
 * 仅取消一次调用的控制项复用原执行记录，即使普通槽满也能继续。
 */
static entelea_result_t
reserve_and_accept(struct entelea_broker *broker,
		   struct entelea_admission_entry *entry,
		   const struct broker_bytes *bytes)
{
	const struct entelea_broker_runtime *ports = broker->storage->runtime;
	const struct entelea_broker_job job = {
		.ref = entry->view.ref, .proposal = &entry->proposal,
		.owner = &entry->owner, .revision = entry->revision,
		.command = entry->command,
	};
	enum entelea_reservation_outcome outcome;
	entelea_result_t rc;

	if (!ports->reserve || entry->proposal.cancel_id)
		return broker_accept(broker, entry, bytes);
	rc = broker_status(ports->reserve(ports->context, &job));
	if (rc)
		return rc;

	rc = broker_accept(broker, entry, bytes);
	outcome = ENTELEA_RESERVATION_COMMITTED;
	if (rc)
		outcome = broker->blocked ? ENTELEA_RESERVATION_UNCERTAIN :
			  ENTELEA_RESERVATION_ABORTED;
	ports->finish_reservation(ports->context, &job.ref, outcome);
	return rc;
}

/*
 * 写入者重启换代后，迟到的执行与清理证明仍须携带这里保存的原始引用。
 * 提交应答丢失时由 broker_accept 保留暂占，调用者不能取得成功副本。
 */
static entelea_result_t
commit_admission(struct entelea_broker *broker,
		 struct entelea_admission_entry *entry,
		 const struct broker_bytes *bytes,
		 struct entelea_admission *out)
{
	const struct entelea_broker_storage *storage = broker->storage;
	uint64_t request_id = entry->proposal.request.request_id;
	entelea_result_t rc;

	entry->view.ref = (struct entelea_broker_ref){
		.device = storage->device_id,
		.source = storage->source_id,
		.request = request_id,
		.generation = entry->proposal.target.generation,
		.writer = storage->runtime->writer,
	};
	rc = entelea_action_receipt_init(request_id, storage->source_id,
					 &entry->receipt);
	if (!rc)
		rc = reserve_and_accept(broker, entry, bytes);
	if (rc)
		return rc;
	out->receipt = entry->receipt;
	out->replay = false;
	return ENTELEA_OK;
}

/*
 * 同步提交、票据出队和只读入口在此汇合。整段查重、判权和写入共用
 * 调用者的独占权。只在这里分流重投和新请求，两者都要核对写入资格。
 */
entelea_result_t
broker_submit_locked(struct entelea_broker *broker,
		     const struct entelea_principal *owner,
		     const struct entelea_broker_proposal *proposal,
		     struct entelea_admission *out)
{
	const struct entelea_broker_storage *storage = broker->storage;
	const struct entelea_admission_entry *prior;
	struct entelea_admission_entry entry = { 0 };
	struct broker_bytes bytes;
	entelea_result_t rc;

	rc = broker_shape(proposal);
	if (rc)
		return rc;
	if (broker->blocked || !storage || !storage->runtime ||
	    broker_closing(broker))
		return ENTELEA_E_STATE;
	if (proposal->subject != owner->subject_id ||
	    proposal->target.device != storage->device_id)
		return ENTELEA_E_PERM;
	rc = broker_writer(broker);
	if (!rc)
		rc = broker_encode(proposal, &bytes);
	if (rc)
		return rc;
	if (storage->journal->sha256(bytes.data, bytes.size, entry.digest))
		return ENTELEA_E_IO;

	prior = broker_find(broker, proposal->request.request_id,
			    proposal->idempotency_key);
	if (prior)
		return read_replay(prior, owner, entry.digest, out);

	rc = authorize_new(broker, owner, proposal, &bytes, &entry);
	if (rc)
		return rc;
	return commit_admission(broker, &entry, &bytes, out);
}

entelea_result_t
entelea_broker_submit(struct entelea_broker *broker,
		      const struct entelea_broker_context *context,
		      const struct entelea_broker_proposal *proposal,
		      struct entelea_admission *out)
{
	struct entelea_principal principal;
	entelea_result_t rc;

	if (!broker || !context || !proposal || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	rc = check_caller(broker, context, proposal, &principal);
	if (!rc)
		rc = broker_submit_locked(broker, &principal, proposal, out);
	return broker_leave(broker, rc);
}

entelea_result_t
entelea_broker_cancel(struct entelea_broker *broker,
		      const struct entelea_broker_context *context,
		      const struct entelea_broker_proposal *proposal,
		      struct entelea_admission *out)
{
	if (!proposal || proposal->flags != ENTELEA_OP_CANCEL)
		return ENTELEA_E_INVALID;
	return entelea_broker_submit(broker, context, proposal, out);
}

/*
 * 每个仍缺席的保留组需要一位，已判定未领取的票据也占位。
 * 按数量计算避免乱序领取留下专用空洞。候选本身还需要一个空位。
 */
static bool room(struct entelea_broker *broker, enum entelea_queue_group group)
{
	bool child = group == ENTELEA_QUEUE_CHILD;
	bool brief = group == ENTELEA_QUEUE_SHORT;
	size_t i, free = 0;

	for (i = 0; i < ENTELEA_BROKER_QUEUE; i++) {
		const struct entelea_broker_pending *pending =
			&broker->queue[i];

		if (!pending->number) {
			free++;
			continue;
		}
		child |= pending->group == ENTELEA_QUEUE_CHILD;
		brief |= pending->group == ENTELEA_QUEUE_SHORT;
	}
	return free > (size_t)!child + (size_t)!brief;
}

/*
 * 宿主只为可信的短时或在途子调用保留普通队列容量。控制请求使用
 * 独立位置。未接入宿主的原装配继续共享全部普通位置。
 */
static entelea_result_t
select_group(struct entelea_broker *broker,
	     const struct entelea_broker_context *context,
	     const struct entelea_principal *principal,
	     const struct entelea_broker_proposal *proposal,
	     enum entelea_queue_group *group)
{
	const struct entelea_broker_storage *storage = broker->storage;
	const struct entelea_broker_host *host = storage->host;

	if (broker->blocked)
		return ENTELEA_E_STATE;
	if (proposal->subject != principal->subject_id)
		return ENTELEA_E_PERM;
	if (broker->writer != storage->runtime->writer)
		return ENTELEA_E_STALE;
	if (broker_closing(broker) ||
	    (broker_paused(broker) && !proposal->cancel_id))
		return ENTELEA_E_STATE;

	*group = ENTELEA_QUEUE_GENERAL;
	if (!host || proposal->cancel_id)
		return ENTELEA_OK;
	*group = host->classify(storage->runtime->context, context, principal,
				proposal);
	if (*group == ENTELEA_QUEUE_CHILD &&
	    !broker_live_parent(broker, proposal))
		*group = ENTELEA_QUEUE_GENERAL;
	return room(broker, *group) ? ENTELEA_OK : ENTELEA_E_BUSY;
}

/*
 * 先试算新票号，再找本类空位。找到后才发布提案和票号，失败时既不
 * 消耗序号也不改调用方的票据。已决但未领取的项仍占用原位置。
 */
static entelea_result_t
publish_ticket(struct entelea_broker *broker,
	       const struct entelea_principal *principal,
	       const struct entelea_broker_proposal *proposal,
	       enum entelea_queue_group group,
	       struct entelea_broker_ticket *ticket)
{
	bool control = proposal->cancel_id != 0;
	size_t start = control ? ENTELEA_BROKER_QUEUE : 0;
	size_t count = control ? ENTELEA_BROKER_CONTROLS : ENTELEA_BROKER_QUEUE;
	uint64_t number;
	entelea_result_t rc;
	size_t i;

	rc = entelea_counter_next(broker->serial, &number);
	if (rc)
		return rc;
	for (i = start; i < start + count; i++) {
		struct entelea_broker_pending *pending = &broker->queue[i];

		if (pending->number)
			continue;
		pending->group = group;
		pending->owner = *principal;
		pending->proposal = *proposal;
		broker->serial = number;
		pending->number = number;
		pending->status = ENTELEA_PENDING;
		ticket->number = number;
		ticket->writer = broker->storage->runtime->writer;
		return ENTELEA_OK;
	}
	return ENTELEA_E_BUSY;
}

/* 独占区只覆盖本地核验、选组和发布，争用立即返回。 */
entelea_result_t
entelea_broker_enqueue(struct entelea_broker *broker,
		       const struct entelea_broker_context *context,
		       const struct entelea_broker_proposal *proposal,
		       struct entelea_broker_ticket *ticket)
{
	struct entelea_principal principal;
	enum entelea_queue_group group;
	entelea_result_t rc;

	if (!broker || !context || !proposal || !ticket)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	rc = check_caller(broker, context, proposal, &principal);
	if (!rc)
		rc = select_group(broker, context, &principal, proposal,
				  &group);
	if (!rc)
		rc = publish_ticket(broker, &principal, proposal, group,
				    ticket);
	return broker_leave(broker, rc);
}

/* 不能按空位下标调度，否则反复复用低位会饿死高位。 */
entelea_result_t broker_dequeue(struct entelea_broker *broker, bool control)
{
	struct entelea_broker_pending *first = NULL;
	struct entelea_admission admission;
	size_t i;

	for (i = 0; i < sizeof(broker->queue) / sizeof(broker->queue[0]); i++) {
		struct entelea_broker_pending *pending = &broker->queue[i];

		if (pending->number && pending->status == ENTELEA_PENDING &&
		    !!pending->proposal.cancel_id == control &&
		    (!first || first->number > pending->number))
			first = pending;
	}
	if (!first || (!control && broker_paused(broker) &&
		       !broker_closing(broker)))
		return ENTELEA_PENDING;
	if (broker_closing(broker)) {
		/* 在同一轮明确拒绝所有尚未受理的票据。保留原主体和编号。 */
		for (i = 0; i <
		     sizeof(broker->queue) / sizeof(broker->queue[0]); i++)
			if (broker->queue[i].status == ENTELEA_PENDING)
				broker->queue[i].status = ENTELEA_E_NOT_SENT;
		return ENTELEA_OK;
	}

	/*
	 * 排队时只复制主体和提案。这里重新取得实时许可，
	 * 入队后发生的撤权或配置变更必须影响最终判定。
	 */
	first->status = broker_submit_locked(broker, &first->owner,
					     &first->proposal, &admission);
	if (!first->status) {
		first->receipt = admission.receipt;
		first->replay = admission.replay;
	}
	return first->status;
}

/*
 * 领取只转交当时的受理判定，不触发新一次准入。未决或无权领取时
 * 保留排队项。原调用的后续进展需要按请求号另行查询。
 */
entelea_result_t
entelea_broker_take(struct entelea_broker *broker,
		    const struct entelea_broker_context *context,
		    struct entelea_broker_ticket ticket,
		    struct entelea_admission *out)
{
	struct entelea_principal principal;
	entelea_result_t rc;
	size_t i;

	if (!broker || !context || !out || !ticket.writer || !ticket.number)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	rc = caller(broker, context, &principal);
	if (rc || ticket.writer != broker->storage->runtime->writer)
		return broker_leave(broker, rc ? rc : ENTELEA_E_STALE);
	for (i = 0; i < sizeof(broker->queue) / sizeof(broker->queue[0]); i++) {
		struct entelea_broker_pending *pending = &broker->queue[i];

		if (pending->number != ticket.number)
			continue;
		if (!broker_same(&principal, &pending->owner))
			return broker_leave(broker, ENTELEA_E_PERM);
		rc = broker_binding(context, &pending->proposal);
		if (rc)
			return broker_leave(broker, rc);
		rc = pending->status;
		if (!rc) {
			out->receipt = pending->receipt;
			out->replay = pending->replay;
		}
		/* 明确拒绝也算已领取。若写入应答不明，先按原请求号对账。 */
		if (rc != ENTELEA_PENDING)
			*pending = (struct entelea_broker_pending){ 0 };
		return broker_leave(broker, rc);
	}
	return broker_leave(broker, ENTELEA_E_STALE);
}

entelea_result_t
entelea_broker_inspect(struct entelea_broker *broker,
		       const struct entelea_broker_context *context,
		       uint64_t request_id,
		       struct entelea_broker_view *out)
{
	struct entelea_admission_entry *entry;
	struct entelea_principal principal;
	entelea_result_t rc;

	if (!broker || !context || !request_id || !out)
		return ENTELEA_E_INVALID;
	if (!broker_enter(broker))
		return ENTELEA_E_BUSY;
	rc = caller(broker, context, &principal);
	entry = broker_find(broker, request_id, 0);
	if (rc || !entry || !broker_same(&principal, &entry->owner))
		return broker_leave(broker, rc ? rc : ENTELEA_E_PERM);
	*out = entry->view;
	out->receipt = entry->receipt;
	out->uncertain |= broker->blocked;
	/* 候选成功可能还缺回读。长度和整个缓冲区都必须裁掉。 */
	if (entry->receipt.result != ENTELEA_OK ||
	    context->policy->key_id != entry->proposal.key ||
	    memcmp(context->policy->auth_digest, entry->proposal.auth, 32) ||
	    memcmp(context->policy->scope_digest, entry->proposal.scope_digest,
		   32)) {
		out->length = 0;
		memset(out->data, 0, sizeof(out->data));
	}
	return broker_leave(broker, ENTELEA_OK);
}
