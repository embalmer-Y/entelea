/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ADMISSION_AUDIT_H
#define ENTELEA_ADMISSION_AUDIT_H

#include <entelea/time.h>

#define ENTELEA_ADMISSION_AUDIT_BYTES 97

/**
 * struct entelea_admission_audit - 与受理记录同笔提交的关键事件
 * @sequence: 账本中从一开始的事务号，防止拼接另一笔事件。
 * @request_id: 设备内唯一请求号，由对应账本提供设备域。
 * @source_id: 负责受理的逻辑 Broker，不能用调用方编号代替。
 * @subject_id: 私有通道核实的调用主体。
 * @security_revision: 决策时的安全版本，不能借用恢复时的新值。
 * @observed: 受理核对时点，不代表任务开始执行。
 * @epoch: 解释上述刻度的起点代次，频率随账本保存。
 * @call_digest: 完整规范调用的 SHA-256，避免将审计挂到另一份参数。
 */
struct entelea_admission_audit {
	uint64_t sequence;
	uint64_t request_id;
	uint64_t source_id;
	uint64_t subject_id;
	uint64_t security_revision;
	entelea_instant_t observed;
	uint64_t epoch;
	uint8_t call_digest[32];
};

/**
 * entelea_admission_audit_encode() - 产生固定格式的受理事件副本
 * @event: 已核实事实，调用期间只读借用。
 * @out: 独立可写的固定大小数组，失败保持不变。
 *
 * 格式号后依次写入八个大端整数和完整调用摘要。调用者负责核实
 * 时基与摘要来源，并将编码结果和受理记录放入同一事务。编码过程
 * 不保存输入地址，不更新回执或占用普通诊断队列。
 *
 * Return: 成功为 ENTELEA_OK。空参数、缺少非零标识、时钟域或
 * 代次均返回 ENTELEA_E_INVALID。
 */
entelea_result_t
entelea_admission_audit_encode(const struct entelea_admission_audit *event,
			       uint8_t out[ENTELEA_ADMISSION_AUDIT_BYTES]);

#endif /* ENTELEA_ADMISSION_AUDIT_H */
