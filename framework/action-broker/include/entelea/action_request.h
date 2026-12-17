/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ACTION_REQUEST_H
#define ENTELEA_ACTION_REQUEST_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/result.h>
#include <entelea/time.h>

/*
 * ActionRequestV1 的动作类别。零保留，避免把未填写的类别当成观察。
 * 数值只标识类别，不能按大小推导风险、权限或是否需要审批。
 */
enum {
	ENTELEA_ACTION_OBSERVE		= 1,	/* 只读观察 */
	ENTELEA_ACTION_WORKSPACE	= 2,	/* 隔离工作区计算 */
	ENTELEA_ACTION_MANAGED_SYSTEM	= 3,	/* 受管软件生命周期 */
	ENTELEA_ACTION_DEVICE_IO	= 4,	/* 有界设备 I/O */
	ENTELEA_ACTION_PHYSICAL_PROCESS	= 5,	/* 物理工艺与试验 */
	ENTELEA_ACTION_REPLICATION	= 6,	/* 复制并启用新设备 */
};

/**
 * struct entelea_action_request_v1 - 受控动作的最小请求
 * @request_id: 关联请求和回执的非零标识
 * @level: 上述六个类别之一，字段宽度不依赖编译器的枚举表示
 * @deadline: 两个字段全零表示无截止时间，否则须携带时钟域标识
 * @idempotent: 调用方的幂等声明，单凭此字段不能决定自动重试
 *
 * 这是已解码的 C 对象。解码方必须在转换前检查整数范围和布尔编码，
 * 不得直接复制结构体内存作为线协议。
 */
struct entelea_action_request_v1 {
	uint64_t request_id;
	uint32_t level;
	entelea_instant_t deadline;
	bool idempotent;
};

/**
 * entelea_action_request_validate() - 校验 V1 请求的字段表示
 * @request: 本次调用期间只读借用的请求，返回后不保留引用
 *
 * 成功和失败都不修改输入。此处不读时钟、不判断过期或授权，
 * 校验成功也不创建回执。受理前仍须核实时基和执行资格。
 *
 * Return: 字段表示合法时返回 ENTELEA_OK。空指针、零请求 ID、
 * 未知类别或缺少时钟域的非零刻度均返回 ENTELEA_E_INVALID。
 */
static inline entelea_result_t
entelea_action_request_validate(const struct entelea_action_request_v1 *request)
{
	if (!request || !request->request_id)
		return ENTELEA_E_INVALID;

	/* 逐项列出 V1 允许的类别，未定义的数值一律拒绝。 */
	switch (request->level) {
	case ENTELEA_ACTION_OBSERVE:
	case ENTELEA_ACTION_WORKSPACE:
	case ENTELEA_ACTION_MANAGED_SYSTEM:
	case ENTELEA_ACTION_DEVICE_IO:
	case ENTELEA_ACTION_PHYSICAL_PROCESS:
	case ENTELEA_ACTION_REPLICATION:
		break;
	default:
		return ENTELEA_E_INVALID;
	}

	/* 全零可省略截止时间。有时钟域时，刻度为零也可以是有效起点。 */
	if (!entelea_instant_is_zero(request->deadline) &&
	    !entelea_instant_has_clock_id(request->deadline))
		return ENTELEA_E_INVALID;

	return ENTELEA_OK;
}

#endif /* ENTELEA_ACTION_REQUEST_H */
