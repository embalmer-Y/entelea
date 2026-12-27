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
 * struct entelea_action_receipt - 已解码的受控动作回执
 * @request_id: 执行设备内唯一的非零请求标识，关联原请求
 * @state: 动作所处的生命周期状态，零无效
 * @result: 动作本身的结果码，例如运行中的动作为 ENTELEA_PENDING
 * @effect: 已知的外部效果，零表示 NONE
 * @source_id: 负责该回执的逻辑 Broker 编号，设备内唯一且非零
 *
 * 两个标识独立分配，受理后固定。跨设备比较还需核对执行设备身份。
 * 状态和效果使用定宽字段，枚举只为数值命名。跨边界须逐字段编码，
 * 不得直接复制结构体内存。解码方应在收窄整数前检查原值。
 */
struct entelea_action_receipt {
	uint64_t request_id;
	uint32_t state;
	entelea_result_t result;
	uint32_t effect;
	uint64_t source_id;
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
bool
entelea_receipt_combination_is_valid(int64_t state,
				     int64_t result,
				     int64_t effect);

/**
 * entelea_action_receipt_validate() - 校验一份已解码回执的字段表示
 * @receipt: 仅在调用期间只读借用，返回后不保留引用
 *
 * 调用不会修改回执。校验通过只说明字段合法，不能证明来源已登记、
 * 更新已获授权或状态迁移合法。动作失败的回执也可以通过校验。
 *
 * Return: 空指针、任一标识为零或状态、结果码与效果的组合非法时
 * 返回 ENTELEA_E_INVALID，其余情况返回 ENTELEA_OK。
 */
entelea_result_t
entelea_action_receipt_validate(const struct entelea_action_receipt *receipt);

/**
 * entelea_action_receipt_init() - 为通过准入检查的新请求构造首条回执
 * @request_id: 原请求的非零标识
 * @source_id: Broker 从宿主可信登记中取得的非零编号
 * @out: 调用方提供的可写回执，成功时填充，返回后不保留指针
 *
 * 调用方负责准入、去重和来源核验。这里仅构造内存对象，不能用它
 * 重置账本中的已有回执。需要持久化时，须在写入成功后再对外确认受理。
 *
 * Return: 构造成功返回 ENTELEA_OK，回执中的动作结果仍为 ENTELEA_PENDING。
 * 输出指针为空或任一标识为零时返回 ENTELEA_E_INVALID，输出保持不变。
 */
entelea_result_t
entelea_action_receipt_init(uint64_t request_id, uint64_t source_id,
			    struct entelea_action_receipt *out);

/**
 * entelea_receipt_transition_is_valid() - 判断回执能否直接变为目标状态
 * @from_state: 原回执的当前状态
 * @to_state: 目标状态
 * @to_result: 目标回执记录的动作结果码
 * @to_effect: 目标回执记录的外部效果
 *
 * 调用方另行核对原回执、请求归属和执行证据。本函数只按值检查
 * Broker LLD §6 的一步迁移，不写回执。传入原值，避免截断高位。
 *
 * Return: 目标字段组合合法且允许直接迁移时返回 true，否则返回 false。
 * 同状态返回 false，重复更新是否幂等须单独判断。
 */
bool
entelea_receipt_transition_is_valid(int64_t from_state, int64_t to_state,
				    int64_t to_result, int64_t to_effect);

/**
 * entelea_action_receipt_check_update() - 判断回执更新是重放还是一步迁移
 * @current: 已核实执行设备上按请求号查到的原回执
 * @candidate: 同一请求的候选回执，允许与 @current 指向同一对象
 * @is_replay: 独立的输出，成功时重放写 true，合法迁移写 false
 *
 * 调用方先核实身份、来源登记和写入资格。两份回执仅在调用期间只读
 * 借用，期间须保持稳定。本函数不核对执行证据，不写账本或派发动作。
 * 重放只表示重复报告已有记录，即使原动作失败也可幂等处理。
 *
 * Return: 判断成功返回 ENTELEA_OK。空指针、非法回执或请求号不符返回
 * ENTELEA_E_INVALID。换来源或同状态改结果、效果返回 ENTELEA_E_CONFLICT。
 * 其他非法迁移返回 ENTELEA_E_STATE。失败时保持 @is_replay 原值。
 */
entelea_result_t
entelea_action_receipt_check_update(
	const struct entelea_action_receipt *current,
	const struct entelea_action_receipt *candidate,
	bool *is_replay);

/**
 * entelea_action_receipt_apply_update() - 在内存中更新一份回执
 * @current: 调用方在整个检查和写入期间独占的可写回执
 * @candidate: 只读候选回执，调用期间须保持稳定，可与 @current 同址
 * @is_replay: 独立的可写输出，成功时重放写 true，实际迁移写 false
 *
 * 调用方负责核实设备、身份、写入资格和执行证据。三个字段分别写入，
 * 本函数不加锁，也不持久化或派发动作。返回后不保留任何指针。
 *
 * Return: 合法迁移或原样重报返回 ENTELEA_OK。重报不改回执。失败沿用
 * entelea_action_receipt_check_update() 的错误码和优先级，两份回执和
 * @is_replay 均保持原值。
 */
entelea_result_t
entelea_action_receipt_apply_update(
	struct entelea_action_receipt *current,
	const struct entelea_action_receipt *candidate,
	bool *is_replay);

#endif /* ENTELEA_ACTION_RECEIPT_H */
