/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_receipt.h>

#include <inttypes.h>
#include <stdio.h>

/*
 * 两个编号独立取值，覆盖同号、异号、任一为零和同时为零。
 * 仅高位非零的值能暴露截断，最高位为一的值能暴露有符号比较。
 */
static const uint64_t ids[] = {
	0, 1, 7, 41, UINT32_MAX,
	UINT64_C(1) << 32, UINT64_C(1) << 63, UINT64_MAX,
};

static bool check_init(uint64_t request_id, uint64_t source_id)
{
	/* 五个字段都与预期初值不同，便于发现漏写和失败时的部分写入。 */
	const struct entelea_action_receipt before = {
		.request_id = 101,
		.state = ENTELEA_RECEIPT_STATE_FAILED,
		.result = ENTELEA_E_IO,
		.effect = ENTELEA_RECEIPT_EFFECT_UNKNOWN,
		.source_id = 103,
	};
	struct entelea_action_receipt out = before;
	entelea_result_t result;

	result = entelea_action_receipt_init(request_id, source_id, &out);
	if (!request_id || !source_id) {
		/* 逐字段比较，避免把结构体填充字节当成回执内容。 */
		return result == ENTELEA_E_INVALID &&
		       out.request_id == before.request_id &&
		       out.state == before.state &&
		       out.result == before.result &&
		       out.effect == before.effect &&
		       out.source_id == before.source_id;
	}

	/* 构造调用已成功，动作仍待执行。其他合法状态也不能作为初值。 */
	return result == ENTELEA_OK &&
	       out.request_id == request_id &&
	       out.state == ENTELEA_RECEIPT_STATE_ACCEPTED &&
	       out.result == ENTELEA_PENDING &&
	       out.effect == ENTELEA_RECEIPT_EFFECT_NONE &&
	       out.source_id == source_id &&
	       entelea_action_receipt_validate(&out) == ENTELEA_OK;
}

int main(void)
{
	const size_t count = sizeof(ids) / sizeof(ids[0]);
	size_t i, j;

	/* 使用两个合法 ID，确保只能因空输出指针而被拒绝。 */
	if (entelea_action_receipt_init(41, 7, NULL) != ENTELEA_E_INVALID) {
		fprintf(stderr, "NULL output must return ENTELEA_E_INVALID\n");
		return 1;
	}

	for (i = 0; i < count; i++) {
		for (j = 0; j < count; j++) {
			if (check_init(ids[i], ids[j]))
				continue;

			fprintf(stderr, "receipt init failed for request=%"
				PRIu64 " source=%" PRIu64 "\n", ids[i], ids[j]);
			return 1;
		}
	}

	return 0;
}
