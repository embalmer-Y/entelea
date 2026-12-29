/* SPDX-License-Identifier: Apache-2.0 */
#include "request_body.h"

#include <string.h>

/* 所有读操作先检查剩余字节。失败后不再解释它后面的字段。 */
struct reader {
	const uint8_t *data;
	size_t size;
	size_t pos;
};

static bool take(struct reader *r, uint8_t expected)
{
	if (r->pos >= r->size || r->data[r->pos] != expected)
		return false;
	r->pos++;
	return true;
}

static bool number(struct reader *r, uint64_t *out)
{
	size_t width;

	width = entelea_action_read_uint(r->data + r->pos, r->size - r->pos,
					 out);
	r->pos += width;
	return width != 0;
}

/* 此格式只有两种固定长度字节串。拒绝把 16 写成 58 10。 */
static bool bytes(struct reader *r, uint8_t *out, size_t length)
{
	if (length == 16) {
		if (!take(r, 0x50))
			return false;
	} else if (!take(r, 0x58) || !take(r, 32)) {
		return false;
	}
	if (length > r->size - r->pos)
		return false;
	memcpy(out, r->data + r->pos, length);
	r->pos += length;
	return true;
}

static bool read_target(struct reader *r, struct entelea_call_target *t)
{
	uint64_t version;

	if (!take(r, 6) || !take(r, 0x89) ||
	    !number(r, &t->device) || !number(r, &t->app) ||
	    !number(r, &t->manager) || !number(r, &t->slot) ||
	    !number(r, &t->generation) || !number(r, &t->operation) ||
	    !number(r, &version) || version > UINT32_MAX ||
	    !number(r, &t->input) || !number(r, &t->output))
		return false;
	t->version = (uint32_t)version;
	return true;
}

static bool read_resources(struct reader *r, struct entelea_action_envelope *e)
{
	size_t i;

	if (!take(r, 10) || !take(r, 0x82))
		return false;
	for (i = 0; i < ENTELEA_CALL_RESOURCES; i++) {
		struct entelea_resource_request *item = &e->resources[i];

		if (!take(r, 0x84) || !number(r, &item->resource) ||
		    !number(r, &item->access) ||
		    !number(r, &item->constraint) ||
		    !number(r, &item->revision))
			return false;
	}
	return take(r, 11) && take(r, 0x82) &&
	       number(r, &e->budget.cpu_us) &&
	       number(r, &e->budget.memory_bytes);
}

/* 数组内的位置固定。外层逐一消费编号，不搜索、不补缺、不接受尾随。 */
static bool read_extension(struct reader *r, struct entelea_action_envelope *e)
{
	return take(r, 3) && take(r, 0x82) &&
	       number(r, &e->parent_goal) && number(r, &e->origin) &&
	       take(r, 4) && take(r, 0x82) &&
	       number(r, &e->profile) && number(r, &e->profile_epoch) &&
	       take(r, 5) && take(r, 0x83) &&
	       number(r, &e->requester) && number(r, &e->key_id) &&
	       bytes(r, e->auth_digest, 32) && read_target(r, &e->target) &&
	       take(r, 7) && bytes(r, e->scope_digest, 32) &&
	       take(r, 8) && bytes(r, e->arguments, 16) &&
	       take(r, 9) && bytes(r, e->arguments_digest, 32) &&
	       read_resources(r, e) &&
	       take(r, 12) && take(r, 0x82) &&
	       number(r, &e->risk) && number(r, &e->effect) &&
	       take(r, 13) && number(r, &e->idempotency_key) &&
	       take(r, 14) && take(r, 0x83) && number(r, &e->approval) &&
	       number(r, &e->permit) && number(r, &e->work_permit) &&
	       take(r, 15) && number(r, &e->observation) &&
	       take(r, 16) && number(r, &e->cancel_policy);
}

/*
 * 旧格式的 16 字节参数依次保存对象号与窗口号，每项八字节大端。
 * 按字节重组，允许参数起始地址不满足 uint64_t 的对齐要求。
 */
static uint64_t argument_id(const uint8_t *data)
{
	uint64_t id = 0;
	size_t i;

	for (i = 0; i < 8; i++)
		id = (id << 8) | data[i];
	return id;
}

static bool target_valid(const struct entelea_call_target *t)
{
	return t->device && t->app && t->manager && t->slot &&
	       t->generation && t->operation && t->version && t->input &&
	       t->output;
}

/* 内存对象也必须核对，不能假定调用者一定经过了字节入口。 */
static bool call_valid(const struct entelea_action_envelope *e)
{
	const struct entelea_resource_request *window = &e->resources[0];
	const struct entelea_resource_request *compute = &e->resources[1];

	if (entelea_action_request_validate(&e->request) != ENTELEA_OK ||
	    e->request.target_kind != ENTELEA_ACTION_APP_OPERATION ||
	    !target_valid(&e->target) || !e->parent_goal || !e->profile ||
	    !e->profile_epoch || !e->requester || !e->key_id ||
	    !e->idempotency_key || !e->budget.cpu_us || !e->budget.memory_bytes)
		return false;
	if (e->origin != ENTELEA_GOAL_OWNER && e->origin != ENTELEA_GOAL_SELF)
		return false;

	/* 资源从实际参数和预算推导，不能只检查申请中恰好出现的项。 */
	return window->resource == ENTELEA_RESOURCE_WINDOW &&
	       window->access == ENTELEA_ACCESS_READ && window->revision &&
	       argument_id(e->arguments) && window->constraint &&
	       window->constraint == argument_id(e->arguments + 8) &&
	       compute->resource == ENTELEA_RESOURCE_COMPUTE &&
	       compute->access == ENTELEA_ACCESS_USE && compute->revision &&
	       compute->constraint == e->budget.cpu_us &&
	       e->risk == ENTELEA_RISK_READ_ONLY &&
	       e->effect == ENTELEA_EFFECT_READ_ONLY &&
	       !e->work_permit && !e->observation &&
	       e->cancel_policy == ENTELEA_CANCEL_SINGLE_CALL;
}

entelea_result_t
entelea_action_envelope_decode(const uint8_t *data, size_t size,
			       struct entelea_action_envelope *out)
{
	struct reader r = { .data = data, .size = size };
	struct entelea_action_envelope e = { 0 };
	uint64_t version;

	if (!data || !out)
		return ENTELEA_E_INVALID;
	if (size > ENTELEA_CALL_MAX_BYTES)
		return ENTELEA_E_RANGE;
	/* B0 表示十六项。M1 的 A2 片段在这里不构成一次完整调用。 */
	if (!take(&r, 0xb0) || !take(&r, 1) || !number(&r, &version) ||
	    !version || !take(&r, 2))
		return ENTELEA_E_INVALID;
	if (version != 1)
		return ENTELEA_E_UNSUPPORTED;
	if (entelea_request_body_read(data, size, &r.pos, &e.request) !=
		    ENTELEA_OK ||
	    !read_extension(&r, &e) || r.pos != size || !call_valid(&e))
		return ENTELEA_E_INVALID;

	*out = e;
	return ENTELEA_OK;
}

/*
 * 解码只得到声明。这里用可信操作要求逐项核对目标、实例代际、
 * 输入输出语义和实际参数，避免把同名但语义已变化的操作交给旧调用。
 */
entelea_result_t
entelea_action_envelope_validate(const struct entelea_action_envelope *e,
				 const struct entelea_call_requirements *req)
{
	const struct entelea_call_target *t, *expected;
	entelea_result_t result;
	uint8_t digest[32];

	if (!e || !req || !call_valid(e) || !target_valid(&req->target) ||
	    !req->object_id || !req->window_id || !req->window_revision ||
	    !req->compute_revision)
		return ENTELEA_E_INVALID;
	t = &e->target;
	expected = &req->target;
	if (t->device != expected->device)
		return ENTELEA_E_PERM;
	if (t->app != expected->app || t->operation != expected->operation ||
	    t->version != expected->version)
		return ENTELEA_E_UNSUPPORTED;
	if (t->manager != expected->manager || t->slot != expected->slot ||
	    t->generation != expected->generation ||
	    e->resources[0].revision != req->window_revision ||
	    e->resources[1].revision != req->compute_revision)
		return ENTELEA_E_STALE;
	if (t->input != expected->input || t->output != expected->output)
		return ENTELEA_E_INVALID;

	if (!req->sha256)
		return ENTELEA_E_UNAVAILABLE;
	result = req->sha256(e->arguments, sizeof(e->arguments), digest);
	if (result != ENTELEA_OK)
		return result < 0 && entelea_result_is_valid(result) ?
			result : ENTELEA_E_STATE;
	if (memcmp(digest, e->arguments_digest, sizeof(digest)))
		return ENTELEA_E_INVALID_SIG;
	if (argument_id(e->arguments) != req->object_id ||
	    e->resources[0].constraint != req->window_id ||
	    !e->approval || !e->permit)
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}
