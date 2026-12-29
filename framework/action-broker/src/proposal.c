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
static void exact(struct cursor *c, uint8_t byte)
{
	if (c->error)
		return;
	if (c->pos == c->size ||
	    (c->input && c->input[c->pos] != byte)) {
		c->error = ENTELEA_E_INVALID;
		return;
	}
	if (c->output)
		c->output[c->pos] = byte;
	c->pos++;
}

/*
 * 读取复用公共的最短编码校验。写入按可容纳原数值的最小宽度
 * 选择附加字节数，高字节在前，保证同一个值只有一种摘要输入。
 */
static void number(struct cursor *c, uint64_t *value)
{
	unsigned int width;
	size_t used;

	if (c->error)
		return;
	if (c->input) {
		used = entelea_action_read_uint(c->input + c->pos,
						c->size - c->pos, value);
		if (!used)
			c->error = ENTELEA_E_INVALID;
		c->pos += used;
		return;
	}
	if (*value < 24) {
		exact(c, (uint8_t)*value);
		return;
	}
	width = *value <= UINT8_MAX ? 1 : *value <= UINT16_MAX ? 2 :
		*value <= UINT32_MAX ? 4 : 8;
	exact(c, width == 1 ? 24 : width == 2 ? 25 : width == 4 ? 26 : 27);
	while (width)
		exact(c, (uint8_t)(*value >> (8 * --width)));
}

/* 定长摘要也经过此入口。256 需要两字节长度，255 只需一字节。 */
static void blob(struct cursor *c, uint8_t *bytes, size_t *length)
{
	size_t n = length ? *length : 32;
	uint8_t tag;

	if (c->error)
		return;
	if (c->input) {
		if (c->pos == c->size)
			goto invalid;
		tag = c->input[c->pos++];
		if (tag >= 0x40 && tag < 0x58) {
			n = tag - 0x40U;
		} else if (tag == 0x58 && c->pos < c->size) {
			n = c->input[c->pos++];
			if (n < 24)
				goto invalid;
		} else if (tag == 0x59 && c->size - c->pos >= 2) {
			n = 256U * c->input[c->pos] + c->input[c->pos + 1];
			c->pos += 2;
			if (n < 256)
				goto invalid;
		} else {
			goto invalid;
		}
		if (n > ENTELEA_BROKER_PAYLOAD) {
			c->error = ENTELEA_E_RANGE;
			return;
		}
		if ((!length && n != 32) || n > c->size - c->pos)
			goto invalid;
		memcpy(bytes, c->input + c->pos, n);
		if (length)
			*length = n;
	} else {
		if (n < 24) {
			exact(c, (uint8_t)(0x40 + n));
		} else {
			exact(c, n == 256 ? 0x59 : 0x58);
			/* 本机上限恰为 256，此时长度为大端 01 00。 */
			if (n == 256)
				exact(c, 1);
			exact(c, (uint8_t)n);
		}
		if (c->error || n > c->size - c->pos)
			goto invalid;
		memcpy(c->output + c->pos, bytes, n);
	}
	c->pos += n;
	return;
invalid:
	c->error = ENTELEA_E_INVALID;
}

/*
 * 操作版本在消息中可占八字节，必须先保留全宽再验证本地表示。
 * 发生越界时即使临时对象已被改写，解码出口也不会发布它。
 */
static void target(struct cursor *c, struct entelea_call_target *t)
{
	uint64_t version = t->version;

	exact(c, 0x89);
	number(c, &t->device);
	number(c, &t->app);
	number(c, &t->manager);
	number(c, &t->slot);
	number(c, &t->generation);
	number(c, &t->operation);
	number(c, &version);
	if (version > UINT32_MAX)
		c->error = ENTELEA_E_RANGE;
	t->version = (uint32_t)version;
	number(c, &t->input);
	number(c, &t->output);
}

/*
 * 本格式只接受带明确数量的非空短数组。先从数组头还原数量，
 * 再按本机容量判界，任何越界值都不能用于访问后面的资源数组。
 */
static void resources(struct cursor *c, struct entelea_broker_proposal *p)
{
	size_t i;

	if (c->error)
		return;
	if (c->input) {
		if (c->pos == c->size || c->input[c->pos] < 0x81 ||
		    c->input[c->pos] > 0x97) {
			c->error = ENTELEA_E_INVALID;
			return;
		}
		p->count = c->input[c->pos] - 0x80U;
	}
	if (p->count > ENTELEA_BROKER_RESOURCES) {
		c->error = ENTELEA_E_RANGE;
		return;
	}
	exact(c, (uint8_t)(0x80 + p->count));
	for (i = 0; i < p->count; i++) {
		struct entelea_resource_request *r = &p->resources[i];

		exact(c, 0x84);
		number(c, &r->resource);
		number(c, &r->access);
		number(c, &r->constraint);
		number(c, &r->revision);
	}
}

static void fields(struct cursor *c, struct entelea_broker_proposal *p)
{
	size_t i;

	/* 3～6 沿用只读提案。7 增加出口与用途的不可拆分绑定。 */
	exact(c, 3);
	exact(c, 0x82);
	number(c, &p->goal);
	number(c, &p->origin);
	exact(c, 4);
	exact(c, 0x82);
	number(c, &p->profile);
	number(c, &p->epoch);
	exact(c, 5);
	exact(c, 0x83);
	number(c, &p->subject);
	number(c, &p->key);
	blob(c, p->auth, NULL);
	exact(c, 6);
	target(c, &p->target);
	exact(c, 7);
	exact(c, 0x87);
	blob(c, p->scope_digest, NULL);
	number(c, &p->scope.purpose);
	number(c, &p->scope.origin);
	number(c, &p->scope.destination);
	number(c, &p->scope.category);
	number(c, &p->scope.filter);
	number(c, &p->scope.zone);
	/* 8～13 承诺原参数、资源、预算、效果语义和独立去重键。 */
	exact(c, 8);
	blob(c, p->arguments, &p->length);
	exact(c, 9);
	blob(c, p->digest, NULL);
	exact(c, 10);
	resources(c, p);
	exact(c, 11);
	exact(c, 0x89);
	for (i = 0; i < ENTELEA_COST_COUNT; i++)
		number(c, &p->budget.value[i]);
	exact(c, 12);
	exact(c, 0x83);
	number(c, &p->risk);
	number(c, &p->effect);
	number(c, &p->flags);
	exact(c, 13);
	number(c, &p->idempotency_key);
	/* 14～16 引用独立核验的许可、预测、观察和取消对象。 */
	exact(c, 14);
	exact(c, 0x86);
	number(c, &p->approval);
	number(c, &p->permit);
	number(c, &p->work);
	number(c, &p->parent);
	number(c, &p->root);
	number(c, &p->model);
	exact(c, 15);
	exact(c, 0x82);
	number(c, &p->prediction);
	number(c, &p->observation);
	exact(c, 16);
	exact(c, 0x84);
	number(c, &p->cancel_policy);
	number(c, &p->cancel_id);
	number(c, &p->cancel_source);
	number(c, &p->cancel_generation);
}

/*
 * 先清空扩展字段，保留 purpose 为零作为原只读表示的标识。
 * 按字段复制能保留原请求号、参数摘要和去重键，避免两套索引。
 */
void broker_import(const struct entelea_action_envelope *e,
		   struct entelea_broker_proposal *p)
{
	*p = (struct entelea_broker_proposal){ 0 };
	p->length = sizeof(e->arguments);
	p->count = ENTELEA_CALL_RESOURCES;
	p->request = e->request;
	p->goal = e->parent_goal;
	p->origin = e->origin;
	p->profile = e->profile;
	p->epoch = e->profile_epoch;
	p->subject = e->requester;
	p->key = e->key_id;
	p->target = e->target;
	p->risk = e->risk;
	p->effect = e->effect;
	p->idempotency_key = e->idempotency_key;
	p->approval = e->approval;
	p->permit = e->permit;
	p->work = e->work_permit;
	p->observation = e->observation;
	p->cancel_policy = e->cancel_policy;
	p->budget.value[0] = e->budget.cpu_us;
	p->budget.value[1] = e->budget.memory_bytes;
	memcpy(p->auth, e->auth_digest, sizeof(e->auth_digest));
	memcpy(p->scope_digest, e->scope_digest, sizeof(e->scope_digest));
	memcpy(p->arguments, e->arguments, sizeof(e->arguments));
	memcpy(p->digest, e->arguments_digest, sizeof(e->arguments_digest));
	memcpy(p->resources, e->resources, sizeof(e->resources));
}

/*
 * 仅在 plain() 确认没有额外约束后使用。参数和资源均按旧格式的
 * 固定长度复制，避免把通用提案的空余容量写入原消息。
 */
static void observer(const struct entelea_broker_proposal *p,
		     struct entelea_action_envelope *e)
{
	e->request = p->request;
	e->parent_goal = p->goal;
	e->origin = p->origin;
	e->profile = p->profile;
	e->profile_epoch = p->epoch;
	e->requester = p->subject;
	e->key_id = p->key;
	e->target = p->target;
	e->risk = p->risk;
	e->effect = p->effect;
	e->idempotency_key = p->idempotency_key;
	e->approval = p->approval;
	e->permit = p->permit;
	e->work_permit = p->work;
	e->observation = p->observation;
	e->cancel_policy = p->cancel_policy;
	e->budget.cpu_us = p->budget.value[0];
	e->budget.memory_bytes = p->budget.value[1];
	memcpy(e->auth_digest, p->auth, sizeof(e->auth_digest));
	memcpy(e->scope_digest, p->scope_digest, sizeof(e->scope_digest));
	memcpy(e->arguments, p->arguments, sizeof(e->arguments));
	memcpy(e->arguments_digest, p->digest, sizeof(e->arguments_digest));
	memcpy(e->resources, p->resources, sizeof(e->resources));
}

/* 旧格式无法承载扩展约束。拒绝悄悄丢弃会影响去重或授权的字段。 */
static bool plain(const struct entelea_broker_proposal *p)
{
	size_t i;

	for (i = 2; i < ENTELEA_COST_COUNT; i++)
		if (p->budget.value[i])
			return false;
	return p->length == 16 && p->count == 2 && !p->flags &&
	       !p->parent && !p->root && !p->model && !p->prediction &&
	       !p->scope.origin && !p->scope.destination && !p->scope.zone &&
	       !p->scope.category && !p->scope.filter &&
	       !p->cancel_id && !p->cancel_source && !p->cancel_generation;
}

/*
 * 字节解码和直接构造的提案都经过此处。先核对数组长度，再区分
 * 只读格式和通用格式。字段组合合法仍不能替代可信目录和审批核验。
 */
entelea_result_t broker_shape(const struct entelea_broker_proposal *p)
{
	const struct entelea_call_target *t = &p->target;
	size_t i;

	if (p->length > ENTELEA_BROKER_PAYLOAD ||
	    p->count > ENTELEA_BROKER_RESOURCES)
		return ENTELEA_E_RANGE;
	if (entelea_action_request_validate(&p->request) ||
	    !p->idempotency_key)
		return ENTELEA_E_INVALID;
	if (!p->scope.purpose)
		return plain(p) ? ENTELEA_OK : ENTELEA_E_INVALID;
	if (!p->count || !p->goal || !p->origin || p->origin > 3 ||
	    !p->profile || !p->epoch || !p->subject || !p->key ||
	    !t->device || !t->app || !t->manager || !t->slot ||
	    !t->generation || !t->operation || !t->version || !t->input ||
	    !t->output || !p->risk || !p->effect || p->effect > 2 ||
	    !p->approval || !p->permit || p->cancel_policy != 1 ||
	    !!p->parent != !!p->root || p->request.request_id == p->parent ||
	    !!(p->flags & ENTELEA_OP_WORK) != !!p->work ||
	    ((p->flags & ENTELEA_OP_PHYSICAL) && p->effect != 2))
		return ENTELEA_E_INVALID;
	/* 当前仅定义最低九位。未知约束不能被旧执行端静默忽略。 */
	if (p->flags > 511)
		return ENTELEA_E_UNSUPPORTED;

	/*
	 * 取消必须是单独的系统调用，同时绑定原请求、来源和代际。
	 * 其他操作携带这些字段会使提案的真实目的产生歧义。
	 */
	if (p->flags & ENTELEA_OP_CANCEL) {
		if (p->flags != ENTELEA_OP_CANCEL || !p->cancel_id ||
		    !p->cancel_source || !p->cancel_generation ||
		    p->request.target_kind != ENTELEA_ACTION_SYSTEM_OPERATION ||
		    p->effect != 1 || p->parent)
			return ENTELEA_E_INVALID;
	} else if (p->cancel_id || p->cancel_source || p->cancel_generation) {
		return ENTELEA_E_INVALID;
	}
	for (i = 0; i < p->count; i++) {
		const struct entelea_resource_request *r = &p->resources[i];

		/* 严格递增同时保证唯一性和稳定的摘要顺序。 */
		if (!r->resource || !r->access || !r->constraint ||
		    !r->revision || (i && r->resource <=
				       p->resources[i - 1].resource))
			return ENTELEA_E_INVALID;
	}
	return ENTELEA_OK;
}

entelea_result_t broker_encode(const struct entelea_broker_proposal *proposal,
			       struct broker_bytes *out)
{
	struct entelea_broker_proposal p = *proposal;
	struct entelea_call_bytes legacy;
	struct entelea_action_envelope e = { 0 };
	struct cursor c = { .output = out->data, .size = sizeof(out->data) };
	entelea_result_t rc = broker_shape(&p);

	if (rc)
		return rc;

	/*
	 * 旧调用仍按原格式生成摘要。用原解码器复核，
	 * 防止内存构造的对象绕过原只读字段组合检查。
	 */
	if (!p.scope.purpose) {
		observer(&p, &e);
		entelea_call_encode(&e, &legacy);
		memcpy(out->data, legacy.data, legacy.size);
		out->size = legacy.size;
		return entelea_action_envelope_decode(out->data, out->size, &e);
	}
	exact(&c, 0xb0);
	exact(&c, 1);
	exact(&c, 2);
	exact(&c, 2);
	entelea_call_encode_request(&legacy, &p.request);
	memcpy(c.output + c.pos, legacy.data, legacy.size);
	c.pos += legacy.size;
	fields(&c, &p);
	out->size = c.pos;
	return c.error;
}

entelea_result_t
entelea_broker_decode(const uint8_t *data, size_t size,
		      struct entelea_broker_proposal *out)
{
	struct cursor c = { .input = data, .size = size };
	struct entelea_broker_proposal p = { 0 };
	struct entelea_action_envelope legacy;
	entelea_result_t rc;
	uint64_t version = 0;

	if (!data || !out)
		return ENTELEA_E_INVALID;

	/*
	 * 先确认完整消息头和 1、2 两个键，再决定使用哪套字段表。
	 * 不能把缺失请求键的截断消息误报成不支持的版本。
	 */
	exact(&c, 0xb0);
	exact(&c, 1);
	number(&c, &version);
	exact(&c, 2);
	if (c.error || !version)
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
	if (entelea_request_body_read(data, size, &c.pos, &p.request))
		return ENTELEA_E_INVALID;
	fields(&c, &p);
	if (c.error)
		return c.error;

	/*
	 * 通用格式不允许退回只读标识。拒绝尾随内容还能保证
	 * 审批覆盖的规范调用与收到的消息边界完全一致。
	 */
	if (c.pos != size || !p.scope.purpose)
		return ENTELEA_E_INVALID;
	rc = broker_shape(&p);
	if (!rc)
		*out = p;
	return rc;
}
