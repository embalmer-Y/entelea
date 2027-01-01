/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_RUNTIME_INTERNAL_H
#define ENTELEA_RUNTIME_INTERNAL_H

#include "runtime_storage.h"

/* 单次获取，失败者不能替持有者释放。回调期间只保留对应推进权。 */
static inline bool host_try(atomic_bool *lock)
{
	return !atomic_exchange_explicit(lock, true, memory_order_acquire);
}

/* 仅持锁者调用。发布锁内修改，原样传回调用结果，不撤销已完成的工作。 */
static inline entelea_result_t
host_leave(atomic_bool *lock, entelea_result_t rc)
{
	atomic_store_explicit(lock, false, memory_order_release);
	return rc;
}

/* 关闭中仍须接收释放证据。允许进入不意味着还可以提交新任务。 */
static inline bool host_active(const struct entelea_host_runtime *runtime)
{
	int state = atomic_load(&runtime->state);

	return state == ENTELEA_HOST_READY || state == ENTELEA_HOST_CLOSING;
}

/* 以下本地槽操作均须由入口锁保护，不跨回调借用查询得到的可变指针。 */
struct entelea_local_slot *
host_lookup(struct entelea_host_runtime *runtime,
	    struct entelea_task_id task_id);

/* 使用已有读数。先更新独立计数，再尝试排入普通事件，队满不影响清理。 */
void host_event(struct entelea_host_runtime *runtime,
		struct entelea_local_slot *slot,
		enum entelea_host_event_kind kind, entelea_result_t result,
		entelea_instant_t observed);

/* 同时满足结果消费与释放条件才清槽。成功回收后旧标识立即失效。 */
void host_reclaim(struct entelea_host_runtime *runtime,
		  struct entelea_local_slot *slot,
		  entelea_instant_t observed);

/* 只在独占装配时安装端口。恢复和动作推进串行，均不持宿主入口锁。 */
void host_install(struct entelea_host_runtime *runtime);

/* 重建后再同步后端。任一步失败都保留限制，禁止普通交接。 */
entelea_result_t host_restore(struct entelea_host_runtime *runtime);

#endif /* ENTELEA_RUNTIME_INTERNAL_H */
