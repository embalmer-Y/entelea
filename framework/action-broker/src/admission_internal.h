/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ADMISSION_INTERNAL_H
#define ENTELEA_ADMISSION_INTERNAL_H

#include <entelea/broker.h>
#include "call_encode.h"

/*
 * 仅在 Broker 独占区内写入。entry、规范字节和摘要必须对应同一次核验。
 * index 是预期的下一提交位置。调用者先将 uncertain 置为 false，若账本
 * 提交结果存疑则按其回写值保留预留，不能因返回错误就立即重试。
 */
entelea_result_t
entelea_admission_store(const struct entelea_journal *journal, size_t index,
			const struct entelea_admission_entry *entry,
			const struct entelea_call_bytes *bytes,
			const uint8_t digest[32], bool *uncertain);

/*
 * 独占重建时读取指定位置。按原受理时基核对期限，重新计算调用与参数
 * 摘要并核实审计记录。成功才写出独立副本。失败不得发布部分索引。
 */
entelea_result_t
entelea_admission_load(const struct entelea_broker_storage *storage,
		       size_t index, struct entelea_admission_entry *out);

#endif /* ENTELEA_ADMISSION_INTERNAL_H */
