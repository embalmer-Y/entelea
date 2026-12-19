/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ACTION_RECEIPT_H
#define ENTELEA_ACTION_RECEIPT_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/result.h>

/*
 * Broker LLD §4 分别规定回执的生命周期状态和外部效果。
 * 同一个数在不同字段中含义不同。例如 2 在 state 中表示 RUNNING，
 * 在 effect 中表示 UNKNOWN。枚举只为常量命名，不规定存储宽度。
 *
 * 两组编号各自连续，校验时可以直接比较原值和上下界。
 * 如果以后出现保留值，必须改为逐项判断，避免把空缺也当作合法值。
 */
enum {
	ENTELEA_RECEIPT_STATE_ACCEPTED	= 1,	/* 已受理，尚未授予执行权 */
	ENTELEA_RECEIPT_STATE_RUNNING	= 2,	/* 已进入调度，未必已提交 */
	ENTELEA_RECEIPT_STATE_SUCCEEDED	= 3,	/* 动作成功，效果另行记录 */
	ENTELEA_RECEIPT_STATE_FAILED	= 4,	/* 动作失败，可能已产生效果 */
	ENTELEA_RECEIPT_STATE_CANCELLED	= 5,	/* 取消不撤销既有效果 */
};

/* RUNNING 也记为 NONE。仅凭这个值无法断定命令尚未提交。 */
enum {
	ENTELEA_RECEIPT_EFFECT_NONE		= 0,	/* 按状态规则记为无 */
	ENTELEA_RECEIPT_EFFECT_CONFIRMED	= 1,	/* 独立证据已确认效果 */
	ENTELEA_RECEIPT_EFFECT_UNKNOWN		= 2,	/* 效果未知 */
};

/**
 * entelea_receipt_state_is_valid() - 检查回执状态的原始数值
 * @value: 可由 int64_t 无损表示、尚未收窄的整数
 *
 * 未受理时没有回执，不能用零表示初始状态。PENDING 属于结果码，
 * 即使它与 ACCEPTED 的编号相同，也不能用来命名回执状态。
 *
 * Return: 五个已定义的状态值返回 true，其他值返回 false。
 */
static inline bool entelea_receipt_state_is_valid(int64_t value)
{
	return value >= ENTELEA_RECEIPT_STATE_ACCEPTED &&
	       value <= ENTELEA_RECEIPT_STATE_CANCELLED;
}

/**
 * entelea_receipt_effect_is_valid() - 检查回执效果的原始数值
 * @value: 可由 int64_t 无损表示、尚未收窄的整数
 *
 * 零是合法的 NONE，不能用来代替缺失字段。UNKNOWN 也是已定义的值。
 * 此处只检查编号。效果是否符合当前状态、结果码和证据须另行核对。
 *
 * Return: 三个已定义的效果值返回 true，其他值返回 false。
 */
static inline bool entelea_receipt_effect_is_valid(int64_t value)
{
	return value >= ENTELEA_RECEIPT_EFFECT_NONE &&
	       value <= ENTELEA_RECEIPT_EFFECT_UNKNOWN;
}

/**
 * entelea_receipt_combination_is_valid() - 核对同一条回执的三个字段
 * @state: 动作的生命周期状态
 * @result: 回执记录的动作结果码，区别于查询回执的调用结果
 * @effect: 回执记录的外部效果
 *
 * 三个参数均须保留可由 int64_t 无损表示的原始整数。
 * 这里只检查 Broker LLD §4 的组合，不判断迁移是否合法或证据是否充分。
 * 例如，取消时 NONE 和 UNKNOWN 都能出现在回执中，但从 ACCEPTED
 * 取消只能记 NONE，从 RUNNING 取消只能记 UNKNOWN。
 *
 * Return: 组合合法返回 true，任一字段未知或字段不相容返回 false。
 */
static inline bool entelea_receipt_combination_is_valid(int64_t state,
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

#endif /* ENTELEA_ACTION_RECEIPT_H */
