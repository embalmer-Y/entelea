/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_SAFETY_H
#define ENTELEA_SAFETY_H

#include <entelea/guard.h>

struct entelea_safety;
struct entelea_safety_config;

enum {
	ENTELEA_SAFE_POWERON = 1,
	ENTELEA_ACTIVE,
	ENTELEA_SAFE_LINKLOSS,
	ENTELEA_SAFE_FAULT,
	ENTELEA_SYSTEM_FAIL,
	ENTELEA_HALT,
};

enum {
	ENTELEA_STOP_EMERGENCY = 1,
	ENTELEA_STOP_INTERLOCK,
	ENTELEA_STOP_LINK,
	ENTELEA_STOP_INPUT,
	ENTELEA_STOP_WATCHDOG,
	ENTELEA_STOP_SYSTEM,
	ENTELEA_STOP_CANCEL,
};

/**
 * struct entelea_safety_status - 本机保护状态的受限副本
 * @channel: 唯一实际输出通道号。
 * @epoch: 独立保护代次。封锁前的资格不随解除恢复。
 * @state: 当前保护状态，与动作回执无关。
 * @cause: 上一次保护原因，零表示尚未发生。
 * @latched: 急停锁存，只有独立授权可解除。
 * @requested: 已触发保护请求，即便安全值写入失败仍保留。
 * @stopped: 最近巡视有匹配本次停止的有效证明。恢复时须再次核实。
 * @error: 上一次保护执行错误。停止与故障分别记录。
 */
struct entelea_safety_status {
	uint64_t channel, epoch;
	uint32_t state, cause;
	bool latched, requested, stopped;
	entelea_result_t error;
};

/**
 * struct entelea_safety_command - 适配器转换后的实际命令副本
 * @channel: 已登记的物理通道，不是可自由选择的总线号。
 * @mapping: 目标、方向、单位和校准的映射版本。
 * @tool: 实际工具号，换工具必须重新核对工作许可。
 * @target: 操作的实际对象，不能用 App 编号代替。
 * @zone: 可达区域，必须同时落在授权和设备边界内。
 * @value: 最终输出，使用通道合同的有符号整数单位。
 * @limited: 发生过限幅，改动后的命令必须仍符合原审批和预测。
 * @energy: 本步能量上限，按通道规定的整数单位预留。
 * @units: 本步消耗的件数或操作次数，非零。
 * @window: 反馈窗口宽度，使用本地时基的刻度，右端不含。
 * @tolerance: 独立观测允许的误差，零表示精确匹配。
 * @digest: 转换后实际命令的摘要，必须与独立重建值相同。
 * @step: 工作单步骤号，普通无作业请求填零。
 * @material: 受控材料号，工作步骤需要。
 * @artifact: 作业产物完整摘要，换图纸或固件不得沿用。
 * @replicate: 创建新设备，还需独立复制许可。
 */
struct entelea_safety_command {
	uint64_t channel, mapping, tool, target, zone;
	int32_t value;
	bool limited;
	uint64_t energy, units, window, tolerance;
	uint8_t digest[32];
	uint64_t step, material;
	uint8_t artifact[32];
	bool replicate;
};

/**
 * struct entelea_safety_record - 可查询的提交与清理状态
 * @ref: 原始交接引用，跨重启仍用原设备及写入代次。
 * @command: 实际命令，包含限幅、映射、作业和通道。
 * @outcome: 是否越过交付边界。SENT 不等价于已出现物理效果。
 * @at: 最终检查时点。未尝试时全零。
 * @submission: 经驱动确认的提交号，缺失为零。
 * @epoch: 准备时的保护代次，变更后禁止继续提交。
 * @result: 本地拒绝或同步交接结果，不改写 Broker 的回执。
 * @cancelled: 已关闭后续资格，已发生的影响仍须对账。
 * @stop_requested: 已要求执行端停止该任务，实际停止另查证据。
 */
struct entelea_safety_record {
	struct entelea_guard_ref ref;
	struct entelea_safety_command command;
	uint32_t outcome;
	entelea_instant_t at;
	uint64_t submission, epoch;
	entelea_result_t result;
	bool cancelled, stop_requested;
};

/*
 * 每个 plane 绑定一个真实通道。可信装配提供清零且固定地址的对象，
 * 端口与存储在保护生效期间持续有效。普通操作按通道串行。
 * 独立保护端自行调度，step、stop、reset、recover 和 inspect 在该端串行，
 * 只向普通服务发布副本。端口不得重入，所有指针均为必需，参数仅借用
 * 至返回，独占输出在失败时保持原值。普通服务无解除、绕行或卸载权。
 */

/**
 * entelea_safety_open() - 建立封锁中的独立保护通道
 * @plane: 由保护端独占装配的对象。
 * @config: 设备合同、受保护记录和可信执行端。
 *
 * Return: 成功后仍须恢复和自检。无独立执行能力时拒绝装配。
 */
entelea_result_t entelea_safety_open(struct entelea_safety *plane,
				     const struct entelea_safety_config *config);

/**
 * entelea_safety_recover() - 按独立持久记录和设备事实重建保护
 * @plane: 已装配且尚未允许普通提交的通道。
 * @evidence: 可信恢复端的非零证明号，非普通日志序号。
 *
 * Return: 核实失败保持封锁。成功也不清除原急停或重发旧输出。
 */
entelea_result_t entelea_safety_recover(struct entelea_safety *plane,
					uint64_t evidence);

/**
 * entelea_safety_inspect() - 由保护端发布当前状态
 * @plane: 已装配的保护对象。
 * @channel: 本次获准查看的通道。
 * @out: 状态副本，过往事件不能代替它。
 *
 * Return: 匹配本机通道才成功。查询不消费停止证明。
 */
entelea_result_t entelea_safety_inspect(struct entelea_safety *plane,
					uint64_t channel,
					struct entelea_safety_status *out);

/**
 * entelea_safety_step() - 按独立时基巡视与执行固定控制
 * @plane: 仅由本机独立控制端推进。
 * @channel: 受设备合同约束的通道。
 *
 * Return: 失察、输入故障或重入触发保护，返回原因或保护执行错误。
 */
entelea_result_t entelea_safety_step(struct entelea_safety *plane,
				     uint64_t channel);

/**
 * entelea_safety_stop() - 封锁普通资格并要求设备进入安全状态
 * @plane: 独立保护对象，不依赖身份服务在线。
 * @channel: 实际受控通道。
 * @cause: 可信控制输入确定的保护原因。
 *
 * Return: OK 只表示请求已接收，实际停止须查状态。失败仍然封锁。
 */
entelea_result_t entelea_safety_stop(struct entelea_safety *plane,
				     uint64_t channel, uint32_t cause);

/**
 * entelea_safety_reset() - 经独立授权解除已核实的封锁
 * @plane: 保护端独占的通道。
 * @authorization: 绑定本次原因、通道和代次的独立解除依据。
 *
 * Return: 成功回到上电检查，停机终态或未知故障不能普通解除。
 */
entelea_result_t entelea_safety_reset(struct entelea_safety *plane,
				      uint64_t authorization);

/**
 * entelea_safety_prepare() - 固定本次任务并预留提交资源
 * @plane: 可信平台适配器绑定的通道。
 * @job: 已经 Broker 准入的原任务，流操作须有逐项许可。
 * @command: 最终映射后的实际命令。
 * @out: 仅用于本通道本次操作的引用。
 *
 * Return: 成功不改变实际输出。失败不创建可提交任务。
 */
entelea_result_t
entelea_safety_prepare(struct entelea_safety *plane,
		       const struct entelea_broker_job *job,
		       const struct entelea_safety_command *command,
		       struct entelea_guard_ref *out);

/**
 * entelea_safety_commit() - 在唯一受控入口重查并尝试一次交接
 * @plane: 提供实际输出边界的通道。
 * @ref: 准备时保存的原引用。
 *
 * Return: 成功仅表示已交接。应答不明仍冻结，禁止自动重试。
 */
entelea_result_t entelea_safety_commit(struct entelea_safety *plane,
				       struct entelea_guard_ref ref);

/**
 * entelea_safety_cancel() - 终止原操作的后续提交资格
 * @plane: 原受控通道。
 * @ref: 原动作项，旧引用不得干预后来者。
 *
 * Return: 尚未交接则明确拒绝，已尝试则请求停止，失败保留对账责任。
 */
entelea_result_t entelea_safety_cancel(struct entelea_safety *plane,
				       struct entelea_guard_ref ref);

/**
 * entelea_safety_query() - 查看实际命令及交付事实
 * @plane: 当前通道。
 * @ref: 原任务项引用。
 * @out: 有界状态副本，可能仍为交付不明。
 *
 * Return: 找到原记录即成功。查询不改变任务或设备状态。
 */
entelea_result_t entelea_safety_query(struct entelea_safety *plane,
				      struct entelea_guard_ref ref,
				      struct entelea_safety_record *out);

/**
 * entelea_safety_reconcile() - 依据独立证明清理冻结记录
 * @plane: 持有原预留的通道。
 * @ref: 本次交接的原引用。
 * @evidence: 已记账、停止和释放事实，由独立端口另行核实。
 *
 * Return: 已确认的未提交才归还用量。矛盾或不完整时保留记录。
 */
entelea_result_t
entelea_safety_reconcile(struct entelea_safety *plane,
			 struct entelea_guard_ref ref,
			 const struct entelea_guard_evidence *evidence);

#endif /* ENTELEA_SAFETY_H */
