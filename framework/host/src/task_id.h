/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TASK_ID_H
#define ENTELEA_TASK_ID_H

#include <stdint.h>

/**
 * struct entelea_task_id - 同一宿主实例中一项任务的完整标识
 * @generation: 宿主成功启动的代次，从 1 开始，跨重启区分旧通知。
 * @sequence: 本轮成功入队的序号，从 1 开始，区分同一槽的不同使用者。
 *
 * 两个数都要相同才能处理通知。不同宿主的同号任务彼此独立。
 * 这个标识不能替代动作请求号，也不提供任何授权。
 */
struct entelea_task_id {
	uint64_t generation;
	uint64_t sequence;
};

#endif /* ENTELEA_TASK_ID_H */
