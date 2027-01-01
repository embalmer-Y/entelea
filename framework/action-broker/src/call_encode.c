/* SPDX-License-Identifier: Apache-2.0 */
#include "call_encode.h"

#include <string.h>

/*
 * 固定字段最多 40 个整数，各占至多 9 字节。所有头、键和布尔值
 * 合计少于 64 字节。另有三个摘要和一份参数，无可变长度输入。
 */
_Static_assert(40 * 9 + 64 + 3 * 32 + 16 <= ENTELEA_CALL_MAX_BYTES,
	       "call encoding must fit the owned buffer");

static void put(struct entelea_call_bytes *out, uint8_t value)
{
	out->data[out->size++] = value;
}

/*
 * 小于 24 的值直接写入首字节。其余值选择最短附加宽度并按大端
 * 输出，避免相同调用因不同的整数表示产生不同审批摘要。
 */
static void put_uint(struct entelea_call_bytes *out, uint64_t value)
{
	unsigned int width;

	if (value < 24) {
		put(out, (uint8_t)value);
		return;
	}
	if (value <= UINT8_MAX) {
		put(out, 0x18);
		width = 1;
	} else if (value <= UINT16_MAX) {
		put(out, 0x19);
		width = 2;
	} else if (value <= UINT32_MAX) {
		put(out, 0x1a);
		width = 4;
	} else {
		put(out, 0x1b);
		width = 8;
	}
	while (width)
		put(out, (uint8_t)(value >> (8 * --width)));
}

/*
 * 调用点只传 16 字节参数或 32 字节摘要。若扩展为可变长度，
 * 必须同时调整此处的长度头和文件顶部的容量上界证明。
 */
static void put_bytes(struct entelea_call_bytes *out, const uint8_t *data,
		      size_t size)
{
	if (size == 16) {
		put(out, 0x50);
	} else {
		put(out, 0x58);
		put(out, 32);
	}
	memcpy(out->data + out->size, data, size);
	out->size += size;
}

/*
 * 映射的键依次为 1、3、4、5。键 2 已禁用，不能按字段下标
 * 顺次编号。幂等声明使用布尔原语，不能写成无符号整数。
 */
static void put_request(struct entelea_call_bytes *out,
			const struct entelea_action_request *request)
{
	put(out, 0xa4);
	put(out, 1);
	put_uint(out, request->request_id);
	put(out, 3);
	put_uint(out, request->target_kind);
	put(out, 4);
	put(out, 0xa2);
	put(out, 1);
	put_uint(out, request->deadline.clock_id);
	put(out, 2);
	put_uint(out, request->deadline.ticks);
	put(out, 5);
	put(out, request->idempotent ? 0xf5 : 0xf4);
}

void entelea_call_encode_request(struct entelea_call_bytes *out,
				 const struct entelea_action_request *request)
{
	out->size = 0;
	put_request(out, request);
}

static void put_target(struct entelea_call_bytes *out,
		       const struct entelea_call_target *target)
{
	put(out, 0x89);
	put_uint(out, target->device);
	put_uint(out, target->app);
	put_uint(out, target->manager);
	put_uint(out, target->slot);
	put_uint(out, target->generation);
	put_uint(out, target->operation);
	put_uint(out, target->version);
	put_uint(out, target->input);
	put_uint(out, target->output);
}

/* 重建确定性字节，不比较结构体填充，也不保存传入对象的地址。 */
void entelea_call_encode(const struct entelea_action_envelope *envelope,
			 struct entelea_call_bytes *out)
{
	size_t i;

	out->size = 0;
	put(out, 0xb0);
	put(out, 1);
	put(out, 1);
	put(out, 2);
	put_request(out, &envelope->request);
	put(out, 3);
	put(out, 0x82);
	put_uint(out, envelope->parent_goal);
	put_uint(out, envelope->origin);
	put(out, 4);
	put(out, 0x82);
	put_uint(out, envelope->profile);
	put_uint(out, envelope->profile_epoch);
	put(out, 5);
	put(out, 0x83);
	put_uint(out, envelope->requester);
	put_uint(out, envelope->key_id);
	put_bytes(out, envelope->auth_digest, 32);
	put(out, 6);
	put_target(out, &envelope->target);
	put(out, 7);
	put_bytes(out, envelope->scope_digest, 32);
	put(out, 8);
	put_bytes(out, envelope->arguments, 16);
	put(out, 9);
	put_bytes(out, envelope->arguments_digest, 32);
	put(out, 10);
	put(out, 0x82);
	for (i = 0; i < ENTELEA_CALL_RESOURCES; i++) {
		const struct entelea_resource_request *item =
			&envelope->resources[i];

		put(out, 0x84);
		put_uint(out, item->resource);
		put_uint(out, item->access);
		put_uint(out, item->constraint);
		put_uint(out, item->revision);
	}
	put(out, 11);
	put(out, 0x82);
	put_uint(out, envelope->budget.cpu_us);
	put_uint(out, envelope->budget.memory_bytes);
	put(out, 12);
	put(out, 0x82);
	put_uint(out, envelope->risk);
	put_uint(out, envelope->effect);
	put(out, 13);
	put_uint(out, envelope->idempotency_key);
	put(out, 14);
	put(out, 0x83);
	put_uint(out, envelope->approval);
	put_uint(out, envelope->permit);
	put_uint(out, envelope->work_permit);
	put(out, 15);
	put_uint(out, envelope->observation);
	put(out, 16);
	put_uint(out, envelope->cancel_policy);
}
