/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_APP_DISCOVERY_H
#define ENTELEA_APP_DISCOVERY_H

#include <entelea/delivery.h>
#include <entelea/identity.h>

/**
 * struct entelea_app_ref - 本机一个具体的运行实例
 * @manager_generation: App Manager 本次启动的代次，重启后旧引用失效。
 * @slot: 在该管理代次内分配的实例槽，和包的部署槽相互独立。
 * @generation: 复用实例槽前必须更换的代际。即使包版本没变也要换。
 *
 * 三项均非零，分配时不得回绕。仅首次查找允许用全零表示尚未选定。
 */
struct entelea_app_ref {
	uint64_t manager_generation;
	uint64_t slot;
	uint64_t generation;
};

/**
 * struct entelea_app_operation - 一项已解码操作的精确匹配条件
 * @operation_id: App 内稳定的非零操作号，不用操作名称做关联。
 * @interface_version: 非零接口版本。包升级时接口版本可以不变。
 * @input_binding: 已验证输入定义的非零引用。触觉窗口的对象、通道、
 *                 顺序、单位、形状和采样时基都属于该定义。
 * @output_binding: 已验证输出定义的非零引用。两个同为 score 的数值
 *                  可以分别表示信号质量和滑动迹象，不能互换。
 * @read_only: 明确限定只读。查询方声明只读不能覆盖实际操作的影响。
 *
 * 引用来自本机同一套不可变定义。含义变化须重新验证、分配新引用。
 * 本接口只匹配这些定义，不解析声明文本或运行转换器。
 */
struct entelea_app_operation {
	uint64_t operation_id;
	uint32_t interface_version;
	uint64_t input_binding;
	uint64_t output_binding;
	bool read_only;
};

/**
 * struct entelea_app_binding - 同一提供者、操作和实例的完整绑定
 * @package: 提供者、包版本、声明和部署条件，交付服务负责核对。
 * @instance: 操作实际所属的运行实例，不是发起查询的调用者。
 * @operation: 与本包声明和该实例对应的操作及输入输出语义。
 * @scope_id: 允许匹配的非零范围引用，必须与当前调用者的范围相同。
 *
 * 登记依据来自可信宿主独立验证的声明与语义绑定。运行端另给一份
 * 当前实际绑定。不能用请求的期望值代替其中任何一份。
 */
struct entelea_app_binding {
	struct entelea_delivery_package package;
	struct entelea_app_ref instance;
	struct entelea_app_operation operation;
	uint64_t scope_id;
};

/**
 * struct entelea_app_registry - 本轮只登记一个实例的一项只读操作
 * @registered: 首次以 { 0 } 初始化，成功登记后置真。
 * @entry: 成功时保存的值副本。不会借用登记者的缓冲区或缓存健康。
 *
 * 由可信宿主独占管理。不能清空后复用旧引用。更换实例须在新代际
 * 重新登记，旧调用不能重新指向新实例。
 */
struct entelea_app_registry {
	bool registered;
	struct entelea_app_binding entry;
};

/**
 * struct entelea_app_runtime - 宿主本次取得的运行证据
 * @active: 实际端点、当前装载包和该端点发布的操作。
 * @ready: 端点绑定、握手及就绪检查均通过时才为真。
 * @healthy_until: 最近一次健康检查的有效期上界，等于该时点即失效。
 * @timebase: 保存健康期限时的可信时基，不沿用凭据或包的时基。
 */
struct entelea_app_runtime {
	struct entelea_app_binding active;
	bool ready;
	entelea_instant_t healthy_until;
	struct entelea_timebase timebase;
};

/**
 * struct entelea_app_context - 由可信宿主在一次串行操作内提供
 * @runtime: 当前运行证据，每次重新取得，禁止用旧登记代替。
 * @qualification: 交付服务当前的离线资格，独立于运行端和登记依据。
 * @now: 宿主已核对连续性的时点，各项期限共享同一观察时刻。
 * @current: 该时点的可信映射，缺失传 NULL。时钟读取失败时宿主须
 *           直接返回读取错误，不能把上次的时点送来继续查找。
 */
struct entelea_app_context {
	const struct entelea_app_runtime *runtime;
	const struct entelea_delivery_qualification *qualification;
	entelea_instant_t now;
	const struct entelea_timebase *current;
};

/**
 * struct entelea_app_query - 本机需要匹配的目标，不包含可信主体
 * @target_kind: 声明的执行入口，只接受 Broker 定义的 APP_OPERATION。
 * @app_id: 指定提供者的非零标识，不能静默改选另一个 App。
 * @instance: 首次发现用全零，复核已选目标须提供原来的完整引用。
 * @operation: 消费者要求的接口及语义，不能从候选输出反推要求。
 * @identity_supplied: 输入中出现自报身份时置真。即使与真实身份相同
 *                     也拒绝。此项仅用于拒绝，不能提供认证证据。
 */
struct entelea_app_query {
	uint32_t target_kind;
	uint64_t app_id;
	struct entelea_app_ref instance;
	struct entelea_app_operation operation;
	bool identity_supplied;
};

/**
 * struct entelea_app_match - 仅供可信宿主内部继续核对的本次结果
 * @caller: 由实际私有通道解析出的调用者，不得用目标实例代填。
 * @target: 已核对的目标副本。后续使用须重新检查有效性与授权。
 */
struct entelea_app_match {
	struct entelea_principal caller;
	struct entelea_app_binding target;
};

/**
 * entelea_app_register() - 按独立验证依据登记一个离线只读实例
 * @registry: 独立的登记存储，首次使用前清零。同一绑定重复登记幂等。
 * @verified: 可信宿主确认的绑定，含已核实的声明和语义，按值保存。
 * @context: 当前运行、交付和时钟证据，仅在本次调用内只读借用。
 *
 * 串行操作，全部核对通过才写入，失败保持原登记。
 *
 * Return: 成功为 ENTELEA_OK，同一引用换绑为 ENTELEA_E_CONFLICT，
 * 引用失效为 ENTELEA_E_STALE，健康不可用为 ENTELEA_E_UNAVAILABLE。
 * 参数或语义非法为 ENTELEA_E_INVALID，操作或版本不符为
 * ENTELEA_E_UNSUPPORTED，范围或读写性质不符为 ENTELEA_E_PERM。
 * 其余沿用交付和 Common 错误。
 */
entelea_result_t
entelea_app_register(struct entelea_app_registry *registry,
		     const struct entelea_app_binding *verified,
		     const struct entelea_app_context *context);

/**
 * entelea_app_resolve() - 从宿主私有通道查找匹配的只读实例
 * @registry: 先前登记的绑定，不能充当当前资格或健康证明。
 * @query: 调用方要求的目标与语义，不从中读取认证信息。
 * @channel: 宿主实际收到查询的私有通道。
 * @binding: 安全服务当前的调用者登记，不能由通道快照回填。
 * @context: 本次取得的运行、交付和时钟证据。
 * @out: 独立可写存储。成功取得值副本，失败保持原值。
 *
 * 输入由宿主串行只读借用至返回。不得把结果当作目录公开给调用方。
 * 此处不分配预算、不创建回执、不产生调度许可。
 *
 * Return: 成功为 ENTELEA_OK。入口错误为 ENTELEA_E_INVALID，自报身份
 * 或跨设备为 ENTELEA_E_PERM，无登记为 ENTELEA_E_UNAVAILABLE，未知
 * 目标为 ENTELEA_E_UNSUPPORTED。其余沿用身份及登记核对错误。
 */
entelea_result_t
entelea_app_resolve(const struct entelea_app_registry *registry,
		    const struct entelea_app_query *query,
		    const struct entelea_identity_channel *channel,
		    const struct entelea_identity_binding *binding,
		    const struct entelea_app_context *context,
		    struct entelea_app_match *out);

#endif /* ENTELEA_APP_DISCOVERY_H */
