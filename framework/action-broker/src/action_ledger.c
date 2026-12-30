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
static void block(struct body *m, uint8_t *p, size_t length)
{
	if (m->invalid || !length)
		return;
	if (m->reading) {
		struct entelea_bytes input = { m->data, m->size }, part;

		m->invalid = entelea_bytes_read(input, length, &m->pos,
						&part);
		if (!m->invalid)
			memcpy(p, part.data, length);
	} else {
		struct entelea_bytes input = { p, length };
		struct entelea_buffer output = { m->data, m->size };

		m->invalid = entelea_bytes_write(input, output, &m->pos);
	}
}

/* 同一套字段顺序读写。首个失败锁定游标，不能再用后续字段补位。 */
static void word(struct body *m, uint64_t *p)
{
	struct entelea_bytes input = { m->data, m->size };
	struct entelea_buffer output = { m->data, m->size };

	if (m->invalid)
		return;
	if (m->reading)
		m->invalid = entelea_read_u64_be(input, &m->pos, p);
	else
		m->invalid = entelea_write_u64_be(output, &m->pos, *p);
}

static void code(struct body *m, entelea_result_t *p)
{
	struct entelea_bytes input = { m->data, m->size };
	struct entelea_buffer output = { m->data, m->size };
	uint64_t old;

	if (m->invalid)
		return;
	if (!m->reading) {
		m->invalid = entelea_write_result_be(output, &m->pos, *p);
		return;
	}
	if (m->format == SIGNED_RESULTS) {
		m->invalid = entelea_read_result_be(input, &m->pos, p);
		return;
	}

	/*
	 * 只有格式 2 使用八字节偏移值。先检查完整原值，绝不尝试
	 * 用另一种宽度重新读取，否则后续字段也会被错位解释。
	 */
	if (m->format != SHIFTED_RESULTS ||
	    entelea_read_u64_be(input, &m->pos, &old) || old > 17) {
		m->invalid = true;
		return;
	}
	*p = (entelea_result_t)old - 16;
}

static void reference(struct body *m, struct entelea_broker_ref *ref)
{
	word(m, &ref->device);
	word(m, &ref->source);
	word(m, &ref->request);
	word(m, &ref->generation);
	word(m, &ref->writer);
}

/*
 * 证据摘要覆盖执行引用、实际提交、回读判据、累计用量和有效结果。
 * 固定数组只记录有效前缀，避免尾部旧数据改变同一证明的摘要。
 */
static void proof_fields(struct body *m, struct entelea_broker_evidence *p)
{
	uint64_t kind = p->kind, yes = p->confirmed, length = p->length;
	size_t i;

	reference(m, &p->ref);
	word(m, &p->sequence);
	word(m, &kind);
	word(m, &p->ticks);
	word(m, &p->epoch);
	word(m, &p->clock_id);
	word(m, &p->revision);
	block(m, p->command, 32);
	word(m, &p->submission);
	word(m, &p->channel);
	word(m, &p->sensor);
	word(m, &p->observation);
	word(m, &yes);
	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		word(m, &p->usage.value[i]);
	word(m, &p->scope.purpose);
	word(m, &p->scope.origin);
	word(m, &p->scope.destination);
	word(m, &p->scope.category);
	word(m, &p->scope.filter);
	word(m, &p->scope.zone);
	code(m, &p->result);
	word(m, &length);
	/* 先检查原始宽度，防止非布尔值或过长结果经转换后看似有效。 */
	if (yes > 1 || kind > UINT32_MAX || length > sizeof(p->data)) {
		m->invalid = true;
		return;
	}
	p->kind = (uint32_t)kind;
	p->confirmed = yes != 0;
	p->length = (size_t)length;
	block(m, p->data, p->length);
}

/*
 * 此处保存的是受理当时的可信快照。重启后仍需按原时基、命令、
 * 观测窗口和停止条件解释历史事实，不能套用重启后的目录。
 */
static void accepted(struct body *m, struct entelea_admission_entry *e)
{
	struct entelea_principal *a = &e->owner;
	uint64_t clock = e->timebase.clock_id, coop = e->cooperative;

	word(m, &a->device_id);
	word(m, &a->subject_id);
	word(m, &a->instance_id);
	word(m, &a->generation);
	word(m, &a->credential_revision);
	word(m, &a->security_revision);
	word(m, &a->revocation_epoch);
	word(m, &a->scope_id);
	word(m, &clock);
	word(m, &e->timebase.ticks_per_second);
	word(m, &e->timebase.epoch);
	word(m, &e->revision);
	word(m, &e->channel);
	word(m, &e->sensor);
	word(m, &e->window);
	word(m, &e->interval);
	word(m, &e->stop_window);
	word(m, &e->missing);
	word(m, &coop);
	block(m, e->command, 32);
	if (!clock || clock > UINT32_MAX || coop > 1)
		m->invalid = true;
	e->cooperative = coop != 0;
	e->timebase.clock_id = (uint32_t)clock;
	e->timebase.valid = true;
	e->observed.clock_id = (uint32_t)clock;
}

/* 每笔事件只关联既有调用摘要，不允许凭新的证据替换授权对象。 */
static void header(struct body *m, struct entelea_admission_entry *e,
		   struct broker_event *event)
{
	word(m, &event->type);
	reference(m, &e->view.ref);
	block(m, e->digest, 32);
	word(m, &event->ticks);
	code(m, &event->cause);
}

/* 始终为在途任务保留停止、结果、确认、清理和一个待补的证明。 */
static size_t reserve(const struct entelea_broker *b)
{
	size_t i, n = 0, controls = 0;

	for (i = 0; i < b->count; i++) {
		const struct entelea_admission_entry *e = &b->entries[i];

		if (e->proposal.cancel_id) {
			controls++;
			if (!e->view.released)
				n += 2;
		} else if (!e->view.released) {
			/*
			 * 普通在途项为停止、结果、消费确认、清理和补证留位。
			 * 未结算时还要容纳调度、关权及提交或回读的后续记录。
			 */
			n += 5;
			if (e->receipt.result == ENTELEA_PENDING)
				n += 3;
		}
	}
	return n + 5 * (ENTELEA_BROKER_CONTROLS - controls);
}

/*
 * 先检查整笔所需空间，再逐段追加。committed_floor 每次只增加
 * 已确认的一条物理记录。中途出错可能留下已提交的孤立前缀，
 * 故障后须重读双副本，不能从出错的偏移直接续写。
 */
static entelea_result_t append(struct entelea_broker *b, struct body *m,
			       bool ordinary)
{
	const struct entelea_journal *j = b->storage->journal;
	struct entelea_journal_record record = { 0 };
	struct entelea_buffer hdr = { record.data, SEGMENT_PREFIX };
	size_t first = b->committed_floor, left;
	size_t offset = 0, parts = (m->pos + CHUNK - 1) / CHUNK;
	uint8_t *p = record.data;
	entelea_result_t rc;
	bool unknown;

	if (m->invalid)
		return ENTELEA_E_RANGE;
	if (first > j->capacity)
		return ENTELEA_E_CONFLICT;
	left = j->capacity - first;
	if (parts > left || (ordinary && reserve(b) > left - parts))
		return ENTELEA_E_NOMEM;
	if (j->sha256(m->data, m->pos, p + SEGMENT_PREFIX))
		return ENTELEA_E_IO;
	while (offset < m->pos) {
		size_t pos = 2, n = m->pos - offset;

		if (n > CHUNK)
			n = CHUNK;

		/*
		 * 版本和末段位各一字节，后接四个大端整数。
		 * 每段携带同一个整笔摘要，只有末段才能发布逻辑事件。
		 */
		p[0] = SIGNED_RESULTS;
		p[1] = offset + n == m->pos;
		if (entelea_write_u64_be(hdr, &pos, b->committed_floor + 1) ||
		    entelea_write_u64_be(hdr, &pos, first + 1) ||
		    entelea_write_u64_be(hdr, &pos, m->pos) ||
		    entelea_write_u64_be(hdr, &pos, offset))
			return ENTELEA_E_RANGE;
		memcpy(p + SEGMENT_HEADER, m->data + offset, n);
		record.size = SEGMENT_HEADER + n;
		/* 每个物理追加前复核租约，介质提交还须受同一写栅栏保护。 */
		rc = broker_writer(b);
		if (!rc)
			rc = entelea_journal_append(j, b->committed_floor,
						    &record, SEGMENT_HEADER,
						    &unknown);
		if (rc) {
			/*
			 * 即使只写了一部分也暂停新受理，保持原已确认下界。
			 * 写失败统一隔离，不根据回调错误推测提交点。
			 */
			b->blocked = true;
			if (b->storage_failures < UINT64_MAX)
				b->storage_failures++;
			return rc;
		}
		b->committed_floor++;
		offset += n;
	}
	return ENTELEA_OK;
}

/*
 * 在独占区内试插入。受理时和恢复时都要检查唯一性、保留控制索引
 * 并重算整棵请求树。试算失败时撤掉候选项，不移动已发布的前缀。
 */
static entelea_result_t insert(struct entelea_broker *b,
			       const struct entelea_admission_entry *e)
{
	size_t i, controls = 0;
	entelea_result_t rc;

	if (broker_find(b, e->receipt.request_id, e->proposal.idempotency_key))
		return ENTELEA_E_CONFLICT;
	for (i = 0; i < b->count; i++)
		controls += !!b->entries[i].proposal.cancel_id;
	if (e->proposal.cancel_id ? controls >= ENTELEA_BROKER_CONTROLS :
	    b->count - controls >= ENTELEA_BROKER_CAPACITY)
		return ENTELEA_E_NOMEM;
	b->entries[b->count++] = *e;
	rc = broker_account(b);
	if (rc)
		b->count--;
	return rc;
}

/*
 * 此时插入只对持锁方可见。只有包含规范调用和授权快照的整笔
 * 记录写入成功，调用者才可向外返回初始回执。
 */
entelea_result_t broker_accept(struct entelea_broker *b,
			       struct entelea_admission_entry *e,
			       const struct broker_bytes *bytes)
{
	struct body m = { .size = BODY_MAX };
	struct entelea_bytes call = { bytes->data, bytes->size };
	struct entelea_buffer target = { m.data, m.size };
	struct broker_event event = { .type = BROKER_ACCEPT, .ticks = e->born };
	entelea_result_t rc = insert(b, e);

	if (rc)
		return rc;
	header(&m, e, &event);
	accepted(&m, e);
	if (!m.invalid && entelea_bytes_write(call, target, &m.pos))
		m.invalid = true;
	rc = append(b, &m, true);
	if (rc) {
		/* 不公开暂留项。提交存疑时保留预留下界，等待双副本重建。 */
		b->count--;
		if (!b->blocked)
			broker_account(b);
	}
	return rc;
}

/*
 * 原始段和整笔校验值始终按落盘字节验证。去重只关心证明的内容。
 * 旧记录的八字节偏移值若直接参与去重，升级后重投同一份证明会
 * 得到不同摘要。仅对已经验证的旧证明重新投影，不改写原始记录。
 */
static entelea_result_t
proof_hash(const struct entelea_journal *journal, const struct body *m,
	   size_t start, const struct entelea_broker_evidence *proof,
	   uint8_t hash[32])
{
	if (m->reading && m->format == SHIFTED_RESULTS) {
		struct entelea_broker_evidence copy = *proof;
		struct body canonical = { .size = BODY_MAX };

		proof_fields(&canonical, &copy);
		if (canonical.invalid)
			return ENTELEA_E_CORRUPT;
		if (journal->sha256(canonical.data, canonical.pos, hash))
			return ENTELEA_E_IO;
	} else if (journal->sha256(m->data + start, m->pos - start, hash)) {
		return ENTELEA_E_IO;
	}
	return ENTELEA_OK;
}

/* 在互斥区内试算，再恢复原值。只有落盘成功才发布新状态和额度。 */
static entelea_result_t publish(struct entelea_broker *b,
				struct entelea_admission_entry *e,
				const struct broker_event *event,
				struct body *m, size_t start)
{
	struct entelea_admission_entry candidate = *e, saved = *e;
	uint8_t hash[32] = { 0 };
	entelea_result_t rc;
	bool ordinary = event->proof.kind == ENTELEA_NEXT_ITEM;

	/*
	 * 去重时只散列证明本身。本机采信刻度可能因再次投递而改变，
	 * 把本机头部一起散列会误报同一证据冲突。
	 */
	if (event->type == BROKER_PROOF) {
		rc = proof_hash(b->storage->journal, m, start, &event->proof,
				hash);
		if (rc)
			return rc;
	}
	rc = broker_apply(b, &candidate, event, hash);
	if (rc)
		return rc;

	/*
	 * 试算整个服务的额度，包括候选项对父级和兄弟项的影响。
	 * 追加前还原可见状态，这样介质出错也不会泄露候选结果。
	 */
	*e = candidate;
	rc = broker_account(b);
	*e = saved;
	broker_account(b);
	if (!rc && !m->reading) {
		/* 持续操作先给本项的实际提交和回读各留一条，再发许可。 */
		if (ordinary && b->storage->journal->capacity -
		    b->committed_floor < reserve(b) + 3)
			return ENTELEA_E_NOMEM;
		rc = append(b, m, ordinary);
	}
	if (!rc) {
		*e = candidate;
		rc = broker_account(b);
	}
	return rc;
}

/*
 * 先复制待记录事件，避免编码器与原始输入共享可写字段。
 * start 标记证据起点，供现场和恢复路径以相同范围计算摘要。
 */
entelea_result_t broker_record(struct entelea_broker *b,
			       struct entelea_admission_entry *e,
			       const struct broker_event *event)
{
	struct broker_event copy = *event;
	struct body m = { .size = BODY_MAX };
	size_t start;

	if (b->blocked)
		return ENTELEA_E_STATE;
	header(&m, e, &copy);
	start = m.pos;
	if (copy.type == BROKER_PROOF)
		proof_fields(&m, &copy.proof);
	if (m.invalid)
		return ENTELEA_E_RANGE;
	return publish(b, e, &copy, &m, start);
}

/*
 * 完整消息能解码仍不够。还要核对受理时的期限、执行引用、
 * 主体、整笔调用摘要和参数摘要，防止把合法片段接到另一笔请求。
 */
static entelea_result_t load_call(struct entelea_broker *b, struct body *m,
				  struct entelea_admission_entry *e)
{
	struct entelea_broker_proposal *p = &e->proposal;
	const struct entelea_journal *j = b->storage->journal;
	const struct entelea_broker_ref *ref = &e->view.ref;
	uint8_t hash[32];
	size_t n;

	accepted(m, e);
	n = m->size - m->pos;
	if (m->invalid || !ref->writer || !e->revision || !e->stop_window ||
	    !e->owner.instance_id || !e->owner.generation ||
	    !e->owner.credential_revision || !e->owner.security_revision ||
	    !e->owner.revocation_epoch || !e->owner.scope_id ||
	    entelea_broker_decode(m->data + m->pos, n, p) ||
	    entelea_action_deadline_check(p->request.deadline, &e->timebase,
					  e->observed, &e->timebase,
					  &e->timebase))
		return ENTELEA_E_CORRUPT;
	if (j->sha256(m->data + m->pos, n, hash))
		return ENTELEA_E_IO;
	if (memcmp(hash, e->digest, 32) || p->subject != e->owner.subject_id ||
	    p->target.device != ref->device ||
	    e->owner.device_id != ref->device ||
	    p->target.generation != ref->generation ||
	    p->request.request_id != ref->request ||
	    entelea_action_receipt_init(ref->request, ref->source, &e->receipt))
		return ENTELEA_E_CONFLICT;
	if (j->sha256(p->arguments, p->length, hash))
		return ENTELEA_E_IO;
	if (memcmp(hash, p->digest, 32))
		return ENTELEA_E_CORRUPT;
	e->call.idempotency_key = p->idempotency_key;
	if (!p->scope.purpose &&
	    entelea_action_envelope_decode(m->data + m->pos, n, &e->call))
		return ENTELEA_E_CORRUPT;
	return insert(b, e);
}

/*
 * 非受理事件只能附加到已存在且绑定一致的请求。恢复复用相同
 * 状态迁移与资源核算，并重新验真外部证据，绝不调用执行端。
 */
static entelea_result_t replay(struct entelea_broker *b, struct body *m)
{
	struct entelea_admission_entry a = { 0 }, *e;
	const struct entelea_broker_ref *ref = &a.view.ref;
	struct broker_event ev = { 0 };
	size_t start;
	entelea_result_t rc;

	m->pos = 0;
	header(m, &a, &ev);
	if (m->invalid)
		return ENTELEA_E_CORRUPT;
	if (ref->device != b->storage->device_id ||
	    ref->source != b->storage->source_id)
		return ENTELEA_E_CONFLICT;
	if (ev.type == BROKER_ACCEPT && !ev.cause) {
		a.born = ev.ticks;
		a.observed.ticks = a.born;
		return load_call(b, m, &a);
	}
	e = broker_find(b, ref->request, 0);
	if (!e || memcmp(e->digest, a.digest, 32) ||
	    ref->writer != e->view.ref.writer ||
	    ref->generation != e->view.ref.generation)
		return ENTELEA_E_CONFLICT;
	start = m->pos;
	if (ev.type == BROKER_PROOF) {
		proof_fields(m, &ev.proof);
		if (m->invalid)
			return ENTELEA_E_CORRUPT;
		if (!b->storage->runtime->verify)
			return ENTELEA_E_UNAVAILABLE;
		rc = broker_status(b->storage->runtime->verify(
			b->storage->runtime->context, &ev.proof));
		if (rc)
			return rc;
	}

	/*
	 * 拒绝未解释的尾部字段和倒退的入账刻度。
	 * 历史证明可以迟到，记录本身的本机时序不能倒退。
	 */
	if (m->pos != m->size || ev.ticks < e->observed.ticks)
		return ENTELEA_E_CORRUPT;
	rc = publish(b, e, &ev, m, start);
	return rc == ENTELEA_PENDING ? ENTELEA_E_CONFLICT : rc;
}

/* 原受理没有写入代次，不为其制造派发记录。零代次只可核对旧受理。 */
static entelea_result_t import_old(struct entelea_broker *b, size_t index)
{
	struct entelea_admission_entry e = { 0 };
	struct entelea_call_bytes bytes;
	entelea_result_t rc = entelea_admission_load(b->storage, index, &e);

	if (rc)
		return rc;
	broker_import(&e.call, &e.proposal);
	entelea_call_encode(&e.call, &bytes);
	if (b->storage->journal->sha256(bytes.data, bytes.size, e.digest))
		return ENTELEA_E_IO;
	e.legacy = true;
	e.born = e.observed.ticks;
	e.view.ref = (struct entelea_broker_ref){
		e.owner.device_id, e.receipt.source_id, e.receipt.request_id,
		e.call.target.generation, 0
	};
	return insert(b, &e);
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

/*
 * 每段先由日志验证两个副本。格式只允许向前升级，且必须从首段
 * 开始切换。孤立的未发布前缀可以跳过，但不能与下一笔拼接。
 */
static entelea_result_t scan(struct entelea_broker *b, size_t count)
{
	const struct entelea_journal *j = b->storage->journal;
	struct body m = { .reading = true };
	struct entelea_journal_record record;
	const uint8_t *p = record.data;
	uint8_t expected[32], actual[32];
	size_t i, first = 0, n;
	entelea_result_t rc;
	uint8_t latest = ADMISSION_ONLY;

	for (i = 0; i < count; i++) {
		struct entelea_bytes hdr = { p, SEGMENT_PREFIX };
		uint64_t number, origin, total, offset;
		size_t pos = 2;

		rc = entelea_journal_read(j, i, &record);
		if (rc)
			return rc;
		if (!record.size || p[0] < latest || p[0] > SIGNED_RESULTS)
			return ENTELEA_E_CORRUPT;
		latest = p[0];
		if (latest == ADMISSION_ONLY) {
			rc = import_old(b, i);
			if (rc)
				return rc;
			continue;
		}
		if (record.size <= SEGMENT_HEADER ||
		    entelea_read_u64_be(hdr, &pos, &number) ||
		    entelea_read_u64_be(hdr, &pos, &origin) ||
		    entelea_read_u64_be(hdr, &pos, &total) ||
		    entelea_read_u64_be(hdr, &pos, &offset) ||
		    number != i + 1 || total > BODY_MAX)
			return ENTELEA_E_CORRUPT;
		if (!offset) {
			first = i;
			m.format = latest;
			m.pos = 0;
			m.size = (size_t)total;
			memcpy(expected, p + SEGMENT_PREFIX, 32);
		}
		n = record.size - SEGMENT_HEADER;

		/*
		 * 分段必须连续、非末段必须写满、末段位必须与总长一致。
		 * 每次追加前先校验剩余空间，再复制正文。
		 */
		if (latest != m.format || origin != first + 1 ||
		    offset != m.pos || total != m.size || n > m.size - m.pos ||
		    p[1] != (m.pos + n == m.size) || (!p[1] && n != CHUNK) ||
		    memcmp(expected, p + SEGMENT_PREFIX, 32))
			return ENTELEA_E_CORRUPT;
		memcpy(m.data + m.pos, p + SEGMENT_HEADER, n);
		m.pos += n;
		if (!p[1])
			continue;

		/*
		 * 段内封印正确不能保证来自同一笔记录。重算整笔摘要后
		 * 才能让该事件参与索引、回执和额度重建。
		 */
		if (j->sha256(m.data, m.size, actual))
			return ENTELEA_E_IO;
		if (!body_matches(expected, actual))
			return ENTELEA_E_CORRUPT;
		rc = replay(b, &m);
		if (rc)
			return rc;
		m.size = 0;
		m.pos = 0;
	}
	return ENTELEA_OK;
}

/*
 * 先关闭新准入，再按提交点顺序恢复。只有完整核对后才允许
 * 下调占用。部分恢复失败时保留每一维的较大值，防止误放额度。
 */
entelea_result_t broker_restore(struct entelea_broker *b,
				const struct entelea_broker_storage *storage)
{
	size_t count, i, previous = b->held_slots;
	struct entelea_cost prior = b->charged;
	entelea_result_t rc;

	b->blocked = true;
	b->storage = storage;
	b->writer = storage->runtime->writer;
	rc = broker_writer(b);
	if (!rc)
		rc = entelea_journal_count(storage->journal, &count);
	if (rc)
		return rc;
	if (count < b->committed_floor)
		return ENTELEA_E_CONFLICT;
	b->committed_floor = count;
	b->count = 0;

	/*
	 * 排队凭据只在原内存队列中有效。清除队列但不回退序号，
	 * 同一进程重新恢复后也不能用旧凭据领取下一笔判定。
	 */
	memset(b->queue, 0, sizeof(b->queue));
	rc = scan(b, count);
	for (i = 0; i < b->count; i++)
		b->entries[i].restored = true;
	if (rc) {
		if (b->held_slots < previous)
			b->held_slots = previous;
		for (i = 0; i < ENTELEA_COST_COUNT; i++)
			if (b->charged.value[i] < prior.value[i])
				b->charged.value[i] = prior.value[i];
		b->held.cpu_us = b->charged.value[0];
		b->held.memory_bytes = b->charged.value[1];
		return rc;
	}
	rc = broker_account(b);
	b->blocked = rc != ENTELEA_OK;
	return rc;
}
