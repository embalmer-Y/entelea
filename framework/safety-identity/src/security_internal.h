/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_SECURITY_INTERNAL_H
#define ENTELEA_SECURITY_INTERNAL_H

#include <entelea/security.h>
#include "guard_internal.h"

/* 由可信策略端按实际请求和核准样本独立取得，不能回填调用者的数据。 */
struct security_permission {
	/* 原委托通道的登记代次，不能仅凭同一主体任选连接。 */
	uint64_t binding;
	uint32_t domain;
	uint64_t key, target, approval, sequence, expires;
	uint64_t source, purpose, category, filter;
	/* 最早提交刻度、尚可签发的项数和本次独立证明挑战。 */
	uint64_t next_tick, remaining, challenge;
	size_t length;
	uint8_t digest[32];
};

struct security_signature {
	uint64_t binding;
	struct guard_job saved;
	struct entelea_security_envelope envelope;
};

struct security_binding {
	uint64_t serial;
	struct entelea_identity_binding binding;
	struct entelea_subject_proof proof;
	entelea_instant_t expires;
	struct entelea_timebase basis;
};

/*
 * 一台设备独占，普通服务重新装配时保留。恢复输入由可信宿主提供，
 * 本阶段只验证内存中断，不把 C 对象当作持久格式。
 */
struct security_store {
	struct entelea_security_snapshot floor;
	struct guard_history history;
	struct security_signature signatures[GUARD_SLOTS];
	struct guard_clock clock;
	/* 登记代次跨重启继续分配。审批记录只能代表当时的用途和版本。 */
	uint64_t binding_serial;
	uint64_t decision, decision_revision;
	bool decision_revoked;
	bool occupied, blocked;
};

/*
 * 所有回调均同步借用参数。load 核验本机启动、根及受保护配置后返回。
 * approve 使用原可信根核实精确变更和独立批准。install 在同一受控边界
 * 先使旧权限失效再落盘。authenticate 必须核实实际私有连接的归属。
 * authorize 对照当前 Broker、真实内容、接收组、频率和累计额度。
 * sign 和 deliver 在不可撤回前按同一 job 与内容原子复核当前资格。
 * 它们返回 E_NOT_SENT 须有明确未交付证据。proof 另查独立清理记录。
 */
struct entelea_security_config {
	/* store 由可信宿主独占。slots 是绑定与在途签署各自的容量。 */
	struct security_store *store;
	size_t slots;
	uint64_t device;
	void *context;
	entelea_result_t (*load)(void *context,
				  struct entelea_security_snapshot *out);
	entelea_result_t (*approve)(void *context,
				    const struct entelea_security_snapshot *current,
				    const struct entelea_security_change *change);
	entelea_result_t (*install)(void *context,
				    const struct entelea_security_change *change);
	entelea_result_t (*authenticate)(void *context,
					 const struct entelea_identity_channel *channel,
					 const struct entelea_subject_proof *proof);
	entelea_result_t (*sample)(void *context, entelea_instant_t *now,
				   struct entelea_timebase *current);
	entelea_result_t (*authorize)(void *context,
				      const struct entelea_broker_job *job,
				      struct security_permission *out);
	entelea_result_t (*hash)(const uint8_t *bytes, size_t length,
				 uint8_t *out);
	entelea_result_t (*sign)(void *context, const struct entelea_broker_job *job,
				 const struct entelea_security_content *content,
				 const uint8_t *digest, uint8_t *signature);
	entelea_result_t (*verify)(void *context, uint64_t key,
				   const uint8_t *digest, const uint8_t *signature);
	entelea_result_t (*measure)(void *context, uint8_t *measurements);
	entelea_result_t (*deliver)(void *context,
				    const struct entelea_broker_job *job,
				    const struct entelea_security_envelope *envelope);
	entelea_result_t (*proof)(void *context,
				  const struct entelea_guard_evidence *evidence);
};

struct entelea_security {
	struct entelea_security_config config;
	struct security_binding bindings[GUARD_SLOTS];
	bool closing;
};

/* 操作前重取当前根与时间。失败不得使用缓存的判断。 */
entelea_result_t security_current(struct entelea_security *service);

#endif /* ENTELEA_SECURITY_INTERNAL_H */
