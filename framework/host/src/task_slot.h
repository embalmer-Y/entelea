/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TASK_SLOT_H
#define ENTELEA_TASK_SLOT_H

#include <stdint.h>

#include <entelea/result.h>

/**
 * enum entelea_task_slot_state - 最小宿主对槽内存储的使用状态
 * @ENTELEA_TASK_SLOT_UNPREPARED: 尚未准备或已清理。零初始化从这里开始。
 * @ENTELEA_TASK_SLOT_EMPTY: 已准备好，当前没有任务占用这块存储。
 * @ENTELEA_TASK_SLOT_OCCUPIED: 从入队到回收都占用该槽。即使任务已超时，
 *                              执行端也可能仍在读取输入。
 *
 * 这里只说明存储能否使用，不能据此推断任务是否执行或是否成功。
 */
enum entelea_task_slot_state {
	ENTELEA_TASK_SLOT_UNPREPARED = 0,
	ENTELEA_TASK_SLOT_EMPTY,
	ENTELEA_TASK_SLOT_OCCUPIED,
};

/**
 * struct entelea_task_slot - 最小宿主为一项本地任务持有的存储
 * @state: 由宿主管理的使用状态。首次调用前须用 { 0 } 初始化整个槽。
 * @input: 容纳调用方两个输入字节的副本。交接后执行端只读访问副本，
 *         调用方原始缓冲区的寿命不需要延续到任务结束。
 * @output: 为计算结果预留的一个字节。清零后的零值也可能是合法结果，
 *          不能用字节内容判断是否已有结果。
 *
 * 两个数组的容量只针对当前最小宿主。宿主串行管理槽，存在执行端
 * 引用时不得移动、覆盖或销毁它。
 */
struct entelea_task_slot {
	enum entelea_task_slot_state state;
	uint8_t input[2];
	uint8_t output[1];
};

/**
 * entelea_task_slot_init() - 在接入执行端前准备一个空槽
 * @slot: 宿主持有的未准备槽。成功时清零输入和结果空间，进入空闲状态。
 *
 * Return: 成功返回 ENTELEA_OK。空指针返回 ENTELEA_E_INVALID，占用中
 * 返回 ENTELEA_E_BUSY，已空闲或状态未知返回 ENTELEA_E_STATE。
 * 失败时状态与全部数据保持原值。
 */
entelea_result_t entelea_task_slot_init(struct entelea_task_slot *slot);

/**
 * entelea_task_slot_deinit() - 启动中断或退出时清理空槽
 * @slot: 宿主持有的槽。清理后回到未准备状态，允许重复清理。
 *
 * 只有宿主已按任务回收条件归还了槽，才能清除原任务留下的字节。
 * 本函数不确认结果、不停止执行，也不增加任务回收次数。
 *
 * Return: 清理成功或已处于未准备状态返回 ENTELEA_OK。空指针返回
 * ENTELEA_E_INVALID，占用中返回 ENTELEA_E_BUSY，状态未知返回
 * ENTELEA_E_STATE。失败时状态与全部数据保持原值。
 */
entelea_result_t entelea_task_slot_deinit(struct entelea_task_slot *slot);

#endif /* ENTELEA_TASK_SLOT_H */
