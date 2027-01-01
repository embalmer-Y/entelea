/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_SAFETY_INTERNAL_H
#define ENTELEA_SAFETY_INTERNAL_H

#include <stdatomic.h>
#include <entelea/safety.h>
#include "guard_internal.h"

/* 独立输入端在一个采样周期内取得的原始事实。时间均为本地刻度。 */
struct safety_input {
	entelea_instant_t now;
	struct entelea_timebase basis;
	/* 可信采样源、实际采样刻度及独立测得的停止代次。 */
	uint64_t source, sampled, stop_epoch;
	bool self_test, calibrated, linked, interlocked, emergency, healthy;
	bool regulate, reflex;
	int32_t regulation, correction;
};

/* 本机受保护配置解析出的作业许可，不从 App 提交的标记推断。 */
struct safety_permit {
	/* permit 是普通审批许可号，work 另指本次实体作业许可。 */
	uint64_t permit, work, step, approval, device, cell, zone, operation;
	uint64_t tool, target, material, units, energy, revocation, expires;
	/* 工作单总额跨步骤共享，单步剩余额度还需从当前受保护端取得。 */
	uint64_t order, total_units, total_energy;
	uint8_t artifact[32];
	int32_t minimum, maximum;
	bool attendance, present, replication;
};

/*
 * 执行端独立取得的当前事实。fence 是本地原子交接使用的修订号，
 * 关联当前身份、额度、委托、映射、限幅结果、保护输入和许可。
 * previous 与 previous_at 来自实际输出历史，不能用期望目标代替。
 */
struct safety_facts {
	struct entelea_principal owner;
	struct safety_input input;
	struct safety_permit permit;
	uint64_t fence, revision, mapping, profile, epoch, expires, zone;
	uint64_t units, energy, window, tolerance, prediction, missing_reason;
	uint64_t previous_at, tool, target, approval, permission, observation;
	int32_t previous, minimum, maximum;
	uint8_t digest[32], predicted[32];
	bool authorized, delegated, revoked, cancelled, stop_ready;
	bool experiment, work_required, ambiguous, shadow, prediction_required;
};

struct safety_usage {
	uint64_t order, units, energy;
};

struct safety_entry {
	uint64_t order;
	struct guard_job saved;
	struct entelea_safety_record record;
};

/* 除 retained 外由普通执行端独占。用量包含冻结和已实际交出的部分。 */
struct safety_store {
	/* 保护端独占，普通执行端不能清除或覆盖上一次锁存。 */
	struct entelea_safety_status retained;
	struct guard_history history;
	struct guard_clock clock;
	struct safety_entry entries[GUARD_SLOTS];
	struct safety_usage usage[GUARD_HISTORY];
	uint64_t device, channel, energy, units;
};

/*
 * 保护端按独立周期采样。control 是专用的有界驱动入口，按设备策略
 * 写入固定控制量或进入安全状态，禁止获取普通服务的锁。
 * recover 对照实际设备和持久锁存。reset 验证独立解除依据。
 * facts 只读取本地受保护输入，禁止在复核中申请授权。
 * submit 在设备最后可撤回点与封锁、撤销、时钟到期和额度扣减排序，
 * 仅当 gate、fence、时限、实际命令仍匹配才允许写入。明确未交付返回
 * E_NOT_SENT，其他故障视为不明。interrupt 按原引用幂等停止。
 * proof 从独立记录验证最终状态。所有端口同步借用，禁止保留参数。
 */
struct entelea_safety_config {
	void *context;
	struct safety_store *store;
	size_t slots;
	/* period 是最大失察间隔，freshness 是输入有效宽度，均不含上界。 */
	uint64_t device, channel, source, zone, cell, period, freshness;
	/* rate 为每刻度最大绝对变化，后两项是同一设备合同内的累计上限。 */
	uint64_t rate, energy, units;
	int32_t minimum, maximum;
	/* 实验环境不得继承生产许可。安全值写入失败可配置升级至停机。 */
	bool experiment, halt_on_failure;
	entelea_result_t (*sample)(void *context, struct safety_input *out);
	entelea_result_t (*control)(void *context, uint32_t cause,
				    uint64_t epoch, int32_t value);
	entelea_result_t (*recover)(void *context, uint64_t evidence,
				    struct entelea_safety_status *out);
	entelea_result_t (*reset)(void *context, uint64_t authorization,
				  const struct entelea_safety_status *status);
	entelea_result_t (*facts)(void *context, const struct entelea_broker_job *job,
				  const struct entelea_safety_command *command,
				  struct safety_facts *out);
	entelea_result_t (*submit)(void *context, const atomic_uint_fast64_t *gate,
				   const struct entelea_safety_record *record,
				   const struct safety_facts *facts,
				   uint64_t *submission);
	entelea_result_t (*interrupt)(void *context, struct entelea_guard_ref ref);
	entelea_result_t (*proof)(void *context,
				  const struct entelea_guard_evidence *evidence);
};

struct entelea_safety {
	struct entelea_safety_config config;
	/* 唯一跨上下文共享的可变值。零表示封锁，非零是本次开放代次。 */
	atomic_uint_fast64_t gate;
	struct entelea_safety_status status;
	struct guard_clock clock;
	bool recovered, stepping;
};

/*
 * 唯一驱动入口在不可撤回点使用。调用方将比较和接收放在同一
 * 本地临界区，fence 覆盖本次许可、状态与额度的任何变化。
 * current 由驱动在最终接收点重取，不能复用复核时的 facts.input。
 */
bool safety_can_write(const atomic_uint_fast64_t *gate,
		      const struct entelea_safety_record *record,
		      const struct safety_facts *facts, uint64_t fence,
		      const struct safety_input *current);

/* 仅核对输入有效性。独立保护和普通网关各自维护读数连续性。 */
entelea_result_t safety_input_valid(const struct entelea_safety_config *config,
				    const struct safety_input *input);

#endif /* ENTELEA_SAFETY_INTERNAL_H */
