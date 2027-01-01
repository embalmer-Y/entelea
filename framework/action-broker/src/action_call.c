/* SPDX-License-Identifier: Apache-2.0 */
#include "request_body.h"

#include <string.h>

/* 所有读操作先检查剩余字节。失败后不再解释它后面的字段。 */
struct reader {
	const uint8_t *data;
	size_t size;
	size_t pos;
};

static bool take(struct reader *reader, uint8_t expected)
{
	if (reader->pos >= reader->size ||
	    reader->data[reader->pos] != expected)
		return false;
	reader->pos++;
	return true;
}

static bool number(struct reader *reader, uint64_t *out)
{
	size_t width;

	width = entelea_action_read_uint(reader->data + reader->pos,
					 reader->size - reader->pos,
					 out);
	reader->pos += width;
	return width != 0;
}

/* 此格式只有两种固定长度字节串。拒绝把 16 写成 58 10。 */
static bool bytes(struct reader *reader, uint8_t *out, size_t length)
{
	if (length == 16) {
		if (!take(reader, 0x50))
			return false;
	} else if (!take(reader, 0x58) || !take(reader, 32)) {
		return false;
	}
	if (length > reader->size - reader->pos)
		return false;
	memcpy(out, reader->data + reader->pos, length);
	reader->pos += length;
	return true;
}

static bool read_target(struct reader *reader,
			struct entelea_call_target *target)
{
	uint64_t version;

	if (!take(reader, 6) || !take(reader, 0x89) ||
	    !number(reader, &target->device) || !number(reader, &target->app) ||
	    !number(reader, &target->manager) ||
	    !number(reader, &target->slot) ||
	    !number(reader, &target->generation) ||
	    !number(reader, &target->operation) ||
	    !number(reader, &version) || version > UINT32_MAX ||
	    !number(reader, &target->input) || !number(reader, &target->output))
		return false;
	target->version = (uint32_t)version;
	return true;
}

static bool read_resources(struct reader *reader,
			   struct entelea_action_envelope *envelope)
{
	size_t i;

	if (!take(reader, 10) || !take(reader, 0x82))
		return false;
	for (i = 0; i < ENTELEA_CALL_RESOURCES; i++) {
		struct entelea_resource_request *item = &envelope->resources[i];

		if (!take(reader, 0x84) || !number(reader, &item->resource) ||
		    !number(reader, &item->access) ||
		    !number(reader, &item->constraint) ||
		    !number(reader, &item->revision))
			return false;
	}
	return take(reader, 11) && take(reader, 0x82) &&
	       number(reader, &envelope->budget.cpu_us) &&
	       number(reader, &envelope->budget.memory_bytes);
}

/* 数组内的位置固定。外层逐一消费编号，不搜索、不补缺、不接受尾随。 */
static bool read_extension(struct reader *reader,
			   struct entelea_action_envelope *envelope)
{
	return take(reader, 3) && take(reader, 0x82) &&
	       number(reader, &envelope->parent_goal) &&
	       number(reader, &envelope->origin) &&
	       take(reader, 4) && take(reader, 0x82) &&
	       number(reader, &envelope->profile) &&
	       number(reader, &envelope->profile_epoch) &&
	       take(reader, 5) && take(reader, 0x83) &&
	       number(reader, &envelope->requester) &&
	       number(reader, &envelope->key_id) &&
	       bytes(reader, envelope->auth_digest, 32) &&
	       read_target(reader, &envelope->target) &&
	       take(reader, 7) && bytes(reader, envelope->scope_digest, 32) &&
	       take(reader, 8) && bytes(reader, envelope->arguments, 16) &&
	       take(reader, 9) &&
	       bytes(reader, envelope->arguments_digest, 32) &&
	       read_resources(reader, envelope) &&
	       take(reader, 12) && take(reader, 0x82) &&
	       number(reader, &envelope->risk) &&
	       number(reader, &envelope->effect) &&
	       take(reader, 13) && number(reader, &envelope->idempotency_key) &&
	       take(reader, 14) && take(reader, 0x83) &&
	       number(reader, &envelope->approval) &&
	       number(reader, &envelope->permit) &&
	       number(reader, &envelope->work_permit) &&
	       take(reader, 15) && number(reader, &envelope->observation) &&
	       take(reader, 16) && number(reader, &envelope->cancel_policy);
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

static bool target_valid(const struct entelea_call_target *target)
{
	return target->device && target->app && target->manager &&
	       target->slot && target->generation && target->operation &&
	       target->version && target->input && target->output;
}

/* 内存对象也必须核对，不能假定调用者一定经过了字节入口。 */
static bool call_valid(const struct entelea_action_envelope *envelope)
{
	const struct entelea_resource_request *window = &envelope->resources[0];
	const struct entelea_resource_request *compute =
		&envelope->resources[1];

	if (entelea_action_request_validate(&envelope->request) != ENTELEA_OK ||
	    envelope->request.target_kind != ENTELEA_ACTION_APP_OPERATION ||
	    !target_valid(&envelope->target) || !envelope->parent_goal ||
	    !envelope->profile ||
	    !envelope->profile_epoch || !envelope->requester ||
	    !envelope->key_id ||
	    !envelope->idempotency_key || !envelope->budget.cpu_us ||
	    !envelope->budget.memory_bytes)
		return false;
	if (envelope->origin != ENTELEA_GOAL_OWNER &&
	    envelope->origin != ENTELEA_GOAL_SELF)
		return false;

	/* 资源从实际参数和预算推导，不能只检查申请中恰好出现的项。 */
	return window->resource == ENTELEA_RESOURCE_WINDOW &&
	       window->access == ENTELEA_ACCESS_READ && window->revision &&
	       argument_id(envelope->arguments) && window->constraint &&
	       window->constraint == argument_id(envelope->arguments + 8) &&
	       compute->resource == ENTELEA_RESOURCE_COMPUTE &&
	       compute->access == ENTELEA_ACCESS_USE && compute->revision &&
	       compute->constraint == envelope->budget.cpu_us &&
	       envelope->risk == ENTELEA_RISK_READ_ONLY &&
	       envelope->effect == ENTELEA_EFFECT_READ_ONLY &&
	       !envelope->work_permit && !envelope->observation &&
	       envelope->cancel_policy == ENTELEA_CANCEL_SINGLE_CALL;
}

entelea_result_t
entelea_action_envelope_decode(const uint8_t *data, size_t size,
			       struct entelea_action_envelope *out)
{
	struct reader reader = { .data = data, .size = size };
	struct entelea_action_envelope envelope = { 0 };
	uint64_t version;

	if (!data || !out)
		return ENTELEA_E_INVALID;
	if (size > ENTELEA_CALL_MAX_BYTES)
		return ENTELEA_E_RANGE;
	/* B0 表示十六项。M1 的 A2 片段在这里不构成一次完整调用。 */
	if (!take(&reader, 0xb0) || !take(&reader, 1) ||
	    !number(&reader, &version) || !version || !take(&reader, 2))
		return ENTELEA_E_INVALID;
	if (version != 1)
		return ENTELEA_E_UNSUPPORTED;
	if (entelea_request_body_read(data, size, &reader.pos,
				      &envelope.request) !=
		    ENTELEA_OK ||
	    !read_extension(&reader, &envelope) || reader.pos != size ||
	    !call_valid(&envelope))
		return ENTELEA_E_INVALID;

	*out = envelope;
	return ENTELEA_OK;
}

/*
 * 解码只得到声明。这里用可信操作要求逐项核对目标、实例代际、
 * 输入输出语义和实际参数，避免把同名但语义已变化的操作交给旧调用。
 */
entelea_result_t
entelea_action_envelope_validate(
	const struct entelea_action_envelope *envelope,
	const struct entelea_call_requirements *requirements)
{
	const struct entelea_call_target *target, *expected;
	entelea_result_t result;
	uint8_t digest[32];

	if (!envelope || !requirements || !call_valid(envelope) ||
	    !target_valid(&requirements->target) ||
	    !requirements->object_id || !requirements->window_id ||
	    !requirements->window_revision || !requirements->compute_revision)
		return ENTELEA_E_INVALID;
	target = &envelope->target;
	expected = &requirements->target;
	if (target->device != expected->device)
		return ENTELEA_E_PERM;
	if (target->app != expected->app ||
	    target->operation != expected->operation ||
	    target->version != expected->version)
		return ENTELEA_E_UNSUPPORTED;
	if (target->manager != expected->manager ||
	    target->slot != expected->slot ||
	    target->generation != expected->generation ||
	    envelope->resources[0].revision != requirements->window_revision ||
	    envelope->resources[1].revision != requirements->compute_revision)
		return ENTELEA_E_STALE;
	if (target->input != expected->input ||
	    target->output != expected->output)
		return ENTELEA_E_INVALID;

	if (!requirements->sha256)
		return ENTELEA_E_UNAVAILABLE;
	result = requirements->sha256(envelope->arguments,
				      sizeof(envelope->arguments), digest);
	if (result != ENTELEA_OK)
		return result < 0 && entelea_result_is_valid(result) ?
			result : ENTELEA_E_STATE;
	if (memcmp(digest, envelope->arguments_digest, sizeof(digest)))
		return ENTELEA_E_INVALID_SIG;
	if (argument_id(envelope->arguments) != requirements->object_id ||
	    envelope->resources[0].constraint != requirements->window_id ||
	    !envelope->approval || !envelope->permit)
		return ENTELEA_E_PERM;
	return ENTELEA_OK;
}
