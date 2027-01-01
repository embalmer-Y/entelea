/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_GUARD_INTERNAL_H
#define ENTELEA_GUARD_INTERNAL_H

#include <string.h>
#include <entelea/guard.h>

/* 调用方独占的重放下限。满时拒绝新请求，不淘汰旧请求防重记录。 */
#define GUARD_SLOTS 8
#define GUARD_HISTORY 32

struct guard_history {
	struct entelea_guard_ref last[GUARD_HISTORY];
	uint64_t serial;
	bool cancelled[GUARD_HISTORY];
};

/* 深复制调度上下文，异步复核时不能沿用 Broker 栈上的指针。 */
struct guard_job {
	struct entelea_guard_ref ref;
	struct entelea_principal owner;
	struct entelea_broker_proposal proposal;
	struct entelea_broker_evidence item;
	uint64_t revision, sequence;
	uint8_t command[32];
	uint32_t outcome;
};

struct guard_clock {
	entelea_instant_t last;
	struct entelea_timebase basis;
};

/* 本地同步端口不允许以 pending 或未知整数作为合法结果。 */
static inline entelea_result_t guard_status(entelea_result_t rc)
{
	if (rc > 0 || !entelea_result_is_valid(rc))
		return ENTELEA_E_STATE;
	return rc;
}

bool guard_owner_equal(const struct entelea_principal *left,
			  const struct entelea_principal *right);

bool guard_action_equal(struct entelea_broker_ref left,
			struct entelea_broker_ref right);
bool guard_equal(struct entelea_guard_ref left, struct entelea_guard_ref right);
entelea_result_t guard_sample(struct guard_clock *clock, entelea_instant_t now,
			      const struct entelea_timebase *current);
entelea_result_t guard_capture(const struct entelea_broker_job *job,
			       uint64_t device, uint64_t domain,
			       struct guard_job *saved);
struct entelea_broker_job guard_restore(const struct guard_job *saved);
entelea_result_t guard_reserve(struct guard_history *history,
			       struct guard_job *saved);
/* 取消的是原调度权，跨项号且不随当前记录清理消失。 */
void guard_cancel(struct guard_history *history, struct entelea_broker_ref action);
entelea_result_t guard_finish(const struct guard_job *saved,
			      const struct entelea_guard_evidence *evidence);

#endif /* ENTELEA_GUARD_INTERNAL_H */
