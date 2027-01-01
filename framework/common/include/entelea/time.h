/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_TIME_H
#define ENTELEA_TIME_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/result.h>

/**
 * struct entelea_instant - Entelea 逻辑时点
 * @clock_id: 时钟域标识，零表示未指定时钟域
 * @ticks: 该域内的刻度计数，允许从零开始
 *
 * 刻度单位和起点由可信装配确定。相同的刻度值在不同域中可能
 * 指向不同的时刻。跨边界传输须逐字段编码，不能复制结构体内存。
 */
typedef struct entelea_instant {
	uint32_t clock_id;
	uint64_t ticks;
} entelea_instant_t;

/**
 * entelea_instant_is_zero() - 检查时点的两个字段是否全零
 * @instant: 待检查的时点
 *
 * 只有字段合同明确允许时，全零才表示缺省，例如没有截止时间。
 * 未知的采样时间须单独标记，不能用全零代替。
 *
 * Return: 两个字段都为零时返回 true，否则返回 false。
 */
static inline bool entelea_instant_is_zero(entelea_instant_t instant)
{
	return instant.clock_id == 0 && instant.ticks == 0;
}

/**
 * entelea_instant_has_clock_id() - 检查时点是否携带时钟域标识
 * @instant: 待检查的时点
 *
 * 有标识的时点允许刻度为零。反过来，非零刻度缺少标识时，
 * 调用方必须拒绝该时点，不能自行补上本地时钟域。
 * 标识是否对应可信时钟域，仍须由装配方确认。
 *
 * Return: 时钟域标识非零时返回 true，否则返回 false。
 */
static inline bool entelea_instant_has_clock_id(entelea_instant_t instant)
{
	return instant.clock_id != 0;
}

/**
 * entelea_instant_same_clock_id() - 检查两个时点是否携带相同的时钟域标识
 * @left: 第一个时点
 * @right: 第二个时点
 *
 * 两个零标识无法证明时点同域。即使标识匹配，比较刻度前仍须
 * 确认时基可信，并排除时钟回退或重启导致的起点变化。
 *
 * Return: 两个标识相同且非零时返回 true，否则返回 false。
 */
static inline bool entelea_instant_same_clock_id(entelea_instant_t left,
						 entelea_instant_t right)
{
	return entelea_instant_has_clock_id(left) &&
	       left.clock_id == right.clock_id;
}

/**
 * struct entelea_clock - 由装配方提供的同步时钟
 * @context: 传给 read 的来源私有数据。装配方持有，无状态来源可填 NULL。
 * @read: 读取一次当前时点的回调。留空表示尚未接入时钟来源。
 *
 * 回调成功时必须同时写出非零时钟域标识和该域内的当前刻度。
 * 刻度可以为零，单位和起点沿用时钟域的约定。读取失败时不能
 * 用旧值报告成功。回调的输出指针只在本次调用期间有效。
 *
 * 装配方须保证调用期间绑定不变、上下文有效。若来源不支持并发
 * 读取，调用方须串行访问。Common 不持有或释放来源的资源。
 */
typedef struct entelea_clock {
	void *context;
	entelea_result_t (*read)(void *context, entelea_instant_t *out);
} entelea_clock_t;

/**
 * entelea_clock_read() - 从注入的时钟同步取得一个时点
 * @clock: 本次调用借用的时钟，按原样将上下文传给回调
 * @out: 调用方提供的独立存储，不能与时钟或来源状态重叠
 *
 * 仅在参数有效且已接入来源时调用一次回调。这里检查时点表示，
 * 不验证时基是否可信，也不判断回退或过期。失败时保持 *out 原值，
 * 调用方只能在返回 ENTELEA_OK 后使用本次读数。
 *
 * Return: 成功返回 ENTELEA_OK。空参数返回 ENTELEA_E_INVALID，
 * 缺少回调返回 ENTELEA_E_UNAVAILABLE。来源报告的 ENTELEA_E_IO、
 * ENTELEA_E_UNAVAILABLE、ENTELEA_E_STALE 和 ENTELEA_E_RANGE 原样
 * 返回。其他返回码或成功时缺少时钟域均返回 ENTELEA_E_STATE。
 */
entelea_result_t
entelea_clock_read(const entelea_clock_t *clock, entelea_instant_t *out);

/**
 * struct entelea_timebase - 可信宿主为一个时钟域提供的时基快照
 * @clock_id: 非零时钟域标识，必须与这个时基所解释的时点一致。
 * @ticks_per_second: 每秒包含的刻度数，必须非零。例如 1000 表示
 *                    一个刻度为一毫秒。频率变化会改变刻度的含义。
 * @epoch: 非零起点代次。同域重启后若计时起点改变，必须更换代次，
 *         即使新时钟已经走到与旧读数相同的刻度。
 * @valid: 宿主对该时基有效性的判断。为 false 时不能沿用该时基。
 *
 * 宿主在取得时点时按值保存当时的映射，不能只保存指向可变映射的
 * 指针。否则重启后旧时点也会看到新代次。请求和 App 不能自填时基。
 */
struct entelea_timebase {
	uint32_t clock_id;
	uint64_t ticks_per_second;
	uint64_t epoch;
	bool valid;
};

/**
 * entelea_instant_check_timebase() - 检查一个时点能否沿用原来的时基
 * @instant: 需要解释的时点，刻度可以为零
 * @saved: 取得该时点时保存的时基，缺失时传 NULL
 * @current: 宿主提供的当前时基，查不到该域时传 NULL
 *
 * 两份映射仅在调用期间只读借用，调用方须保证内容稳定。此处只检查
 * 刻度的单位和起点是否仍然适用，不判断时点早晚或期限是否已过。
 *
 * Return: 缺少映射返回 ENTELEA_E_UNAVAILABLE。零标识、零频率、
 * 零代次或跨域返回 ENTELEA_E_INVALID。时基失效、频率或起点改变
 * 返回 ENTELEA_E_STALE。全部检查通过返回 ENTELEA_OK。
 */
entelea_result_t
entelea_instant_check_timebase(entelea_instant_t instant,
			       const struct entelea_timebase *saved,
			       const struct entelea_timebase *current);

/**
 * entelea_clock_check_progress() - 检查同一来源的连续读数是否回退
 * @previous: 上一次成功读取并接受的时点
 * @saved: 与 previous 一起保存的时基快照
 * @now: 本次成功读取的时点，读取失败时不能拿旧输出代替
 * @current: 与 now 对应的当前时基
 *
 * 两份映射按上面的时点检查合同只读借用。调用方按采样顺序提供
 * 读数，不能把截止时间当作上一次读数。函数不保存或更新历史。
 *
 * Return: 映射缺失、字段非法或时基失效沿用时点检查的错误码。
 * 两次读数不同域返回 ENTELEA_E_INVALID。刻度回退返回
 * ENTELEA_E_STALE，刻度相同或前进返回 ENTELEA_OK。
 */
entelea_result_t
entelea_clock_check_progress(entelea_instant_t previous,
			     const struct entelea_timebase *saved,
			     entelea_instant_t now,
			     const struct entelea_timebase *current);

/**
 * entelea_instant_compare() - 比较同一有效时基下两个时点的先后
 * @left: 左侧时点，可以早于、等于或晚于右侧时点
 * @left_saved: 取得 left 时由可信宿主按值保存的时基快照
 * @right: 右侧时点，调用时不要求两个时点按采样顺序排列
 * @right_saved: 取得 right 时保存的快照，交换两个时点时也须交换各自的快照
 * @current: 两侧共用的当前时基，用于识别已经失效的旧快照
 * @order: 调用方提供的独立输出，不能与时基重叠。成功时 left 早于 right
 *         写入 -1，相等写入 0，晚于 right 写入 1。失败保持原值，
 *         调用方只能在返回 ENTELEA_OK 后使用本次比较结果。
 *
 * 三份映射只在调用期间只读借用，调用方须保证其内容稳定。缺失的
 * 映射传 NULL，不能用当前映射补填历史快照。函数不读取时钟，
 * 也不把左侧刻度较大解释为时钟回退。
 *
 * Return: 成功返回 ENTELEA_OK。空输出优先返回 ENTELEA_E_INVALID。
 * 其余错误按映射缺失、字段非法或跨域、时基失效的顺序，分别返回
 * ENTELEA_E_UNAVAILABLE、ENTELEA_E_INVALID、ENTELEA_E_STALE。
 */
entelea_result_t
entelea_instant_compare(entelea_instant_t left,
			const struct entelea_timebase *left_saved,
			entelea_instant_t right,
			const struct entelea_timebase *right_saved,
			const struct entelea_timebase *current, int *order);

/**
 * entelea_instant_delta_ticks() - 计算同一有效时基下的非负刻度差
 * @start: 区间起点，计算剩余时间时传入当前读数
 * @start_saved: 取得起点时由可信宿主保存的时基快照
 * @end: 区间终点，计算剩余时间时传入已指定的截止时点
 * @end_saved: 终点对应的原快照，不能用重启后的映射补填
 * @current: 两端共用的当前时基，核对时钟域、频率、代次及有效性
 * @out: 调用方提供的独立输出，不得与时基重叠。成功时写入精确的
 *       刻度数，范围为 0 到 UINT64_MAX。失败保持原值。
 *
 * 三份映射只在调用期间只读借用，内容须稳定，缺失时传 NULL。
 * 这里计算指定方向的区间，不读取时钟，也不判断终点是否已过期。
 *
 * Return: 成功返回 ENTELEA_OK。空输出优先返回 ENTELEA_E_INVALID。
 * 时基错误沿用 entelea_instant_compare() 的返回码和优先级。
 * 只有两端可比且终点早于起点时才返回 ENTELEA_E_RANGE。
 */
entelea_result_t
entelea_instant_delta_ticks(entelea_instant_t start,
			    const struct entelea_timebase *start_saved,
			    entelea_instant_t end,
			    const struct entelea_timebase *end_saved,
			    const struct entelea_timebase *current,
			    uint64_t *out);

/**
 * entelea_instant_delta_ns() - 将非负时间差向下取整到纳秒
 * @start: 区间起点，按所属时钟域的刻度计数
 * @start_saved: 取得起点时由可信宿主保存的时基快照
 * @end: 同一时基下的区间终点，允许与起点相等
 * @end_saved: 终点对应的原快照，须与起点快照分别核对
 * @current: 宿主当前时基，校验通过后用其每秒刻度数换算
 * @out: 调用方提供的独立输出，不得与时基重叠。成功时写入整纳秒数，
 *       失败保持原值，即使中间计算已经取得了有效的刻度差。
 *
 * 映射只在调用期间只读借用，内容须稳定。向下取整可避免把等待
 * 时长算长。正差不足一纳秒也会得到 0，判定先后须直接比较时点。
 *
 * Return: 沿用 entelea_instant_delta_ticks() 的返回码和优先级。
 * 换算后的整纳秒数超过 UINT64_MAX 也返回 ENTELEA_E_RANGE。
 */
entelea_result_t
entelea_instant_delta_ns(entelea_instant_t start,
			 const struct entelea_timebase *start_saved,
			 entelea_instant_t end,
			 const struct entelea_timebase *end_saved,
			 const struct entelea_timebase *current, uint64_t *out);

#endif /* ENTELEA_TIME_H */
