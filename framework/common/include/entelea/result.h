/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_RESULT_H
#define ENTELEA_RESULT_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>

/**
 * typedef entelea_result_t - Entelea V1 公共结果码
 *
 * 同步调用和被查询对象各有自己的结果。例如，查询可以返回
 * ENTELEA_OK，此时读到的对象仍可能是 ENTELEA_PENDING。
 *
 * 接口和存储字段使用有符号的定宽整数。下面的枚举只给常量命名，
 * 编译器选择的枚举宽度不会影响结果字段。跨平台传输须显式编码。
 */
typedef int32_t entelea_result_t;

/* 数值由 docs/lld/common.md 第 3 节约定，调整顺序时也要保留原值。 */
enum {
	ENTELEA_OK		= 0,	/* 调用或对象已成功完成 */
	ENTELEA_PENDING		= 1,	/* 对象已建立，尚未终结 */
	ENTELEA_E_CANCELLED	= -1,	/* 已按取消结算 */
	ENTELEA_E_INVALID	= -2,	/* 参数、编码或字段组合非法 */
	ENTELEA_E_STATE		= -3,	/* 当前状态不允许此操作 */
	ENTELEA_E_RANGE		= -4,	/* 数值或长度越界 */
	ENTELEA_E_PERM		= -5,	/* 授权或策略拒绝 */
	ENTELEA_E_BUSY		= -6,	/* 所需实例或执行槽暂时不可用 */
	ENTELEA_E_NOMEM		= -7,	/* 内存、存储或结果容量不足 */

	/* 只有独立证据能证明未发送，I/O 错误和超时都可能发生在提交后。 */
	ENTELEA_E_IO		= -8,	/* I/O、存储或适配器错误 */
	ENTELEA_E_TIMEOUT	= -9,	/* 已超过约定时限 */
	ENTELEA_E_NOT_SENT	= -10,	/* 已证实未交给执行后端 */

	ENTELEA_E_UNSUPPORTED	= -11,	/* 能力、版本或行为尚未实现 */
	ENTELEA_E_UNAVAILABLE	= -12,	/* 已有能力或依赖当前不可用 */
	ENTELEA_E_STALE		= -13,	/* 版本、代次、许可或时基失效 */
	ENTELEA_E_CONFLICT	= -14,	/* 同一标识绑定了不同内容 */
	ENTELEA_E_CORRUPT	= -15,	/* 记录、镜像或证据损坏 */
	ENTELEA_E_INVALID_SIG	= -16,	/* 签名、摘要或验签来源不符 */
};

/* sizeof 以字节计，CHAR_BIT 给出每字节的位数。 */
_Static_assert(sizeof(entelea_result_t) * CHAR_BIT == 32, "result width");
_Static_assert((entelea_result_t)-1 < 0, "result must be signed");

/* 逐项对照 V1 的固定数值。#name 让编译错误直接指出改动的符号。 */
#define ENTELEA_ASSERT_RESULT(name, value) \
	_Static_assert((name) == (value), #name " differs from V1")

ENTELEA_ASSERT_RESULT(ENTELEA_OK, 0);
ENTELEA_ASSERT_RESULT(ENTELEA_PENDING, 1);
ENTELEA_ASSERT_RESULT(ENTELEA_E_CANCELLED, -1);
ENTELEA_ASSERT_RESULT(ENTELEA_E_INVALID, -2);
ENTELEA_ASSERT_RESULT(ENTELEA_E_STATE, -3);
ENTELEA_ASSERT_RESULT(ENTELEA_E_RANGE, -4);
ENTELEA_ASSERT_RESULT(ENTELEA_E_PERM, -5);
ENTELEA_ASSERT_RESULT(ENTELEA_E_BUSY, -6);
ENTELEA_ASSERT_RESULT(ENTELEA_E_NOMEM, -7);
ENTELEA_ASSERT_RESULT(ENTELEA_E_IO, -8);
ENTELEA_ASSERT_RESULT(ENTELEA_E_TIMEOUT, -9);
ENTELEA_ASSERT_RESULT(ENTELEA_E_NOT_SENT, -10);
ENTELEA_ASSERT_RESULT(ENTELEA_E_UNSUPPORTED, -11);
ENTELEA_ASSERT_RESULT(ENTELEA_E_UNAVAILABLE, -12);
ENTELEA_ASSERT_RESULT(ENTELEA_E_STALE, -13);
ENTELEA_ASSERT_RESULT(ENTELEA_E_CONFLICT, -14);
ENTELEA_ASSERT_RESULT(ENTELEA_E_CORRUPT, -15);
ENTELEA_ASSERT_RESULT(ENTELEA_E_INVALID_SIG, -16);

#undef ENTELEA_ASSERT_RESULT

/**
 * entelea_result_is_valid() - 检查整数是否为 V1 定义的公共结果码
 * @value: 可由 int64_t 无损表示的原始整数
 *
 * 校验通过后再转为 entelea_result_t。若先截掉高位，2 的 32 次方
 * 就会变成 ENTELEA_OK。具体接口还须检查自身允许的结果子集。
 *
 * Return: 已定义的结果码返回 true，其余值返回 false。
 */
static inline bool entelea_result_is_valid(int64_t value)
{
	/* 上面的断言逐项固定了 V1 的 18 个值，区间内没有空缺。 */
	return value >= ENTELEA_E_INVALID_SIG && value <= ENTELEA_PENDING;
}

#endif /* ENTELEA_RESULT_H */
