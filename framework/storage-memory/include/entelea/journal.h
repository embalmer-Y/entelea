/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_JOURNAL_H
#define ENTELEA_JOURNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <entelea/result.h>

/* 单条记录上限不包括存储追加的 32 字节校验值。 */
#define ENTELEA_JOURNAL_BYTES 1024

/**
 * struct entelea_journal_record - 一次提交的领域字节序列
 * @size: 实际长度，非零且不超过上限。绝不序列化 size_t 本身。
 * @data: 领域负责版本、序号及内容。存储不解释回执或审计语义。
 */
struct entelea_journal_record {
	size_t size;
	uint8_t data[ENTELEA_JOURNAL_BYTES];
};

/**
 * struct entelea_journal - 独占的双副本追加后端
 * @context: 可信装配持有的介质上下文，整个绑定期间保持有效。
 * @capacity: 每份副本可保存的完整事务数。写满禁止淘汰旧记录。
 * @head: 读取指定副本已提交条数，零表示已确认空，异常须报错。
 * @read: 按副本号和零起始序号读取一条，含校验值。只写容量内，
 *        也允许提交者读回当前暂存项。成功须返回确切长度。
 * @stage: 同一槽先从零偏移写主体，再追加关键记录和校验值。
 *         首段覆盖未提交残片，绝不能改写已提交记录或推进提交点。
 * @commit: 仅在当前提交点等于传入序号时发布整笔事务。调用后出错
 *          表示结果不明，禁止靠再次提交来判断前一次是否成功。
 * @sha256: 可信平台同步计算摘要。只检出内容变化，不认证存储来源。
 *
 * 所有回调串行、同步且不重入。不保留参数地址。存储独立于服务
 * 实例，须能在服务重建时读出原提交点。副本号只取 0 和 1。
 */
struct entelea_journal {
	void *context;
	size_t capacity;
	entelea_result_t (*head)(void *context, unsigned int copy, size_t *out);
	entelea_result_t (*read)(void *context, unsigned int copy, size_t index,
				 uint8_t *out, size_t capacity, size_t *size);
	entelea_result_t (*stage)(void *context, unsigned int copy,
				  size_t index,
				  size_t offset, const uint8_t *data,
				  size_t size);
	entelea_result_t (*commit)(void *context, size_t index);
	entelea_result_t (*sha256)(const uint8_t *data, size_t size,
				   uint8_t out[32]);
};

/**
 * entelea_journal_count() - 核对两份提交点
 * @journal: 独占借用的后端。
 * @out: 成功时写入可信记录条数，失败保持原值。
 *
 * 只核对两份提交点与容量，不逐条读回或修复数据。分歧时不能取较大
 * 或较小的一份继续写。调用者须隔离该后端并核实实际提交状态。
 *
 * Return: 一致为 ENTELEA_OK，越界为 ENTELEA_E_CORRUPT，分歧为
 * ENTELEA_E_CONFLICT。空参数或零容量为 ENTELEA_E_INVALID，缺必要
 * 回调为 ENTELEA_E_UNAVAILABLE。其余沿用后端错误。
 */
entelea_result_t entelea_journal_count(const struct entelea_journal *journal,
				       size_t *out);

/**
 * entelea_journal_read() - 仅读取已提交、校验正确且一致的记录
 * @journal: 串行只读借用。
 * @index: 从零开始，不能把未提交的暂存槽当作可见记录。
 * @out: 成功写入独立副本，失败保持原值。
 *
 * Return: 成功为 ENTELEA_OK，越界为 ENTELEA_E_RANGE，损坏或冲突
 * 为 ENTELEA_E_CORRUPT 或 ENTELEA_E_CONFLICT，其余沿用后端错误。
 */
entelea_result_t
entelea_journal_read(const struct entelea_journal *journal, size_t index,
		     struct entelea_journal_record *out);

/**
 * entelea_journal_append() - 暂存、读回并提交一笔完整事务
 * @journal: 调用期间独占的后端。
 * @index: 调用者预期的下一序号，与介质不一致则不写入。
 * @record: 已显式编码的主体及关键记录，仅在调用内借用。
 * @critical_offset: 关键记录起始字节，两段都必须非空。
 * @uncertain: 必需的故障分类输出。进入提交但未能核实成功时为真，
 *             其余为假。调用者据此保留待核对的资源。
 *
 * Return: 成功为 ENTELEA_OK。写满为 ENTELEA_E_NOMEM，非法布局为
 * ENTELEA_E_INVALID。失败不自动重试，必须结合 uncertain 判断占用。
 */
entelea_result_t
entelea_journal_append(const struct entelea_journal *journal, size_t index,
		       const struct entelea_journal_record *record,
		       size_t critical_offset, bool *uncertain);

#endif /* ENTELEA_JOURNAL_H */
