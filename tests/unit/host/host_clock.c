/* SPDX-License-Identifier: Apache-2.0 */
#include "host_clock.h"

#include <test_clock.h>

#include <stdio.h>

/* 时钟域 7，每秒 1000 刻度，起点代次 1，时基有效。 */
static const struct entelea_timebase initial = { 7, 1000, 1, true };

struct clock_probe {
	struct entelea_test_clock clock;	/* 测试驱动持有的可控时钟 */
	unsigned int reads;		/* 进入读取回调的累计次数 */
	struct entelea_timebase *change;	/* 非空时模拟采样期间换代 */
};

static entelea_result_t probe_read(void *context, entelea_instant_t *out)
{
	struct clock_probe *probe = context;
	entelea_result_t result;

	probe->reads++;
	result = entelea_test_clock_read(&probe->clock, out);
	/* 同一线程中，读数已写出但回调还没返回，域和刻度都没变。 */
	if (probe->change)
		probe->change->epoch++;
	return result;
}

/* 逐字段检查解绑和失败后的状态，避免比较结构体的填充字节。 */
static bool is_empty(const struct entelea_host_clock *binding)
{
	return !binding->source.read && !binding->source.context &&
	       !binding->timebase.clock_id && !binding->timebase.epoch &&
	       !binding->timebase.ticks_per_second &&
	       !binding->timebase.valid &&
	       entelea_instant_is_zero(binding->sample);
}

static bool check_arguments(void)
{
	struct entelea_host_clock binding = { 0 };
	struct clock_probe probe = { 0 };
	entelea_clock_t source = { &probe, probe_read };
	entelea_result_t result;

	/* 在参数和来源就绪前，不得读取时钟或保留上下文。 */
	result = entelea_host_clock_bind(NULL, &source, &initial);
	if (result != ENTELEA_E_INVALID)
		return false;
	result = entelea_host_clock_bind(&binding, NULL, &initial);
	if (result != ENTELEA_E_INVALID || !is_empty(&binding))
		return false;
	result = entelea_host_clock_bind(&binding, &source, NULL);
	if (result != ENTELEA_E_UNAVAILABLE || !is_empty(&binding))
		return false;

	source.read = NULL;
	result = entelea_host_clock_bind(&binding, &source, &initial);
	return result == ENTELEA_E_UNAVAILABLE && !probe.reads &&
	       is_empty(&binding) &&
	       entelea_host_clock_unbind(NULL) == ENTELEA_E_INVALID;
}

/* 无状态来源没有上下文。用宽整数检查保存样本和时基时没有截断。 */
static entelea_result_t fixed_read(void *context, entelea_instant_t *out)
{
	if (context)
		return ENTELEA_E_IO;
	out->clock_id = UINT32_MAX;
	out->ticks = UINT64_MAX;
	return ENTELEA_OK;
}

static bool check_stateless(void)
{
	struct entelea_host_clock binding = { 0 };
	const entelea_clock_t source = { NULL, fixed_read };
	const struct entelea_timebase current = {
		UINT32_MAX, UINT64_MAX, UINT64_MAX, true
	};
	entelea_result_t result;

	result = entelea_host_clock_bind(&binding, &source, &current);
	if (result != ENTELEA_OK || binding.source.context ||
	    binding.source.read != fixed_read ||
	    binding.sample.clock_id != UINT32_MAX ||
	    binding.sample.ticks != UINT64_MAX ||
	    binding.timebase.clock_id != UINT32_MAX ||
	    binding.timebase.ticks_per_second != UINT64_MAX ||
	    binding.timebase.epoch != UINT64_MAX || !binding.timebase.valid)
		return false;

	/* 绑定状态由读取接口决定，不能拿空上下文当成未绑定。 */
	result = entelea_host_clock_bind(&binding, &source, &current);
	return result == ENTELEA_E_STATE &&
	       entelea_host_clock_unbind(&binding) == ENTELEA_OK;
}

static bool check_timebase(void)
{
	struct entelea_host_clock binding = { 0 };
	struct clock_probe probe = { .clock = { { 7, 10 }, 1, false } };
	entelea_clock_t source = { &probe, probe_read };
	struct entelea_timebase current = initial;
	entelea_result_t result;

	/* 存在映射时，先取得读数，才能判断它是否属于这个时钟域。 */
	current.clock_id = 8;
	result = entelea_host_clock_bind(&binding, &source, &current);
	if (result != ENTELEA_E_INVALID || probe.reads != 1 ||
	    !is_empty(&binding))
		return false;

	current = initial;
	current.valid = false;
	result = entelea_host_clock_bind(&binding, &source, &current);
	if (result != ENTELEA_E_STALE || probe.reads != 2 ||
	    !is_empty(&binding))
		return false;

	/* 若在读取之后才保存快照，新旧起点会被误判为相同。 */
	current = initial;
	probe.change = &current;
	result = entelea_host_clock_bind(&binding, &source, &current);
	return result == ENTELEA_E_STALE && probe.reads == 3 &&
	       current.epoch == 2 && is_empty(&binding);
}

static bool check_lifetime(void)
{
	struct entelea_host_clock binding = { 0 };
	struct clock_probe probe = { .clock = { { 7, 10 }, 1, true } };
	struct clock_probe other = { .clock = { { 7, 35 }, 2, false } };
	entelea_clock_t source = { &probe, probe_read };
	struct entelea_timebase current = initial;
	entelea_result_t result;

	/* 读取失败优先于时基失效。故障解除后可直接重试，无须解绑。 */
	current.valid = false;
	result = entelea_host_clock_bind(&binding, &source, &current);
	if (result != ENTELEA_E_IO || probe.reads != 1 || !is_empty(&binding))
		return false;
	current.valid = true;
	probe.clock.fail_read = false;
	result = entelea_host_clock_bind(&binding, &source, &current);
	if (result != ENTELEA_OK || probe.reads != 2)
		return false;

	/* 改写外部描述，尝试改绑另一来源。原绑定与读数都须保留。 */
	source.context = &other;
	if (entelea_test_clock_restart(&probe.clock) != ENTELEA_OK)
		return false;
	current.epoch = probe.clock.epoch;
	result = entelea_host_clock_bind(&binding, &source, &current);
	if (result != ENTELEA_E_STATE || probe.reads != 2 || other.reads ||
	    binding.source.context != &probe ||
	    binding.source.read != probe_read ||
	    binding.sample.clock_id != 7 || binding.sample.ticks != 10 ||
	    binding.timebase.clock_id != 7 || !binding.timebase.valid ||
	    binding.timebase.ticks_per_second != 1000 ||
	    binding.timebase.epoch != 1)
		return false;

	/* 解绑不读时钟，不销毁来源。再绑定应得到新代次的零刻度。 */
	if (entelea_host_clock_unbind(&binding) != ENTELEA_OK ||
	    !is_empty(&binding) ||
	    entelea_host_clock_unbind(&binding) != ENTELEA_OK ||
	    !is_empty(&binding) || probe.reads != 2)
		return false;
	source.context = &probe;
	result = entelea_host_clock_bind(&binding, &source, &current);
	return result == ENTELEA_OK && probe.reads == 3 &&
	       binding.timebase.epoch == 2 && binding.sample.clock_id == 7 &&
	       binding.sample.ticks == 0 &&
	       entelea_host_clock_unbind(&binding) == ENTELEA_OK;
}

int main(void)
{
	if (!check_arguments()) {
		fprintf(stderr, "host clock arguments\n");
		return 1;
	}
	if (!check_stateless()) {
		fprintf(stderr, "host clock stateless source\n");
		return 1;
	}
	if (!check_timebase()) {
		fprintf(stderr, "host clock timebase\n");
		return 1;
	}
	if (!check_lifetime()) {
		fprintf(stderr, "host clock binding lifetime\n");
		return 1;
	}
	return 0;
}
