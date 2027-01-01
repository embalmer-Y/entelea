/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_APP_MANAGER_H
#define ENTELEA_APP_MANAGER_H

#include <entelea/app_discovery.h>
#include <entelea/broker_runtime.h>

struct entelea_app_manager;
struct entelea_app_config;
struct entelea_broker_context;
struct entelea_broker_progress;

#define ENTELEA_APP_ENTRIES 8
#define ENTELEA_APP_NEEDS 8
#define ENTELEA_APP_PAGE 4
#define ENTELEA_APP_NAME 96

enum entelea_app_state {
	ENTELEA_APP_STOPPED = 1,
	ENTELEA_APP_STARTING,
	ENTELEA_APP_READY,
	ENTELEA_APP_STOPPING,
	ENTELEA_APP_FAILED,
	ENTELEA_APP_UNKNOWN,
};

enum entelea_app_kind {
	ENTELEA_APP_CALL = 1,
	ENTELEA_APP_EVENT,
	ENTELEA_APP_STREAM,
};

/**
 * struct entelea_app_entry - 经可信发布方核验的一项声明
 * @operation: 操作号、接口主版本和输入输出绑定。事件也用稳定编号。
 * @kind: 调用、事件和数据流分开检索。样本不产生新调用。
 * @description: 以零结尾的非空 UTF-8 说明，仅供查找，不授予权限。
 * @tag: 用途标签，零表示未分类，不参与实例、语义或授权匹配。
 * @purpose: 此项绑定的用途。零仅允许原有的只读操作。
 * @input_size: 精确输入字节数。无输入或订阅样本填零。
 * @output_size: 成功结果或样本的精确字节数。无返回值填零。
 * @interval: 两个样本的最少时基刻度数。调用操作填零。
 * @quality: 样本要求的最低质量，百分制。操作填零。
 * @cooperative: 后端能否按本次调用单独取消，不表示可停止整个实例。
 */
struct entelea_app_entry {
	struct entelea_app_operation operation;
	enum entelea_app_kind kind;
	char description[ENTELEA_APP_NAME];
	uint64_t tag, purpose;
	size_t input_size, output_size;
	uint64_t interval;
	uint32_t quality;
	bool cooperative;
};

/**
 * struct entelea_app_need - 一条显式依赖
 * @consumer: 本声明中依赖此能力的操作号，零表示整个实例启动必需。
 * @provider: 必须使用的 App 号，零表示可选任何合格实现。
 * @kind: 要查找的调用、事件或流。相同名称不能代替类型检查。
 * @operation: 对提供方的完整接口及语义要求。
 * @purpose: 允许使用这份输入的目的，不得借同名操作扩大范围。
 * @fallback: 非零引用指向已核准的退化方案，零表示缺失即阻塞。
 */
struct entelea_app_need {
	uint64_t consumer, provider;
	enum entelea_app_kind kind;
	struct entelea_app_operation operation;
	uint64_t purpose, fallback;
};

/**
 * struct entelea_app_manifest - 同一个测试包及其可信装配
 * @package: 经交付方验证的声明、载荷、平台和部署版本。
 * @instance: 预分配的管理代次、稀疏槽号和代际。发布不启动程序。
 * @scope_id: 目录可见范围，仍须逐次检查实际主体。
 * @start: 获准启动此实例的系统操作号。
 * @stop: 获准停止此实例的系统操作号。与单次取消分开。
 * @model: 需核实兼容与用途初始化的模型代际，零表示不使用。
 * @shadow: 影子实例拥有独立槽和预算，不得替代正式实例。
 * @count: entries 中有效项数，最多 ENTELEA_APP_ENTRIES。
 * @entries: 同一包内编号唯一的操作、事件和流定义副本。
 * @need_count: 有效依赖条数，最多 ENTELEA_APP_NEEDS。
 * @needs: 由可信装配核实过的依赖和可选退化条件。
 */
struct entelea_app_manifest {
	struct entelea_delivery_package package;
	struct entelea_app_ref instance;
	uint64_t scope_id, start, stop, model;
	bool shadow;
	size_t count;
	struct entelea_app_entry entries[ENTELEA_APP_ENTRIES];
	size_t need_count;
	struct entelea_app_need needs[ENTELEA_APP_NEEDS];
};

/**
 * struct entelea_app_status - 实例的最近一次核实结果
 * @state: 实例状态，与动作回执相互独立。
 * @until: 健康有效期的开上界。未取得时为全零。
 * @available: 还要同时具备当前资格、时基与启动依赖才能接新工作。
 * @reason: 当前不可用的原因，零表示就绪。
 * @dropped: 此实例普通事件队列满时的累计丢失数，饱和后不回绕。
 */
struct entelea_app_status {
	enum entelea_app_state state;
	entelea_instant_t until;
	bool available;
	entelea_result_t reason;
	uint64_t dropped;
};

/**
 * struct entelea_app_search - 一页检索条件
 * @kind: 只查一种入口，避免把发布事件当成可调用操作。
 * @tag: 可选用途筛选，零表示不限。
 * @cursor: 第一页填零，后续使用同一查询上次返回的下一位置。
 * @revision: 首次查询填零，翻页必须保持目录修订号不变。
 * @limit: 本次最多返回几项，范围为 1 到 ENTELEA_APP_PAGE。
 * @bytes: 本地条目副本的总字节上限，不定义跨进程布局。
 */
struct entelea_app_search {
	enum entelea_app_kind kind;
	uint64_t tag;
	size_t cursor;
	uint64_t revision;
	size_t limit, bytes;
};

/**
 * struct entelea_app_item - 一个可见的实际提供者及其能力
 * @instance: 固定管理代次、槽与代际，派发前还要重新验证。
 * @app_id: 提供方的原始 App 号。
 * @version: 当前软件包版本，独立于接口主版本。
 * @entry: 实际声明和语义绑定，描述文本不用于认定语义。
 * @reason: 当前不可用的原因。零表示能找到合格路径。
 * @providers: 按依赖声明下标返回选中的实例，无关项或缺失项全零。
 * @degraded: 启用了经验证的备选路径，不能解释为原始输入正常。
 */
struct entelea_app_item {
	struct entelea_app_ref instance;
	uint64_t app_id, version;
	struct entelea_app_entry entry;
	entelea_result_t reason;
	struct entelea_app_ref providers[ENTELEA_APP_NEEDS];
	bool degraded;
};

/**
 * struct entelea_app_page - 当前可见的一页副本
 * @revision: 本轮目录修订号。变化后须重新发起第一页。
 * @next: 下次查询位置，零表示已到末尾。
 * @count: items 的有效项数，允许为零。
 * @items: 只含调用者可见的条目。影响查询给出移除后的替代路径。
 */
struct entelea_app_page {
	uint64_t revision;
	size_t next, count;
	struct entelea_app_item items[ENTELEA_APP_PAGE];
};

/**
 * struct entelea_app_change - 假定停用指定实例后的影响查询
 * @instance: 拟变更的实际提供者。此查询本身不改变任何绑定。
 * @search: 受影响条目的类型和分页条件。
 */
struct entelea_app_change {
	struct entelea_app_ref instance;
	struct entelea_app_search search;
};

/**
 * struct entelea_app_sample - 独立获准的后台通道送来的一个样本
 * @instance: 可信私有通道所属的活动实例。
 * @operation: 对应事件或流的完整语义。
 * @subscription: 由后台授权固定的请求引用，不得借用前台父请求。
 * @sequence: 订阅内严格递增的非零序号，重复投递不得产生第二份事件。
 * @at: 采样时点，不可晚于当前时点。
 * @timebase: 采样时的独立时基，换代后旧样本失效。
 * @quality: 实测质量，百分制。低于声明要求的样本不可用。
 * @length: 有效样本字节数，须等于声明长度。
 * @data: 普通样本副本，不承载清理或独立回读证明。
 */
struct entelea_app_sample {
	struct entelea_app_ref instance;
	struct entelea_app_operation operation;
	struct entelea_broker_ref subscription;
	uint64_t sequence;
	entelea_instant_t at;
	struct entelea_timebase timebase;
	uint32_t quality;
	size_t length;
	uint8_t data[ENTELEA_BROKER_PAYLOAD];
};

/**
 * struct entelea_app_call_status - 执行侧事实，不具有结算权
 * @instance: 原目标实例。即使后来换代也不重定向。
 * @attempted: 已经消耗交接机会，不能说明后端已经执行。
 * @uncertain: 交接应答不明，只可按原引用查询。
 * @interrupted: 已关新提交权，不代表已经停止。
 * @acknowledged: 结果消费已确认落账，不代表清理完成。
 * @released: Broker 与执行端均确认可以归还本次占用。
 */
struct entelea_app_call_status {
	struct entelea_app_ref instance;
	bool attempted, uncertain, interrupted, acknowledged, released;
};

/*
 * 以下接口由可信装配串行使用，回调不得重入。输入和输出不得重叠。
 * 查询只写独立副本，失败保持输出。context 仅同步借用，来自宿主当前
 * 通道和 Broker 可见策略，不得由 App 自报。管理操作始终另走 Broker。
 */

/**
 * entelea_app_manager_open() - 接入可信运行时，等待恢复核对
 * @manager: 首次全零、地址固定的独占管理器，关闭完成前保持有效。
 * @config: 回调、存储和不可复用代次。被引用的对象借用到关闭成功。
 *
 * Return: 成功返回 ENTELEA_OK。缺端口 E_UNAVAILABLE，版本不支持
 * E_UNSUPPORTED，旧代次 E_STALE。失败不发布新装配。
 */
entelea_result_t
entelea_app_manager_open(struct entelea_app_manager *manager,
			 const struct entelea_app_config *config);

/**
 * entelea_app_manager_recover() - 按可信账本同步持久进度
 * @manager: 已接入的管理器，首次成功同步前不接受新工作。
 * @progress: 宿主独占取得的持久下界及原执行引用，只借用到返回。
 *
 * Return: ENTELEA_OK 表示核对成功。倒退或矛盾 E_CONFLICT，证据缺失
 * E_UNAVAILABLE。失败保留受限状态与未清理记录，按原进度重试。
 */
entelea_result_t
entelea_app_manager_recover(struct entelea_app_manager *manager,
			    const struct entelea_broker_progress *progress);

/**
 * entelea_app_manager_step() - 逐个复核端点、健康和终止证据
 * @manager: 原管理器。单轮有界，仍须独立推进 Broker。
 *
 * Return: 无故障 ENTELEA_OK，否则首个核验错误。某项故障不阻塞其他
 * 实例清理，不确定的实例保留占用。
 */
entelea_result_t entelea_app_manager_step(struct entelea_app_manager *manager);

/**
 * entelea_app_manager_close() - 关闭新入口并核对剩余借用
 * @manager: 原管理器。退出前须经已授权的管理操作停止实例。
 *
 * Return: 已关或成功 ENTELEA_OK，仍有实例或调用 E_BUSY，继续推进
 * 和对账后可再关。关闭本身不获得主动停用实例的权限。
 */
entelea_result_t entelea_app_manager_close(struct entelea_app_manager *manager);

/**
 * entelea_app_manager_publish() - 发布一份核准声明的完整副本
 * @manager: 已恢复的可信装配。
 * @manifest: 声明和目标代际，借用到返回，不能原地变更现役实例。
 * @context: 发布者的可信上下文，另核对交付资格与部署策略。
 *
 * Return: 成功 ENTELEA_OK。字段错误 E_INVALID，摘要不符 E_INVALID_SIG，
 * 越权 E_PERM，未清理 E_BUSY，旧代际 E_STALE，失败保留原目录。
 */
entelea_result_t
entelea_app_manager_publish(struct entelea_app_manager *manager,
			    const struct entelea_app_manifest *manifest,
			    const struct entelea_broker_context *context);

/**
 * entelea_app_manager_discover() - 返回可见目录的一页
 * @manager: 当前可信装配，调用本身不产生许可。
 * @context: 每页重新核实主体，不能凭游标继承旧权限。
 * @query: 分页和筛选条件，调用期间不变。
 * @out: 成功才交付的整页副本。
 *
 * Return: ENTELEA_OK 可包含零项。单项装不下 E_NOMEM，旧页 E_STALE，
 * 身份失效沿用通道错误。
 */
entelea_result_t
entelea_app_manager_discover(struct entelea_app_manager *manager,
			     const struct entelea_broker_context *context,
			     const struct entelea_app_search *query,
			     struct entelea_app_page *out);

/**
 * entelea_app_manager_impact() - 预测变更造成的中断或替代
 * @manager: 当前可信装配，不改动在途绑定。
 * @context: 当前可见范围，隐藏目标不允许查询影响。
 * @change: 假定移除的实例与分页条件。
 * @out: 受影响的条目及新路径，失败保持原值。
 *
 * Return: 查询成功 ENTELEA_OK，不可见 E_PERM，分页错误同 discover。
 */
entelea_result_t
entelea_app_manager_impact(struct entelea_app_manager *manager,
			   const struct entelea_broker_context *context,
			   const struct entelea_app_change *change,
			   struct entelea_app_page *out);

/**
 * entelea_app_manager_inspect() - 读取实例状态和当前可用性
 * @manager: 当前管理器。
 * @context: 当前目录查询资格。
 * @instance: 非零完整实例引用。
 * @out: 成功交付状态副本，未就绪原因单独保存在其中。
 *
 * Return: 查询成功 ENTELEA_OK，旧实例 E_STALE，越权 E_PERM。
 */
entelea_result_t
entelea_app_manager_inspect(struct entelea_app_manager *manager,
			    const struct entelea_broker_context *context,
			    struct entelea_app_ref instance,
			    struct entelea_app_status *out);

/**
 * entelea_app_manager_query_request() - 查询原主体的执行进度
 * @manager: 原管理器，清理期间仍可查询。
 * @context: 原主体的当前可信通道，调用期间有效。
 * @ref: 原完整执行引用，包含原写入代次。
 * @out: 只交付执行状态，不提供结果字节。
 *
 * Return: 成功 ENTELEA_OK，未知或无权读取 E_PERM。失败不改输出。
 */
entelea_result_t
entelea_app_manager_query_request(struct entelea_app_manager *manager,
				  const struct entelea_broker_context *context,
				  struct entelea_broker_ref ref,
				  struct entelea_app_call_status *out);

/**
 * entelea_app_manager_event() - 校验后台订阅并复制普通输入
 * @manager: 订阅所属管理器。
 * @context: 实际发布端的私有通道。
 * @sample: 只读借用，成功后调用方可立即复用。
 *
 * Return: ENTELEA_OK 表示已入队。重复或过期 E_STALE，错配 E_INVALID，
 * 无权 E_PERM。满载返回 E_BUSY 并计丢失，已处理序号不再接受。
 */
entelea_result_t
entelea_app_manager_event(struct entelea_app_manager *manager,
			  const struct entelea_broker_context *context,
			  const struct entelea_app_sample *sample);

/**
 * entelea_app_manager_next_event() - 领取一份仍获准的普通样本
 * @manager: 订阅所属管理器。
 * @context: 当前消费者的通道及可见范围。
 * @out: 只在成功时复制一项并消费。
 *
 * Return: 成功 ENTELEA_OK，无可交付样本 E_UNAVAILABLE。失效订阅
 * 的积压样本可被清除，不代领其他主体的有效样本。
 */
entelea_result_t
entelea_app_manager_next_event(struct entelea_app_manager *manager,
			       const struct entelea_broker_context *context,
			       struct entelea_app_sample *out);

#endif /* ENTELEA_APP_MANAGER_H */
