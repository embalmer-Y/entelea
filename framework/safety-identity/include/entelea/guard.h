/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_GUARD_H
#define ENTELEA_GUARD_H

#include <entelea/broker_runtime.h>

/**
 * struct entelea_guard_ref - 一项受保护操作的本机引用
 * @action: 原始调度引用。包括执行设备、来源、请求、实例和写入代次。
 * @item: 连续操作已消费的许可号。独立操作固定为 1。
 * @serial: 本地受保护记录号，非零且不回绕。重启后不能从头分配。
 * @domain: 登记域，区分输出通道及签名服务，避免同号误用。
 *
 * 只能交给原服务和可信证据端，不能作为权限凭证。
 */
struct entelea_guard_ref {
	struct entelea_broker_ref action;
	uint64_t item, serial, domain;
};

enum {
	ENTELEA_GUARD_READY = 1,	/* 尚可阻止提交 */
	ENTELEA_GUARD_DENIED,		/* 确认未交付 */
	ENTELEA_GUARD_UNCERTAIN,	/* 交接开始，尚无可靠结论 */
	ENTELEA_GUARD_SENT,		/* 接收端已接手，不证明效果 */
};

/**
 * struct entelea_guard_evidence - 由独立提供方核对的清理证明
 * @ref: 原始完整引用，不能用重启后的写入代次替换。
 * @proof: 非零本地证据索引。由可信端核实下列结论所对应的原件。
 * @outcome: 只允许 SENT 或 DENIED。未知时继续冻结原记录。
 * @stopped: 设备已停止或经核实不需停止，不能从停止请求推导。
 * @accounted: 实际用量和相关证据均已被可信方接收。
 * @released: 执行端已停止借用输入和结果。
 */
struct entelea_guard_evidence {
	struct entelea_guard_ref ref;
	uint64_t proof;
	uint32_t outcome;
	bool stopped, accounted, released;
};

#endif /* ENTELEA_GUARD_H */
