/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"

#include <entelea/digest.h>
#include <entelea/encoding.h>

/*
 * 物理头为版本、末段位、序号、起始序号、总长、偏移和整笔摘要。
 * 每个段由 journal 另行封存。只有最后一段才发布逻辑事件。
 * 记录头选择结果字段的编码，和调用消息版本没有关联。
 */
enum {
	ADMISSION_ONLY = 1,
	SHIFTED_RESULTS = 2,
	SIGNED_RESULTS = 3,
};

#define SEGMENT_PREFIX (2 + 4 * 8)
#define SEGMENT_HEADER (SEGMENT_PREFIX + ENTELEA_SHA256_BYTES)
#define CHUNK (ENTELEA_JOURNAL_BYTES - SEGMENT_HEADER)
#define BODY_MAX (ENTELEA_BROKER_BYTES + 512)

/**
 * struct body - 一笔逻辑事件的有界读写缓冲
 * @data: 多段合并后的事件正文，不含物理头和介质封印。
 * @pos: 编码时是已写长度。恢复时先累计段长，再从零开始读字段。
 * @size: 编码时为容量，恢复时为首段声明的整笔长度。
 * @format: 恢复时从首段取得的格式号。现场追加一律写直接编码。
 * @reading: 为真时从缓冲区恢复字段，否则写入规范字节。
 * @invalid: 已发现越界或非法值。调用者必须丢弃这次试算。
 */
struct body {
	uint8_t data[BODY_MAX];
	size_t pos, size;
	uint8_t format;
	bool reading, invalid;
};

/* 固定长度的不透明字段按原顺序保存，读取目标不和暂存区重叠。 */
static void block(struct body *body, uint8_t *data, size_t length)
{
	if (body->invalid || !length)
		return;
	if (body->reading) {
		struct entelea_bytes input = { body->data, body->size }, part;

		body->invalid = entelea_bytes_read(input, length, &body->pos,
						&part);
		if (!body->invalid)
			memcpy(data, part.data, length);
	} else {
		struct entelea_bytes input = { data, length };
		struct entelea_buffer output = { body->data, body->size };

		body->invalid = entelea_bytes_write(input, output, &body->pos);
	}
}

/* 同一套字段顺序读写。首个失败锁定游标，不能再用后续字段补位。 */
static void word(struct body *body, uint64_t *value)
{
	struct entelea_bytes input = { body->data, body->size };
	struct entelea_buffer output = { body->data, body->size };

	if (body->invalid)
		return;
	if (body->reading)
		body->invalid = entelea_read_u64_be(input, &body->pos, value);
	else
		body->invalid = entelea_write_u64_be(output,
						     &body->pos, *value);
}

static void code(struct body *body, entelea_result_t *value)
{
	struct entelea_bytes input = { body->data, body->size };
	struct entelea_buffer output = { body->data, body->size };
	uint64_t old;

	if (body->invalid)
		return;
	if (!body->reading) {
		body->invalid = entelea_write_result_be(output,
			&body->pos, *value);
		return;
	}
	if (body->format == SIGNED_RESULTS) {
		body->invalid = entelea_read_result_be(input,
						       &body->pos, value);
		return;
	}

	/*
	 * 只有格式 2 使用八字节偏移值。先检查完整原值，绝不尝试
	 * 用另一种宽度重新读取，否则后续字段也会被错位解释。
	 */
	if (body->format != SHIFTED_RESULTS ||
	    entelea_read_u64_be(input, &body->pos, &old) || old > 17) {
		body->invalid = true;
		return;
	}
	*value = (entelea_result_t)old - 16;
}

static void reference(struct body *body, struct entelea_broker_ref *ref)
{
	word(body, &ref->device);
	word(body, &ref->source);
	word(body, &ref->request);
	word(body, &ref->generation);
	word(body, &ref->writer);
}

/*
 * 证据摘要覆盖执行引用、实际提交、回读判据、累计用量和有效结果。
 * 固定数组只记录有效前缀，避免尾部旧数据改变同一证明的摘要。
 */
static void proof_fields(struct body *body,
			 struct entelea_broker_evidence *evidence)
{
	uint64_t kind = evidence->kind;
	uint64_t confirmed = evidence->confirmed;
	uint64_t length = evidence->length;
	size_t i;

	reference(body, &evidence->ref);
	word(body, &evidence->sequence);
	word(body, &kind);
	word(body, &evidence->ticks);
	word(body, &evidence->epoch);
	word(body, &evidence->clock_id);
	word(body, &evidence->revision);
	block(body, evidence->command, 32);
	word(body, &evidence->submission);
	word(body, &evidence->channel);
	word(body, &evidence->sensor);
	word(body, &evidence->observation);
	word(body, &confirmed);
	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		word(body, &evidence->usage.value[i]);
	word(body, &evidence->scope.purpose);
	word(body, &evidence->scope.origin);
	word(body, &evidence->scope.destination);
	word(body, &evidence->scope.category);
	word(body, &evidence->scope.filter);
	word(body, &evidence->scope.zone);
	code(body, &evidence->result);
	word(body, &length);
	/* 先检查原始宽度，防止非布尔值或过长结果经转换后看似有效。 */
	if (confirmed > 1 || kind > UINT32_MAX ||
	    length > sizeof(evidence->data)) {
		body->invalid = true;
		return;
	}
	evidence->kind = (uint32_t)kind;
	evidence->confirmed = confirmed != 0;
	evidence->length = (size_t)length;
	block(body, evidence->data, evidence->length);
}

/*
 * 此处保存的是受理当时的可信快照。重启后仍需按原时基、命令、
 * 观测窗口和停止条件解释历史事实，不能套用重启后的目录。
 */
static void accepted(struct body *body, struct entelea_admission_entry *entry)
{
	struct entelea_principal *owner = &entry->owner;
	uint64_t clock = entry->timebase.clock_id, coop = entry->cooperative;

	word(body, &owner->device_id);
	word(body, &owner->subject_id);
	word(body, &owner->instance_id);
	word(body, &owner->generation);
	word(body, &owner->credential_revision);
	word(body, &owner->security_revision);
	word(body, &owner->revocation_epoch);
	word(body, &owner->scope_id);
	word(body, &clock);
	word(body, &entry->timebase.ticks_per_second);
	word(body, &entry->timebase.epoch);
	word(body, &entry->revision);
	word(body, &entry->channel);
	word(body, &entry->sensor);
	word(body, &entry->window);
	word(body, &entry->interval);
	word(body, &entry->stop_window);
	word(body, &entry->missing);
	word(body, &coop);
	block(body, entry->command, 32);
	if (!clock || clock > UINT32_MAX || coop > 1)
		body->invalid = true;
	entry->cooperative = coop != 0;
	entry->timebase.clock_id = (uint32_t)clock;
	entry->timebase.valid = true;
	entry->observed.clock_id = (uint32_t)clock;
}

/* 每笔事件只关联既有调用摘要，不允许凭新的证据替换授权对象。 */
static void header(struct body *body, struct entelea_admission_entry *entry,
		   struct broker_event *event)
{
	word(body, &event->type);
	reference(body, &entry->view.ref);
	block(body, entry->digest, 32);
	word(body, &event->ticks);
	code(body, &event->cause);
}

/* 始终为在途任务保留停止、结果、确认、清理和一个待补的证明。 */
static size_t reserve(const struct entelea_broker *broker)
{
	size_t i, required = 0, controls = 0;

	for (i = 0; i < broker->count; i++) {
		const struct entelea_admission_entry *entry =
			&broker->entries[i];

		if (entry->proposal.cancel_id) {
			controls++;
			if (!entry->view.released)
				required += 2;
		} else if (!entry->view.released) {
			/*
			 * 普通在途项为停止、结果、消费确认、清理和补证留位。
			 * 未结算时还要容纳调度、关权及提交或回读的后续记录。
			 */
			required += 5;
			if (entry->receipt.result == ENTELEA_PENDING)
				required += 3;
		}
	}
	return required + 5 * (ENTELEA_BROKER_CONTROLS - controls);
}

/*
 * 先检查整笔所需空间，再逐段追加。committed_floor 每次只增加
 * 已确认的一条物理记录。中途出错可能留下已提交的孤立前缀，
 * 故障后须重读双副本，不能从出错的偏移直接续写。
 */
static entelea_result_t append(struct entelea_broker *broker, struct body *body,
			       bool ordinary)
{
	const struct entelea_journal *journal = broker->storage->journal;
	struct entelea_journal_record record = { 0 };
	struct entelea_buffer segment = { record.data, SEGMENT_PREFIX };
	size_t first = broker->committed_floor, left;
	size_t offset = 0, parts = (body->pos + CHUNK - 1) / CHUNK;
	uint8_t *data = record.data;
	entelea_result_t rc;
	bool unknown;

	if (body->invalid)
		return ENTELEA_E_RANGE;
	if (first > journal->capacity)
		return ENTELEA_E_CONFLICT;
	left = journal->capacity - first;
	if (parts > left || (ordinary && reserve(broker) > left - parts))
		return ENTELEA_E_NOMEM;
	if (journal->sha256(body->data, body->pos, data + SEGMENT_PREFIX))
		return ENTELEA_E_IO;
	while (offset < body->pos) {
		size_t pos = 2, chunk_size = body->pos - offset;

		if (chunk_size > CHUNK)
			chunk_size = CHUNK;

		/*
		 * 版本和末段位各一字节，后接四个大端整数。
		 * 每段携带同一个整笔摘要，只有末段才能发布逻辑事件。
		 */
		data[0] = SIGNED_RESULTS;
		data[1] = offset + chunk_size == body->pos;
		if (entelea_write_u64_be(segment, &pos,
					 broker->committed_floor + 1) ||
		    entelea_write_u64_be(segment, &pos, first + 1) ||
		    entelea_write_u64_be(segment, &pos, body->pos) ||
		    entelea_write_u64_be(segment, &pos, offset))
			return ENTELEA_E_RANGE;
		memcpy(data + SEGMENT_HEADER, body->data + offset, chunk_size);
		record.size = SEGMENT_HEADER + chunk_size;
		/* 每个物理追加前复核租约，介质提交还须受同一写栅栏保护。 */
		rc = broker_writer(broker);
		if (!rc)
			rc = entelea_journal_append(journal,
						    broker->committed_floor,
						    &record, SEGMENT_HEADER,
						    &unknown);
		if (rc) {
			/*
			 * 即使只写了一部分也暂停新受理，保持原已确认下界。
			 * 写失败统一隔离，不根据回调错误推测提交点。
			 */
			broker->blocked = true;
			if (broker->storage_failures < UINT64_MAX)
				broker->storage_failures++;
			return rc;
		}
		broker->committed_floor++;
		offset += chunk_size;
	}
	return ENTELEA_OK;
}

/*
 * 在独占区内试插入。受理时和恢复时都要检查唯一性、保留控制索引
 * 并重算整棵请求树。试算失败时撤掉候选项，不移动已发布的前缀。
 */
static entelea_result_t insert(struct entelea_broker *broker,
			       const struct entelea_admission_entry *entry)
{
	size_t i, controls = 0;
	entelea_result_t rc;

	if (broker_find(broker, entry->receipt.request_id,
			entry->proposal.idempotency_key))
		return ENTELEA_E_CONFLICT;
	for (i = 0; i < broker->count; i++)
		controls += !!broker->entries[i].proposal.cancel_id;
	if (entry->proposal.cancel_id ? controls >= ENTELEA_BROKER_CONTROLS :
	    broker->count - controls >= ENTELEA_BROKER_CAPACITY)
		return ENTELEA_E_NOMEM;
	broker->entries[broker->count++] = *entry;
	rc = broker_account(broker);
	if (rc)
		broker->count--;
	return rc;
}

/*
 * 此时插入只对持锁方可见。只有包含规范调用和授权快照的整笔
 * 记录写入成功，调用者才可向外返回初始回执。
 */
entelea_result_t broker_accept(struct entelea_broker *broker,
			       struct entelea_admission_entry *entry,
			       const struct broker_bytes *bytes)
{
	struct body body = { .size = BODY_MAX };
	struct entelea_bytes call = { bytes->data, bytes->size };
	struct entelea_buffer target = { body.data, body.size };
	struct broker_event event = {
		.type = BROKER_ACCEPT, .ticks = entry->born,
	};
	entelea_result_t rc = insert(broker, entry);

	if (rc)
		return rc;
	header(&body, entry, &event);
	accepted(&body, entry);
	if (!body.invalid && entelea_bytes_write(call, target, &body.pos))
		body.invalid = true;
	rc = append(broker, &body, true);
	if (rc) {
		/* 不公开暂留项。提交存疑时保留预留下界，等待双副本重建。 */
		broker->count--;
		if (!broker->blocked)
			broker_account(broker);
	}
	return rc;
}

/*
 * 原始段和整笔校验值始终按落盘字节验证。去重只关心证明的内容。
 * 旧记录的八字节偏移值若直接参与去重，升级后重投同一份证明会
 * 得到不同摘要。仅对已经验证的旧证明重新投影，不改写原始记录。
 */
static entelea_result_t
proof_hash(const struct entelea_journal *journal, const struct body *body,
	   size_t start, const struct entelea_broker_evidence *evidence,
	   uint8_t hash[32])
{
	if (body->reading && body->format == SHIFTED_RESULTS) {
		struct entelea_broker_evidence copy = *evidence;
		struct body canonical = { .size = BODY_MAX };

		proof_fields(&canonical, &copy);
		if (canonical.invalid)
			return ENTELEA_E_CORRUPT;
		if (journal->sha256(canonical.data, canonical.pos, hash))
			return ENTELEA_E_IO;
	} else if (journal->sha256(body->data + start, body->pos - start,
				   hash)) {
		return ENTELEA_E_IO;
	}
	return ENTELEA_OK;
}

/* 在互斥区内试算，再恢复原值。只有落盘成功才发布新状态和额度。 */
static entelea_result_t publish(struct entelea_broker *broker,
				struct entelea_admission_entry *entry,
				const struct broker_event *event,
				struct body *body, size_t start)
{
	struct entelea_admission_entry candidate = *entry, saved = *entry;
	uint8_t hash[32] = { 0 };
	entelea_result_t rc;
	bool ordinary = event->proof.kind == ENTELEA_NEXT_ITEM;

	/*
	 * 去重时只散列证明本身。本机采信刻度可能因再次投递而改变，
	 * 把本机头部一起散列会误报同一证据冲突。
	 */
	if (event->type == BROKER_PROOF) {
		rc = proof_hash(broker->storage->journal, body,
				start, &event->proof,
				hash);
		if (rc)
			return rc;
	}
	rc = broker_apply(broker, &candidate, event, hash);
	if (rc)
		return rc;

	/*
	 * 试算整个服务的额度，包括候选项对父级和兄弟项的影响。
	 * 追加前还原可见状态，这样介质出错也不会泄露候选结果。
	 */
	*entry = candidate;
	rc = broker_account(broker);
	*entry = saved;
	broker_account(broker);
	if (!rc && !body->reading) {
		/* 持续操作先给本项的实际提交和回读各留一条，再发许可。 */
		if (ordinary && broker->storage->journal->capacity -
		    broker->committed_floor < reserve(broker) + 3)
			return ENTELEA_E_NOMEM;
		rc = append(broker, body, ordinary);
	}
	if (!rc) {
		*entry = candidate;
		rc = broker_account(broker);
	}
	return rc;
}

/*
 * 先复制待记录事件，避免编码器与原始输入共享可写字段。
 * start 标记证据起点，供现场和恢复路径以相同范围计算摘要。
 */
entelea_result_t broker_record(struct entelea_broker *broker,
			       struct entelea_admission_entry *entry,
			       const struct broker_event *event)
{
	struct broker_event copy = *event;
	struct body body = { .size = BODY_MAX };
	size_t start;

	if (broker->blocked)
		return ENTELEA_E_STATE;
	header(&body, entry, &copy);
	start = body.pos;
	if (copy.type == BROKER_PROOF)
		proof_fields(&body, &copy.proof);
	if (body.invalid)
		return ENTELEA_E_RANGE;
	return publish(broker, entry, &copy, &body, start);
}

/*
 * 完整消息能解码仍不够。还要核对受理时的期限、执行引用、
 * 主体、整笔调用摘要和参数摘要，防止把合法片段接到另一笔请求。
 */
static entelea_result_t load_call(struct entelea_broker *broker,
				  struct body *body,
				  struct entelea_admission_entry *entry)
{
	struct entelea_broker_proposal *proposal = &entry->proposal;
	const struct entelea_journal *journal = broker->storage->journal;
	const struct entelea_broker_ref *ref = &entry->view.ref;
	uint8_t hash[32];
	size_t length;

	accepted(body, entry);
	length = body->size - body->pos;
	if (body->invalid || !ref->writer || !entry->revision ||
	    !entry->stop_window ||
	    !entry->owner.instance_id || !entry->owner.generation ||
	    !entry->owner.credential_revision ||
	    !entry->owner.security_revision ||
	    !entry->owner.revocation_epoch || !entry->owner.scope_id ||
	    entelea_broker_decode(body->data + body->pos, length, proposal) ||
	    entelea_action_deadline_check(proposal->request.deadline,
					  &entry->timebase,
					  entry->observed, &entry->timebase,
					  &entry->timebase))
		return ENTELEA_E_CORRUPT;
	if (journal->sha256(body->data + body->pos, length, hash))
		return ENTELEA_E_IO;
	if (memcmp(hash, entry->digest, 32) ||
	    proposal->subject != entry->owner.subject_id ||
	    proposal->target.device != ref->device ||
	    entry->owner.device_id != ref->device ||
	    proposal->target.generation != ref->generation ||
	    proposal->request.request_id != ref->request ||
	    entelea_action_receipt_init(ref->request, ref->source,
					&entry->receipt))
		return ENTELEA_E_CONFLICT;
	if (journal->sha256(proposal->arguments, proposal->length, hash))
		return ENTELEA_E_IO;
	if (memcmp(hash, proposal->digest, 32))
		return ENTELEA_E_CORRUPT;
	entry->call.idempotency_key = proposal->idempotency_key;
	if (!proposal->scope.purpose &&
	    entelea_action_envelope_decode(body->data + body->pos,
					   length, &entry->call))
		return ENTELEA_E_CORRUPT;
	return insert(broker, entry);
}

/*
 * 非受理事件只能附加到已存在且绑定一致的请求。恢复复用相同
 * 状态迁移与资源核算，并重新验真外部证据，绝不调用执行端。
 */
static entelea_result_t replay(struct entelea_broker *broker, struct body *body)
{
	struct entelea_admission_entry saved = { 0 }, *entry;
	const struct entelea_broker_ref *ref = &saved.view.ref;
	struct broker_event event = { 0 };
	size_t start;
	entelea_result_t rc;

	body->pos = 0;
	header(body, &saved, &event);
	if (body->invalid)
		return ENTELEA_E_CORRUPT;
	if (ref->device != broker->storage->device_id ||
	    ref->source != broker->storage->source_id)
		return ENTELEA_E_CONFLICT;
	if (event.type == BROKER_ACCEPT && !event.cause) {
		saved.born = event.ticks;
		saved.observed.ticks = saved.born;
		return load_call(broker, body, &saved);
	}
	entry = broker_find(broker, ref->request, 0);
	if (!entry || memcmp(entry->digest, saved.digest, 32) ||
	    ref->writer != entry->view.ref.writer ||
	    ref->generation != entry->view.ref.generation)
		return ENTELEA_E_CONFLICT;
	start = body->pos;
	if (event.type == BROKER_PROOF) {
		proof_fields(body, &event.proof);
		if (body->invalid)
			return ENTELEA_E_CORRUPT;
		if (!broker->storage->runtime->verify)
			return ENTELEA_E_UNAVAILABLE;
		rc = broker_status(broker->storage->runtime->verify(
			broker->storage->runtime->context, &event.proof));
		if (rc)
			return rc;
	}

	/*
	 * 拒绝未解释的尾部字段和倒退的入账刻度。
	 * 历史证明可以迟到，记录本身的本机时序不能倒退。
	 */
	if (body->pos != body->size || event.ticks < entry->observed.ticks)
		return ENTELEA_E_CORRUPT;
	rc = publish(broker, entry, &event, body, start);
	return rc == ENTELEA_PENDING ? ENTELEA_E_CONFLICT : rc;
}

/* 原受理没有写入代次，不为其制造派发记录。零代次只可核对旧受理。 */
static entelea_result_t import_old(struct entelea_broker *broker, size_t index)
{
	struct entelea_admission_entry entry = { 0 };
	struct entelea_call_bytes bytes;
	entelea_result_t rc = entelea_admission_load(broker->storage,
						     index, &entry);

	if (rc)
		return rc;
	broker_import(&entry.call, &entry.proposal);
	entelea_call_encode(&entry.call, &bytes);
	if (broker->storage->journal->sha256(bytes.data, bytes.size,
					     entry.digest))
		return ENTELEA_E_IO;
	entry.legacy = true;
	entry.born = entry.observed.ticks;
	entry.view.ref = (struct entelea_broker_ref){
		entry.owner.device_id, entry.receipt.source_id,
			entry.receipt.request_id,
		entry.call.target.generation, 0
	};
	return insert(broker, &entry);
}

/* 记录头固定为 32 字节整笔摘要，不能拿首段校验值代替。 */
static bool body_matches(const uint8_t *expected, const uint8_t *actual)
{
	struct entelea_digest_ref saved = {
		.algorithm_id = ENTELEA_DIGEST_SHA256,
		.byte_length = ENTELEA_SHA256_BYTES,
		.bytes = { expected, ENTELEA_SHA256_BYTES },
	};
	struct entelea_digest_ref computed = saved;
	bool same;

	computed.bytes.data = actual;
	return !entelea_digest_equal(&saved, &computed, &same) && same;
}

/**
 * struct replay_record - 扫描物理分段时保留的一笔逻辑事件
 * @body: 只按已验证的段长追加，完整后从头解码。
 * @origin: 首段在账本中从 1 开始的物理序号，续段必须引用同一序号。
 * @digest: 首段携带的整笔摘要，各段须一致，末段到齐后再按正文复算。
 *
 * 缓冲区只在本次恢复中使用。新首段可替换未发布的前缀，不能把两个
 * 不同事务的片段拼接为可重放事件。
 */
struct replay_record {
	struct body body;
	uint64_t origin;
	uint8_t digest[ENTELEA_SHA256_BYTES];
};

/*
 * journal 已核实单段封印和两个副本。此处再核对它在逻辑事件中的位置。
 * number 和 origin 从 1 开始，offset 是从 0 开始的字节偏移。
 */
static entelea_result_t
append_segment(struct replay_record *pending,
	       const struct entelea_journal_record *record, size_t index)
{
	struct body *body = &pending->body;
	const uint8_t *data = record->data;
	struct entelea_bytes segment = { data, SEGMENT_PREFIX };
	uint64_t number, origin, total, offset;
	size_t pos = 2, length;

	if (record->size <= SEGMENT_HEADER ||
	    entelea_read_u64_be(segment, &pos, &number) ||
	    entelea_read_u64_be(segment, &pos, &origin) ||
	    entelea_read_u64_be(segment, &pos, &total) ||
	    entelea_read_u64_be(segment, &pos, &offset) ||
	    number != index + 1 || total > BODY_MAX)
		return ENTELEA_E_CORRUPT;

	if (!offset) {
		pending->origin = number;
		body->format = data[0];
		body->pos = 0;
		body->size = (size_t)total;
		memcpy(pending->digest, data + SEGMENT_PREFIX,
		       sizeof(pending->digest));
	}
	/* 非末段必须写满。先查剩余空间，再计算末段位置和复制长度。 */
	length = record->size - SEGMENT_HEADER;
	if (data[0] != body->format || origin != pending->origin ||
	    offset != body->pos || total != body->size ||
	    length > body->size - body->pos ||
	    data[1] != (body->pos + length == body->size) ||
	    (!data[1] && length != CHUNK) ||
	    memcmp(pending->digest, data + SEGMENT_PREFIX,
		   sizeof(pending->digest)))
		return ENTELEA_E_CORRUPT;

	memcpy(body->data + body->pos, data + SEGMENT_HEADER, length);
	body->pos += length;
	return ENTELEA_OK;
}

/* 整笔摘要通过后才允许重建索引、回执及额度。途中失败直接停止扫描。 */
static entelea_result_t
replay_complete(struct entelea_broker *broker, struct replay_record *pending)
{
	const struct entelea_journal *journal = broker->storage->journal;
	struct body *body = &pending->body;
	uint8_t actual[ENTELEA_SHA256_BYTES];
	entelea_result_t rc;

	if (journal->sha256(body->data, body->size, actual))
		return ENTELEA_E_IO;
	if (!body_matches(pending->digest, actual))
		return ENTELEA_E_CORRUPT;
	rc = replay(broker, body);
	if (rc)
		return rc;

	/* 已发布事件不能再接续段。下一个首段会重设格式、总长和摘要。 */
	body->size = 0;
	body->pos = 0;
	return ENTELEA_OK;
}

/*
 * 账本格式只能向前升级。latest 约束整份账本，pending.body.format
 * 约束单笔事件。扫描结束时若只见到未完成前缀，保留提交下界但不发布。
 */
static entelea_result_t scan(struct entelea_broker *broker, size_t count)
{
	const struct entelea_journal *journal = broker->storage->journal;
	struct replay_record pending = { .body.reading = true };
	struct entelea_journal_record record;
	uint8_t latest = ADMISSION_ONLY;
	entelea_result_t rc;
	size_t i;

	for (i = 0; i < count; i++) {
		rc = entelea_journal_read(journal, i, &record);
		if (rc)
			return rc;
		if (!record.size || record.data[0] < latest ||
		    record.data[0] > SIGNED_RESULTS)
			return ENTELEA_E_CORRUPT;

		latest = record.data[0];
		if (latest == ADMISSION_ONLY) {
			rc = import_old(broker, i);
		} else {
			rc = append_segment(&pending, &record, i);
			if (!rc && record.data[1])
				rc = replay_complete(broker, &pending);
		}
		if (rc)
			return rc;
	}
	return ENTELEA_OK;
}

/*
 * 先关闭新准入，再按提交点顺序恢复。只有完整核对后才允许
 * 下调占用。部分恢复失败时保留每一维的较大值，防止误放额度。
 */
entelea_result_t broker_restore(struct entelea_broker *broker,
				const struct entelea_broker_storage *storage)
{
	size_t count, i, previous = broker->held_slots;
	struct entelea_cost prior = broker->charged;
	entelea_result_t rc;

	broker->blocked = true;
	broker->storage = storage;
	broker->writer = storage->runtime->writer;
	rc = broker_writer(broker);
	if (!rc)
		rc = entelea_journal_count(storage->journal, &count);
	if (rc)
		return rc;
	if (count < broker->committed_floor)
		return ENTELEA_E_CONFLICT;
	broker->committed_floor = count;
	broker->count = 0;

	/*
	 * 排队凭据只在原内存队列中有效。清除队列但不回退序号，
	 * 同一进程重新恢复后也不能用旧凭据领取下一笔判定。
	 */
	memset(broker->queue, 0, sizeof(broker->queue));
	rc = scan(broker, count);
	for (i = 0; i < broker->count; i++)
		broker->entries[i].restored = true;
	if (rc) {
		if (broker->held_slots < previous)
			broker->held_slots = previous;
		for (i = 0; i < ENTELEA_COST_COUNT; i++)
			if (broker->charged.value[i] < prior.value[i])
				broker->charged.value[i] = prior.value[i];
		broker->held.cpu_us = broker->charged.value[0];
		broker->held.memory_bytes = broker->charged.value[1];
		return rc;
	}
	rc = broker_account(broker);
	broker->blocked = rc != ENTELEA_OK;
	return rc;
}
