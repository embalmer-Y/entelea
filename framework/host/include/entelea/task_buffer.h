/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TASK_BUFFER_H
#define ENTELEA_TASK_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <entelea/result.h>

/**
 * struct entelea_task_input - 调用方提交任务时借给宿主的只读输入
 * @data: 输入首字节的地址。调用方持有存储，提交期间须保证声明的
 *        范围可读、内容稳定。只有 size 为零时才允许传 NULL。
 * @size: 从 data 开始的有效字节数，不包括尚未填入数据的剩余空间。
 *        零表示空输入，即使 data 非空也不能读取任何字节。
 *
 * 按值传递只复制地址和长度。宿主若要在提交返回后继续使用输入，
 * 须在本次调用内复制字节，不能把这里的地址留给异步执行端。
 */
struct entelea_task_input {
	const uint8_t *data;
	size_t size;
};

/**
 * struct entelea_task_output - 调用方查询任务结果时提供的可写空间
 * @data: 结果缓冲区的起始地址。调用方持有存储，查询期间须保证
 *        声明的范围可写且没有并发访问。只有容量为零时才可传 NULL。
 * @capacity: 从 data 开始最多允许写入的字节数。零表示没有可写空间。
 *            容量不能用作已写长度，也不能据此判断任务是否完成。
 *
 * 宿主只在本次查询期间借用这块空间，返回后不保留地址。
 * 指针和 size_t 仅用于进程内调用，不能把结构体直接作为消息发送。
 */
struct entelea_task_output {
	uint8_t *data;
	size_t capacity;
};

/**
 * entelea_task_input_is_valid() - 检查输入地址与字节数是否相容
 * @input: 按值传入的输入描述。检查时不访问或保留底层数据。
 *
 * Return: 空输入或地址非空时返回 true。调用方仍须保证实际可读
 * 范围足够，具体任务还须检查输入长度是否符合要求。
 */
static inline bool
entelea_task_input_is_valid(struct entelea_task_input input)
{
	return input.size == 0 || input.data != NULL;
}

/**
 * entelea_task_output_is_valid() - 检查输出地址与容量是否相容
 * @output: 按值传入的输出描述。检查时不访问或保留底层数据。
 *
 * Return: 容量为零或地址非空时返回 true。此处无法验证实际分配
 * 大小，写入前还须确认可用容量足以容纳整个结果。
 */
static inline bool
entelea_task_output_is_valid(struct entelea_task_output output)
{
	return output.capacity == 0 || output.data != NULL;
}

/**
 * entelea_task_input_check_size() - 核对任务要求的精确输入长度
 * @input: 按值传入的只读描述。检查时不读取或保留底层字节。
 * @expected: 任务约定的字节数。零表示只接受空输入。
 *
 * Return: 非零长度搭配空地址返回 ENTELEA_E_INVALID。表示合法时，
 * 少一个或多一个字节都返回 ENTELEA_E_RANGE，恰好相等返回 ENTELEA_OK。
 */
entelea_result_t
entelea_task_input_check_size(struct entelea_task_input input, size_t expected);

/**
 * entelea_task_buffer_write() - 从指定偏移写入完整的一段字节
 * @input: 本次要复制的只读字节。调用方保证整个范围可读且内容稳定。
 * @output: 目标缓冲区的起点和总容量。调用方保证声明的范围可写。
 * @offset: 指向调用方持有的可读写字节偏移。传入下一个写入位置，
 *          成功后更新为本次写入末尾的下一位置。偏移从零开始。
 *
 * 输入、输出和偏移的存储须互不重叠。调用期间独占输出和偏移，
 * 返回后不保留任何地址。空输入在合法偏移处成功，不访问底层字节，
 * 也不推进偏移。失败时整个缓冲区和偏移均保持原值。
 *
 * Return: 描述非法或 offset 为空返回 ENTELEA_E_INVALID，偏移超过
 * 总容量返回 ENTELEA_E_RANGE，剩余容量不足返回 ENTELEA_E_NOMEM，
 * 写入成功返回 ENTELEA_OK。
 */
entelea_result_t
entelea_task_buffer_write(struct entelea_task_input input,
			  struct entelea_task_output output, size_t *offset);

#endif /* ENTELEA_TASK_BUFFER_H */
