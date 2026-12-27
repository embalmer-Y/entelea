/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_HOST_CLOCK_H
#define ENTELEA_HOST_CLOCK_H

#include <entelea/time.h>

/**
 * struct entelea_host_clock - 宿主内部持有的时钟绑定
 * @source: 复制自装配方的读取接口。read 为空表示未绑定。只复制
 *          上下文地址，指向的资源始终由装配方持有。
 * @timebase: 首次采样前按值保存的时基。保留当时的时钟域、频率、
 *            起点代次和有效性，避免后续换代改写旧读数的含义。
 * @sample: 从绑定时的首次采样开始，每次连续性检查通过后更新。
 *          刻度可以为零。保留这个时点用于发现回退，不能替代新读数。
 *
 * 首次使用前用 { 0 } 初始化。宿主串行绑定和解绑，调用方不得
 * 直接修改字段或从读取回调重入同一绑定。
 */
struct entelea_host_clock {
	entelea_clock_t source;
	struct entelea_timebase timebase;
	entelea_instant_t sample;
};

/**
 * entelea_host_clock_bind() - 在宿主启动时取得首个有效时钟样本
 * @binding: 宿主独占的绑定对象，与来源、上下文和时基分开存放。
 * @source: 装配方提供的同步时钟。绑定成功后，上下文须保持有效
 *          直至解绑。无状态来源允许上下文为空。
 * @current: 可信装配提供的当前时基，缺失时传 NULL。装配方须保证
 *           采样期间映射可信，不能与此调用并发修改它。
 *
 * 来源描述和时基仅在本次调用中借用。检查通过才写入绑定对象。
 * 失败时该对象保持原值，宿主不保留新来源的引用。
 *
 * Return: binding 或 source 为空返回 ENTELEA_E_INVALID。已绑定返回
 * ENTELEA_E_STATE。缺少时基或回调返回 ENTELEA_E_UNAVAILABLE。
 * 其余情况先读取一次，再核对时基，沿用 Common 的首个错误码。
 * 成功返回 ENTELEA_OK。
 */
entelea_result_t
entelea_host_clock_bind(struct entelea_host_clock *binding,
			const entelea_clock_t *source,
			const struct entelea_timebase *current);

/**
 * entelea_host_clock_unbind() - 清除宿主保留的时钟引用和样本
 * @binding: 宿主已停止使用的绑定对象，允许尚未绑定或已解绑。
 *
 * 在启动失败回退或正常退出时调用。先停止所有依赖此绑定的工作，
 * 再解除绑定。函数不调用来源，也不释放装配方的上下文。
 *
 * Return: 空指针返回 ENTELEA_E_INVALID，其余情况返回 ENTELEA_OK。
 */
entelea_result_t
entelea_host_clock_unbind(struct entelea_host_clock *binding);

#endif /* ENTELEA_HOST_CLOCK_H */
