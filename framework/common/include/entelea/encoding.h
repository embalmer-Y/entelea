/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_ENCODING_H
#define ENTELEA_ENCODING_H

#include <entelea/bytes.h>

/*
 * 只用于明确指定固定宽度和大端序的字段。消息版本、字段顺序、
 * 尾部及可选字段仍由各自的解码器检查。四个接口均为同步调用，
 * 输入由调用方保持稳定，偏移与所有输出独占且互不重叠，不保留地址。
 * 只有成功才推进偏移。失败时偏移、目标字节和数值输出均不变。
 */

/**
 * entelea_read_u64_be() - 从当前位置读取一个八字节无符号整数
 * @input: 只读记录的完整有效范围。
 * @offset: 字节偏移，成功时前进八字节。
 * @out: 调用方提供的完整数值存储。收窄前须另行检查领域范围。
 *
 * Return: 参数非法为 ENTELEA_E_INVALID，越界或截断为 ENTELEA_E_RANGE，
 * 成功为 ENTELEA_OK。
 */
entelea_result_t entelea_read_u64_be(struct entelea_bytes input,
				     size_t *offset, uint64_t *out);

/**
 * entelea_write_u64_be() - 按大端顺序写一个八字节无符号整数
 * @output: 调用方的可写范围，容量包括已经写过的前缀。
 * @offset: 字节偏移，成功时前进八字节。
 * @value: 由领域核对过的完整整数，不依赖本机字长。
 *
 * Return: 参数非法为 ENTELEA_E_INVALID，偏移越界为 ENTELEA_E_RANGE，
 * 容量不足为 ENTELEA_E_NOMEM，成功为 ENTELEA_OK。
 */
entelea_result_t entelea_write_u64_be(struct entelea_buffer output,
				      size_t *offset, uint64_t value);

/**
 * entelea_read_result_be() - 读取有符号四字节公共结果码
 * @input: 调用方提供的只读记录范围。
 * @offset: 字节偏移，成功时前进四字节。
 * @out: 已通过公共值表的结果。调用方仍须检查领域允许的子集。
 *
 * Return: 参数或结果码非法为 ENTELEA_E_INVALID，越界或截断为
 * ENTELEA_E_RANGE，成功为 ENTELEA_OK。返回值与读到的结果相互独立。
 */
entelea_result_t entelea_read_result_be(struct entelea_bytes input,
					size_t *offset, entelea_result_t *out);

/**
 * entelea_write_result_be() - 按四字节大端补码保存公共结果原值
 * @output: 调用方的可写记录范围。
 * @offset: 字节偏移，成功时前进四字节。
 * @value: 已无损投影到公共类型的结果值，不接受表外扩展。
 *
 * Return: 参数或结果码非法为 ENTELEA_E_INVALID，偏移越界为
 * ENTELEA_E_RANGE，容量不足为 ENTELEA_E_NOMEM，成功为 ENTELEA_OK。
 */
entelea_result_t
entelea_write_result_be(struct entelea_buffer output, size_t *offset,
			entelea_result_t value);

#endif /* ENTELEA_ENCODING_H */
