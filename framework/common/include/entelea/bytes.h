/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_BYTES_H
#define ENTELEA_BYTES_H

#include <stddef.h>

#include <entelea/result.h>

/**
 * struct entelea_bytes - 进程内借用的一段只读字节
 * @data: 由提供方持有的首地址。借用期间内容稳定，空范围可为 NULL。
 * @size: 从首地址开始实际可读的字节数，不是消息中自报的长度。
 *
 * 按值传递只复制描述。不得把指针和宿主字长写入消息或持久记录。
 */
struct entelea_bytes {
	const uint8_t *data;
	size_t size;
};

/**
 * struct entelea_buffer - 调用方在同步调用期间独占的可写空间
 * @data: 可写首地址。容量为零时允许 NULL，返回后仍归调用方。
 * @capacity: 从首地址起可写的总字节数，不表示已有多少数据。
 */
struct entelea_buffer {
	uint8_t *data;
	size_t capacity;
};

/**
 * entelea_bytes_read() - 从当前位置借用一段连续字节
 * @input: 调用方保证实际可读且内容稳定的原范围。
 * @length: 本次要取的字节数。零长度不访问数据。
 * @offset: 调用方独占的字节偏移，成功后指向下一个未读字节。
 * @out: 独立的子视图存储。空段统一返回空地址和零长度。
 *
 * 输出与偏移及输入存储互不重叠。返回的非空子视图与原输入共享
 * 数据和借用期限，异步保留前须另行取得所有权或复制。
 *
 * Return: 参数非法返回 ENTELEA_E_INVALID。偏移越界或剩余字节不足
 * 返回 ENTELEA_E_RANGE。失败不改两个输出，成功返回 ENTELEA_OK。
 */
entelea_result_t entelea_bytes_read(struct entelea_bytes input, size_t length,
				    size_t *offset, struct entelea_bytes *out);

/**
 * entelea_bytes_write() - 在给定位置一次写入全部输入
 * @input: 调用期间借用的只读字节，空输入不访问数据。
 * @output: 调用方提供并独占的目标空间，不与输入重叠。
 * @offset: 独立的可读写字节偏移，成功后指向本次写入之后的位置。
 *
 * 调用方保证声明的实际范围有效。返回后不保留地址。
 *
 * Return: 参数非法为 ENTELEA_E_INVALID，偏移越界为 ENTELEA_E_RANGE，
 * 空间不足为 ENTELEA_E_NOMEM。失败时目标与偏移均不变。
 * 完整写入或合法位置的空写入返回 ENTELEA_OK。
 */
entelea_result_t entelea_bytes_write(struct entelea_bytes input,
				     struct entelea_buffer output,
				     size_t *offset);

#endif /* ENTELEA_BYTES_H */
