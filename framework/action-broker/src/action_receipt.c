/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/action_receipt.h>

/*
 * 公开合同见 <entelea/action_receipt.h>。组合校验、迁移和更新在此
 * 共用同一套规则。这里只处理内存回执，调用方负责核实写入资格。
 */
bool
entelea_receipt_combination_is_valid(int64_t state,
				     int64_t result,
				     int64_t effect)
{
	/* 先按原值校验，尤其不能把任意负整数都当作已定义的错误码。 */
	if (!entelea_receipt_state_is_valid(state) ||
	    !entelea_result_is_valid(result) ||
	    !entelea_receipt_effect_is_valid(effect))
		return false;

	switch (state) {
	case ENTELEA_RECEIPT_STATE_ACCEPTED:
	case ENTELEA_RECEIPT_STATE_RUNNING:
		return result == ENTELEA_PENDING &&
		       effect == ENTELEA_RECEIPT_EFFECT_NONE;
	case ENTELEA_RECEIPT_STATE_SUCCEEDED:
		return result == ENTELEA_OK &&
		       (effect == ENTELEA_RECEIPT_EFFECT_NONE ||
			effect == ENTELEA_RECEIPT_EFFECT_CONFIRMED);
	case ENTELEA_RECEIPT_STATE_FAILED:
		/* 取消单独结算。状态错误和冲突只描述迁移调用的失败。 */
		if (result >= 0 || result == ENTELEA_E_CANCELLED ||
		    result == ENTELEA_E_STATE || result == ENTELEA_E_CONFLICT)
			return false;
		break;
	case ENTELEA_RECEIPT_STATE_CANCELLED:
		if (result != ENTELEA_E_CANCELLED)
			return false;
		break;
	default:
		/* 将来新增状态时，必须显式定义它允许的组合。 */
		return false;
	}

	/* 只有失败和取消走到这里。两者都不能宣称外部效果已确认。 */
	return effect == ENTELEA_RECEIPT_EFFECT_NONE ||
	       effect == ENTELEA_RECEIPT_EFFECT_UNKNOWN;
}

entelea_result_t
entelea_action_receipt_validate(const struct entelea_action_receipt *receipt)
{
	/* 直接检查完整的 64 位标识，保留仅高位非零的合法值。 */
	if (!receipt || !receipt->request_id || !receipt->source_id)
		return ENTELEA_E_INVALID;

	if (!entelea_receipt_combination_is_valid(receipt->state,
						  receipt->result,
						  receipt->effect))
		return ENTELEA_E_INVALID;

	return ENTELEA_OK;
}

entelea_result_t
entelea_action_receipt_init(uint64_t request_id, uint64_t source_id,
			    struct entelea_action_receipt *out)
{
	/* 写入前完成全部检查，无须读取或恢复调用方缓冲区的旧值。 */
	if (!out || !request_id || !source_id)
		return ENTELEA_E_INVALID;

	/* 已受理的动作尚未获得执行权，首条回执固定使用这一组字段。 */
	*out = (struct entelea_action_receipt) {
		.request_id = request_id,
		.state = ENTELEA_RECEIPT_STATE_ACCEPTED,
		.result = ENTELEA_PENDING,
		.effect = ENTELEA_RECEIPT_EFFECT_NONE,
		.source_id = source_id,
	};

	return ENTELEA_OK;
}

bool
entelea_receipt_transition_is_valid(int64_t from_state, int64_t to_state,
				    int64_t to_result, int64_t to_effect)
{
	/* 先排除非法目标，例如取消时结果码不符或效果为 CONFIRMED。 */
	if (!entelea_receipt_combination_is_valid(to_state, to_result,
						  to_effect))
		return false;

	switch (from_state) {
	case ENTELEA_RECEIPT_STATE_ACCEPTED:
		/* 尚未交出执行权，直接取消只能记 NONE。 */
		return to_state == ENTELEA_RECEIPT_STATE_RUNNING ||
		       (to_state == ENTELEA_RECEIPT_STATE_CANCELLED &&
			to_effect == ENTELEA_RECEIPT_EFFECT_NONE);
	case ENTELEA_RECEIPT_STATE_RUNNING:
		/* 从运行中取消一律记 UNKNOWN，即使有未提交的证据。 */
		return to_state == ENTELEA_RECEIPT_STATE_SUCCEEDED ||
		       to_state == ENTELEA_RECEIPT_STATE_FAILED ||
		       (to_state == ENTELEA_RECEIPT_STATE_CANCELLED &&
			to_effect == ENTELEA_RECEIPT_EFFECT_UNKNOWN);
	default:
		/* 终态没有后继，也不接受未知前态。 */
		return false;
	}
}

entelea_result_t
entelea_action_receipt_check_update(
	const struct entelea_action_receipt *current,
	const struct entelea_action_receipt *candidate,
	bool *is_replay)
{
	bool same_state;

	/* 先验证两个对象。相同的非法记录不能互相证明有效。 */
	if (!is_replay ||
	    entelea_action_receipt_validate(current) != ENTELEA_OK ||
	    entelea_action_receipt_validate(candidate) != ENTELEA_OK ||
	    current->request_id != candidate->request_id)
		return ENTELEA_E_INVALID;

	/* 受理时已固定归属，换来源优先于重放和迁移判断。 */
	if (current->source_id != candidate->source_id)
		return ENTELEA_E_CONFLICT;

	/* 同状态没有迁移路径。终态也允许原样重报，但不能改写结论。 */
	same_state = current->state == candidate->state;
	if (same_state) {
		if (current->result != candidate->result ||
		    current->effect != candidate->effect)
			return ENTELEA_E_CONFLICT;
	} else if (!entelea_receipt_transition_is_valid(
			   current->state, candidate->state,
			   candidate->result, candidate->effect)) {
		return ENTELEA_E_STATE;
	}

	/* 走到这里时，同状态的两份回执已经逐字段相等。 */
	*is_replay = same_state;
	return ENTELEA_OK;
}

entelea_result_t
entelea_action_receipt_apply_update(
	struct entelea_action_receipt *current,
	const struct entelea_action_receipt *candidate,
	bool *is_replay)
{
	entelea_result_t result;

	/* 检查成功后才能读取标志。失败时输出可能为空或仍是调用前的值。 */
	result = entelea_action_receipt_check_update(current, candidate,
						     is_replay);
	if (result != ENTELEA_OK)
		return result;
	if (*is_replay)
		return ENTELEA_OK;

	/* 请求号和来源号在受理时已固定，只更新本次迁移涉及的字段。 */
	current->state = candidate->state;
	current->result = candidate->result;
	current->effect = candidate->effect;
	return ENTELEA_OK;
}
