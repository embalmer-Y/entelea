/* SPDX-License-Identifier: Apache-2.0 */
#include "broker_internal.h"
#include "request_body.h"

/*
 * 同一张字段表用于两种方向。读时只修改临时提案，写时只修改字节副本。
 * 第一次出错后不再移动游标，也不把输入中的长度用作未检查的循环边界。
 */
struct cursor {
	const uint8_t *input;
	uint8_t *output;
	size_t size, pos;
	entelea_result_t error;
};

/*
 * 固定映射头、数组头与字段编号共用这一入口。读取时按位置匹配，
 * 因此缺项、换序或重复都不能被后续同名字段掩盖。
 */
static void exact(struct cursor *cursor, uint8_t byte)
{
	if (cursor->error)
		return;
	if (cursor->pos == cursor->size ||
	    (cursor->input && cursor->input[cursor->pos] != byte)) {
		cursor->error = ENTELEA_E_INVALID;
		return;
	}
	if (cursor->output)
		cursor->output[cursor->pos] = byte;
	cursor->pos++;
}

/*
 * 读取复用公共的最短编码校验。写入按可容纳原数值的最小宽度
 * 选择附加字节数，高字节在前，保证同一个值只有一种摘要输入。
 */
static void number(struct cursor *cursor, uint64_t *value)
{
	unsigned int width;
	size_t used;

	if (cursor->error)
		return;
	if (cursor->input) {
		used = entelea_action_read_uint(cursor->input + cursor->pos,
						cursor->size - cursor->pos,
						value);
		if (!used)
			cursor->error = ENTELEA_E_INVALID;
		cursor->pos += used;
		return;
	}
	if (*value < 24) {
		exact(cursor, (uint8_t)*value);
		return;
	}
	width = *value <= UINT8_MAX ? 1 : *value <= UINT16_MAX ? 2 :
		*value <= UINT32_MAX ? 4 : 8;
	exact(cursor, width == 1 ? 24 : width == 2 ? 25 : width == 4 ? 26 : 27);
	while (width)
		exact(cursor, (uint8_t)(*value >> (8 * --width)));
}

/* 定长摘要也经过此入口。256 需要两字节长度，255 只需一字节。 */
static void blob(struct cursor *cursor, uint8_t *bytes, size_t *length)
{
	size_t size = length ? *length : 32;
	uint8_t tag;

	if (cursor->error)
		return;
	if (cursor->input) {
		if (cursor->pos == cursor->size)
			goto invalid;
		tag = cursor->input[cursor->pos++];
		if (tag >= 0x40 && tag < 0x58) {
			size = tag - 0x40U;
		} else if (tag == 0x58 && cursor->pos < cursor->size) {
			size = cursor->input[cursor->pos++];
			if (size < 24)
				goto invalid;
		} else if (tag == 0x59 && cursor->size - cursor->pos >= 2) {
			size = 256U * cursor->input[cursor->pos] +
				cursor->input[cursor->pos + 1];
			cursor->pos += 2;
			if (size < 256)
				goto invalid;
		} else {
			goto invalid;
		}
		if (size > ENTELEA_BROKER_PAYLOAD) {
			cursor->error = ENTELEA_E_RANGE;
			return;
		}
		if ((!length && size != 32) ||
		    size > cursor->size - cursor->pos)
			goto invalid;
		memcpy(bytes, cursor->input + cursor->pos, size);
		if (length)
			*length = size;
	} else {
		if (size < 24) {
			exact(cursor, (uint8_t)(0x40 + size));
		} else {
			exact(cursor, size == 256 ? 0x59 : 0x58);
			/* 本机上限恰为 256，此时长度为大端 01 00。 */
			if (size == 256)
				exact(cursor, 1);
			exact(cursor, (uint8_t)size);
		}
		if (cursor->error || size > cursor->size - cursor->pos)
			goto invalid;
		memcpy(cursor->output + cursor->pos, bytes, size);
	}
	cursor->pos += size;
	return;
invalid:
	cursor->error = ENTELEA_E_INVALID;
}

/*
 * 操作版本在消息中可占八字节，必须先保留全宽再验证本地表示。
 * 发生越界时即使临时对象已被改写，解码出口也不会发布它。
 */
static void target(struct cursor *cursor, struct entelea_call_target *target)
{
	uint64_t version = target->version;

	exact(cursor, 0x89);
	number(cursor, &target->device);
	number(cursor, &target->app);
	number(cursor, &target->manager);
	number(cursor, &target->slot);
	number(cursor, &target->generation);
	number(cursor, &target->operation);
	number(cursor, &version);
	if (version > UINT32_MAX)
		cursor->error = ENTELEA_E_RANGE;
	target->version = (uint32_t)version;
	number(cursor, &target->input);
	number(cursor, &target->output);
}

/*
 * 本格式只接受带明确数量的非空短数组。先从数组头还原数量，
 * 再按本机容量判界，任何越界值都不能用于访问后面的资源数组。
 */
static void resources(struct cursor *cursor,
		      struct entelea_broker_proposal *proposal)
{
	size_t i;

	if (cursor->error)
		return;
	if (cursor->input) {
		if (cursor->pos == cursor->size ||
		    cursor->input[cursor->pos] < 0x81 ||
		    cursor->input[cursor->pos] > 0x97) {
			cursor->error = ENTELEA_E_INVALID;
			return;
		}
		proposal->count = cursor->input[cursor->pos] - 0x80U;
	}
	if (proposal->count > ENTELEA_BROKER_RESOURCES) {
		cursor->error = ENTELEA_E_RANGE;
		return;
	}
	exact(cursor, (uint8_t)(0x80 + proposal->count));
	for (i = 0; i < proposal->count; i++) {
		struct entelea_resource_request *resource =
			&proposal->resources[i];

		exact(cursor, 0x84);
		number(cursor, &resource->resource);
		number(cursor, &resource->access);
		number(cursor, &resource->constraint);
		number(cursor, &resource->revision);
	}
}

/* 3～6 沿用只读提案。7 增加出口与用途的不可拆分绑定。 */
static void identity_fields(struct cursor *cursor,
			    struct entelea_broker_proposal *proposal)
{
	exact(cursor, 3);
	exact(cursor, 0x82);
	number(cursor, &proposal->goal);
	number(cursor, &proposal->origin);
	exact(cursor, 4);
	exact(cursor, 0x82);
	number(cursor, &proposal->profile);
	number(cursor, &proposal->epoch);
	exact(cursor, 5);
	exact(cursor, 0x83);
	number(cursor, &proposal->subject);
	number(cursor, &proposal->key);
	blob(cursor, proposal->auth, NULL);
	exact(cursor, 6);
	target(cursor, &proposal->target);
	exact(cursor, 7);
	exact(cursor, 0x87);
	blob(cursor, proposal->scope_digest, NULL);
	number(cursor, &proposal->scope.purpose);
	number(cursor, &proposal->scope.origin);
	number(cursor, &proposal->scope.destination);
	number(cursor, &proposal->scope.category);
	number(cursor, &proposal->scope.filter);
	number(cursor, &proposal->scope.zone);
}

/* 8～13 承诺原参数、资源、预算、效果语义和独立去重键。 */
static void resource_fields(struct cursor *cursor,
			    struct entelea_broker_proposal *proposal)
{
	size_t i;

	exact(cursor, 8);
	blob(cursor, proposal->arguments, &proposal->length);
	exact(cursor, 9);
	blob(cursor, proposal->digest, NULL);
	exact(cursor, 10);
	resources(cursor, proposal);
	exact(cursor, 11);
	exact(cursor, 0x89);
	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		number(cursor, &proposal->budget.value[i]);
	exact(cursor, 12);
	exact(cursor, 0x83);
	number(cursor, &proposal->risk);
	number(cursor, &proposal->effect);
	number(cursor, &proposal->flags);
	exact(cursor, 13);
	number(cursor, &proposal->idempotency_key);
}

/* 14～16 引用独立核验的许可、预测、观察和取消对象。 */
static void authorization_fields(struct cursor *cursor,
				 struct entelea_broker_proposal *proposal)
{
	exact(cursor, 14);
	exact(cursor, 0x86);
	number(cursor, &proposal->approval);
	number(cursor, &proposal->permit);
	number(cursor, &proposal->work);
	number(cursor, &proposal->parent);
	number(cursor, &proposal->root);
	number(cursor, &proposal->model);
	exact(cursor, 15);
	exact(cursor, 0x82);
	number(cursor, &proposal->prediction);
	number(cursor, &proposal->observation);
	exact(cursor, 16);
	exact(cursor, 0x84);
	number(cursor, &proposal->cancel_policy);
	number(cursor, &proposal->cancel_id);
	number(cursor, &proposal->cancel_source);
	number(cursor, &proposal->cancel_generation);
}

/*
 * 外层已经处理版本和请求。读写共用同一份字段顺序，首个错误保存在
 * cursor 中。分组只表达字段职责，不向消息添加额外的映射头或分隔符。
 */
static void fields(struct cursor *cursor,
		   struct entelea_broker_proposal *proposal)
{
	identity_fields(cursor, proposal);
	resource_fields(cursor, proposal);
	authorization_fields(cursor, proposal);
}

/*
 * 先清空扩展字段，保留 purpose 为零作为原只读表示的标识。
 * 按字段复制能保留原请求号、参数摘要和去重键，避免两套索引。
 */
void broker_import(const struct entelea_action_envelope *envelope,
		   struct entelea_broker_proposal *proposal)
{
	*proposal = (struct entelea_broker_proposal){ 0 };
	proposal->length = sizeof(envelope->arguments);
	proposal->count = ENTELEA_CALL_RESOURCES;
	proposal->request = envelope->request;
	proposal->goal = envelope->parent_goal;
	proposal->origin = envelope->origin;
	proposal->profile = envelope->profile;
	proposal->epoch = envelope->profile_epoch;
	proposal->subject = envelope->requester;
	proposal->key = envelope->key_id;
	proposal->target = envelope->target;
	proposal->risk = envelope->risk;
	proposal->effect = envelope->effect;
	proposal->idempotency_key = envelope->idempotency_key;
	proposal->approval = envelope->approval;
	proposal->permit = envelope->permit;
	proposal->work = envelope->work_permit;
	proposal->observation = envelope->observation;
	proposal->cancel_policy = envelope->cancel_policy;
	proposal->budget.value[0] = envelope->budget.cpu_us;
	proposal->budget.value[1] = envelope->budget.memory_bytes;
	memcpy(proposal->auth, envelope->auth_digest,
	       sizeof(envelope->auth_digest));
	memcpy(proposal->scope_digest, envelope->scope_digest,
	       sizeof(envelope->scope_digest));
	memcpy(proposal->arguments, envelope->arguments,
	       sizeof(envelope->arguments));
	memcpy(proposal->digest, envelope->arguments_digest,
	       sizeof(envelope->arguments_digest));
	memcpy(proposal->resources, envelope->resources,
	       sizeof(envelope->resources));
}

/*
 * 仅在 plain() 确认没有额外约束后使用。参数和资源均按旧格式的
 * 固定长度复制，避免把通用提案的空余容量写入原消息。
 */
static void observer(const struct entelea_broker_proposal *proposal,
		     struct entelea_action_envelope *envelope)
{
	envelope->request = proposal->request;
	envelope->parent_goal = proposal->goal;
	envelope->origin = proposal->origin;
	envelope->profile = proposal->profile;
	envelope->profile_epoch = proposal->epoch;
	envelope->requester = proposal->subject;
	envelope->key_id = proposal->key;
	envelope->target = proposal->target;
	envelope->risk = proposal->risk;
	envelope->effect = proposal->effect;
	envelope->idempotency_key = proposal->idempotency_key;
	envelope->approval = proposal->approval;
	envelope->permit = proposal->permit;
	envelope->work_permit = proposal->work;
	envelope->observation = proposal->observation;
	envelope->cancel_policy = proposal->cancel_policy;
	envelope->budget.cpu_us = proposal->budget.value[0];
	envelope->budget.memory_bytes = proposal->budget.value[1];
	memcpy(envelope->auth_digest, proposal->auth,
	       sizeof(envelope->auth_digest));
	memcpy(envelope->scope_digest, proposal->scope_digest,
	       sizeof(envelope->scope_digest));
	memcpy(envelope->arguments, proposal->arguments,
	       sizeof(envelope->arguments));
	memcpy(envelope->arguments_digest, proposal->digest,
	       sizeof(envelope->arguments_digest));
	memcpy(envelope->resources, proposal->resources,
	       sizeof(envelope->resources));
}

/* 旧格式无法承载扩展约束。拒绝悄悄丢弃会影响去重或授权的字段。 */
static bool plain(const struct entelea_broker_proposal *proposal)
{
	size_t i;

	for (i = 2; i < ENTELEA_COST_COUNT; i++)
		if (proposal->budget.value[i])
			return false;
	return proposal->length == 16 && proposal->count == 2 &&
	       !proposal->flags &&
	       !proposal->parent && !proposal->root && !proposal->model &&
	       !proposal->prediction &&
	       !proposal->scope.origin && !proposal->scope.destination &&
	       !proposal->scope.zone &&
	       !proposal->scope.category && !proposal->scope.filter &&
	       !proposal->cancel_id && !proposal->cancel_source &&
	       !proposal->cancel_generation;
}

/*
 * 字节解码和直接构造的提案都经过此处。先核对数组长度，再区分
 * 只读格式和通用格式。字段组合合法仍不能替代可信目录和审批核验。
 */
entelea_result_t broker_shape(const struct entelea_broker_proposal *proposal)
{
	const struct entelea_call_target *target = &proposal->target;
	size_t i;

	if (proposal->length > ENTELEA_BROKER_PAYLOAD ||
	    proposal->count > ENTELEA_BROKER_RESOURCES)
		return ENTELEA_E_RANGE;
	if (entelea_action_request_validate(&proposal->request) ||
	    !proposal->idempotency_key)
		return ENTELEA_E_INVALID;
	if (!proposal->scope.purpose)
		return plain(proposal) ? ENTELEA_OK : ENTELEA_E_INVALID;
	if (!proposal->count || !proposal->goal || !proposal->origin ||
	    proposal->origin > 3 ||
	    !proposal->profile || !proposal->epoch || !proposal->subject ||
	    !proposal->key ||
	    !target->device || !target->app || !target->manager ||
	    !target->slot || !target->generation || !target->operation ||
	    !target->version || !target->input ||
	    !target->output || !proposal->risk || !proposal->effect ||
	    proposal->effect > 2 || !proposal->approval || !proposal->permit ||
	    proposal->cancel_policy != 1 ||
	    !!proposal->parent != !!proposal->root ||
	    proposal->request.request_id == proposal->parent ||
	    !!(proposal->flags & ENTELEA_OP_WORK) != !!proposal->work ||
	    ((proposal->flags & ENTELEA_OP_PHYSICAL) && proposal->effect != 2))
		return ENTELEA_E_INVALID;
	/* 当前仅定义最低九位。未知约束不能被旧执行端静默忽略。 */
	if (proposal->flags > 511)
		return ENTELEA_E_UNSUPPORTED;

	/*
	 * 取消必须是单独的系统调用，同时绑定原请求、来源和代际。
	 * 其他操作携带这些字段会使提案的真实目的产生歧义。
	 */
	if (proposal->flags & ENTELEA_OP_CANCEL) {
		if (proposal->flags != ENTELEA_OP_CANCEL ||
		    !proposal->cancel_id ||
		    !proposal->cancel_source || !proposal->cancel_generation ||
		    proposal->request.target_kind !=
		    ENTELEA_ACTION_SYSTEM_OPERATION ||
		    proposal->effect != 1 || proposal->parent)
			return ENTELEA_E_INVALID;
	} else if (proposal->cancel_id || proposal->cancel_source ||
		   proposal->cancel_generation) {
		return ENTELEA_E_INVALID;
	}
	for (i = 0; i < proposal->count; i++) {
		const struct entelea_resource_request *resource =
			&proposal->resources[i];

		/* 严格递增同时保证唯一性和稳定的摘要顺序。 */
		if (!resource->resource || !resource->access ||
		    !resource->constraint ||
		    !resource->revision || (i && resource->resource <=
				       proposal->resources[i - 1].resource))
			return ENTELEA_E_INVALID;
	}
	return ENTELEA_OK;
}

entelea_result_t broker_encode(const struct entelea_broker_proposal *proposal,
			       struct broker_bytes *out)
{
	struct entelea_broker_proposal copy = *proposal;
	struct entelea_call_bytes legacy;
	struct entelea_action_envelope envelope = { 0 };
	struct cursor cursor = {
		.output = out->data, .size = sizeof(out->data),
	};
	entelea_result_t rc = broker_shape(&copy);

	if (rc)
		return rc;

	/*
	 * 旧调用仍按原格式生成摘要。用原解码器复核，
	 * 防止内存构造的对象绕过原只读字段组合检查。
	 */
	if (!copy.scope.purpose) {
		observer(&copy, &envelope);
		entelea_call_encode(&envelope, &legacy);
		memcpy(out->data, legacy.data, legacy.size);
		out->size = legacy.size;
		return entelea_action_envelope_decode(out->data,
						      out->size, &envelope);
	}
	exact(&cursor, 0xb0);
	exact(&cursor, 1);
	exact(&cursor, 2);
	exact(&cursor, 2);
	entelea_call_encode_request(&legacy, &copy.request);
	memcpy(cursor.output + cursor.pos, legacy.data, legacy.size);
	cursor.pos += legacy.size;
	fields(&cursor, &copy);
	out->size = cursor.pos;
	return cursor.error;
}

entelea_result_t
entelea_broker_decode(const uint8_t *data, size_t size,
		      struct entelea_broker_proposal *out)
{
	struct cursor cursor = { .input = data, .size = size };
	struct entelea_broker_proposal proposal = { 0 };
	struct entelea_action_envelope legacy;
	entelea_result_t rc;
	uint64_t version = 0;

	if (!data || !out)
		return ENTELEA_E_INVALID;

	/*
	 * 先确认完整消息头和 1、2 两个键，再决定使用哪套字段表。
	 * 不能把缺失请求键的截断消息误报成不支持的版本。
	 */
	exact(&cursor, 0xb0);
	exact(&cursor, 1);
	number(&cursor, &version);
	exact(&cursor, 2);
	if (cursor.error || !version)
		return ENTELEA_E_INVALID;
	if (version == 1) {
		rc = entelea_action_envelope_decode(data, size, &legacy);
		if (!rc)
			broker_import(&legacy, out);
		return rc;
	}
	if (version != 2)
		return ENTELEA_E_UNSUPPORTED;
	if (size > ENTELEA_BROKER_BYTES)
		return ENTELEA_E_RANGE;
	if (entelea_request_body_read(data, size, &cursor.pos,
				      &proposal.request))
		return ENTELEA_E_INVALID;
	fields(&cursor, &proposal);
	if (cursor.error)
		return cursor.error;

	/*
	 * 通用格式不允许退回只读标识。拒绝尾随内容还能保证
	 * 审批覆盖的规范调用与收到的消息边界完全一致。
	 */
	if (cursor.pos != size || !proposal.scope.purpose)
		return ENTELEA_E_INVALID;
	rc = broker_shape(&proposal);
	if (!rc)
		*out = proposal;
	return rc;
}
