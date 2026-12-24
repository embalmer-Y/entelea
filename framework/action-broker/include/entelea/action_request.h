/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ACTION_REQUEST_H
#define ENTELEA_ACTION_REQUEST_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/result.h>
#include <entelea/time.h>

/*
 * 执行入口按接手本次操作的一方划分，数值见 Broker LLD §4.2。
 * 例如，调用播放 App、向扬声器输出、停用播放实例分别走三个入口。
 * 入口本身不授予权限。旧类别即使数值相同也不能直接当作入口。
 */
enum {
	ENTELEA_ACTION_APP_OPERATION		= 1,	/* 调用受管 App */
	ENTELEA_ACTION_PLATFORM_OPERATION	= 2,	/* 使用平台资源 */
	ENTELEA_ACTION_SYSTEM_OPERATION		= 3,	/* 系统管理 */
};

/**
 * struct entelea_action_request - 受控动作的最小请求
 * @request_id: 关联本次请求与回执的非零标识，每个子请求有自己的标识
 * @target_kind: 上述三个执行入口之一，零保留，字段宽度固定为 32 位
 * @deadline: 全零表示本请求未指定截止时间，否则须携带时钟域标识
 * @idempotent: 调用方的幂等声明，单凭此字段不能决定自动重试
 *
 * 宿主在可信上下文中关联直接父请求和根请求。即使 deadline 全零，
 * 子请求仍受调用链上各级期限约束。
 *
 * 这是已解码的 C 对象。消息格式版本由外层封装提供。
 * 解码方在转换前检查原始整数和布尔编码，避免截断后误认合法入口。
 * 跨进程传递时须逐字段编码，不得直接复制结构体内存。
 */
struct entelea_action_request {
	uint64_t request_id;
	uint32_t target_kind;
	entelea_instant_t deadline;
	bool idempotent;
};

/**
 * entelea_action_target_kind_is_valid() - 核对声明的执行入口
 * @value: 解码得到的完整无符号整数，或请求对象中的入口值
 *
 * 先按原值匹配，再写入 32 位字段。若提前收窄，4294967297 的低
 * 32 位恰好为 1，会被误认成 App 入口。
 *
 * Return: 仅对 Broker LLD §4.2 列出的三个入口返回 true。
 * 实际由谁接手，仍须由宿主根据可信注册信息核对。
 */
static inline bool entelea_action_target_kind_is_valid(uint64_t value)
{
	switch (value) {
	case ENTELEA_ACTION_APP_OPERATION:
	case ENTELEA_ACTION_PLATFORM_OPERATION:
	case ENTELEA_ACTION_SYSTEM_OPERATION:
		return true;
	default:
		return false;
	}
}

/**
 * entelea_action_deadline_is_valid() - 检查动作请求中的截止时间表示
 * @deadline: 请求方给出的时点，允许用全零表示未指定期限
 *
 * 例如 { 0, 0 } 表示未指定期限，{ 7, 0 } 指定时钟域 7 的零刻度。
 * 时钟域是否可信、期限是否已过，留到准入时核实。
 *
 * Return: 时点全零或时钟域标识非零时返回 true。
 */
static inline bool entelea_action_deadline_is_valid(entelea_instant_t deadline)
{
	return entelea_instant_is_zero(deadline) ||
	       entelea_instant_has_clock_id(deadline);
}

/**
 * entelea_action_request_validate() - 校验动作请求的字段表示
 * @request: 本次调用期间只读借用的请求，返回后不保留引用
 *
 * 成功和失败都不修改输入。此处不读时钟、不判权、不建回执或执行动作。
 * 受理前，宿主仍须按可信注册信息核对入口、操作和版本。
 * Broker 另行核实时基、执行资格及沿途的委托范围和期限。
 *
 * Return: 字段表示合法时返回 ENTELEA_OK。空指针、零请求 ID、
 * 未知入口或缺少时钟域的非零刻度均返回 ENTELEA_E_INVALID。
 */
static inline entelea_result_t
entelea_action_request_validate(const struct entelea_action_request *request)
{
	if (!request || !request->request_id ||
	    !entelea_action_target_kind_is_valid(request->target_kind))
		return ENTELEA_E_INVALID;

	if (!entelea_action_deadline_is_valid(request->deadline))
		return ENTELEA_E_INVALID;

	return ENTELEA_OK;
}

#endif /* ENTELEA_ACTION_REQUEST_H */
