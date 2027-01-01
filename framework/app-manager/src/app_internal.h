/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_APP_INTERNAL_H
#define ENTELEA_APP_INTERNAL_H

#include <entelea/app_manager.h>
#include <entelea/broker.h>
#include <string.h>

#define APP_INSTANCES 8
#define APP_EVENTS 8
#define APP_CALLS ENTELEA_BROKER_CAPACITY
#define APP_PORT_VERSION 1

/* 由部署策略和交付端针对完整声明出具，绝不能从请求中反填。
 * protection 和 maintenance 分别表示当前保护期与独立维护许可。
 * visible 只控制本主体能看到什么，不授予调用资格。
 */
struct app_facts {
	struct entelea_delivery_qualification qualification;
	bool visible;		/* 本主体可检索当前部署。 */
	bool publisher;		/* 独立的发布资格，不能由查询权限推出。 */
	bool protection;	/* 可信策略认定当前设备、时段需要保护。 */
	bool maintenance;	/* 本次维护授权覆盖受影响的实例与依赖。 */
	bool compatible;	/* 目标平台、宿主接口和模型兼容集均满足。 */
};

/* 每次查询必须返回实际端点及装载版本的证据。终止和清理分别确认。
 * terminated 包括整个隔离域，cleaned 还要求宿主侧工作已结束。
 */
struct app_health {
	struct entelea_app_ref instance;
	struct entelea_delivery_package package;
	entelea_instant_t until;
	struct entelea_timebase timebase;
	bool isolated;		/* 平台已确认原隔离域仍然有效。 */
	bool bound;		/* 查询到的端点确属目标代际。 */
	bool handshake;		/* 版本和必要入口已在私有通道核对。 */
	bool healthy;		/* 本次健康检查通过，仍须核对 until。 */
	bool initialized;	/* 模型已通过本用途初始化，只有加载并不够。 */
	bool failed;		/* 启动失败或异常退出，不能推断已经清理。 */
	bool terminated;
	bool cleaned;
};

enum app_dispatch {
	APP_RT_NOT_SENT = 1,
	APP_RT_QUEUED,
	APP_RT_DISPATCH_UNKNOWN,
};

/* 运行时给出的实际结果描述。独立的 verify 端口仍须核验事件来源。
 * output 为结果实际语义号，valid 表示对象、单位、类型、时窗均通过。
 */
struct app_report {
	struct entelea_broker_evidence evidence;
	struct entelea_app_ref instance;
	uint64_t output;
	bool valid;
};

/* 按真实命令、引用和用途解析。平台对每项访问独立出具范围和代价。
 * 不把工作区读写扩展成执行权，敏感目标即使位于工作区内也禁止。
 */
enum app_access {
	APP_READ = 1, APP_WRITE = 2, APP_EXECUTE = 4,
	APP_MODEL = 8, APP_UPLOAD = 16,
};
struct app_access_check {
	unsigned int required, granted;
	bool workspace, sensitive, isolated, export_allowed;
	bool input_valid;	/* 按实际声明检查类型、长度、对象及窗口。 */
	bool reference_valid;	/* 有权读取该产物，且独立来源核验通过。 */
	bool waiting;		/* 直接父项是否占用执行位置同步等待本项。 */
	bool shadow;		/* 影子预算与正式实例不能互相借用。 */
	uint64_t parent, artifact;
	/* 宿主按参数解析产物引用，再查独立登记的所有者、用途和期限。 */
	uint64_t artifact_parent, artifact_purpose;
	/* 交付方核实的产物来源，必须能关联原链已成功结算的合成请求。 */
	struct entelea_broker_ref producer;
	struct entelea_app_ref artifact_instance;
	entelea_instant_t artifact_until;
	struct entelea_timebase artifact_base;
	struct entelea_principal executor;
};

/*
 * 由可信宿主按值绑定。context 及其引用由装配方持有到排空关闭。
 * 所有回调同步、非阻塞、不得重入。除 query_request 的 PENDING 外，
 * 仅返回 OK 或明确错误。故障不构成未交付或已停止证明。
 */
struct app_runtime_ports {
	uint32_t version;
	bool cooperative;
	/* 独立时钟服务和摘要绑定、策略、隔离及实际工作区的核验来源。 */
	entelea_result_t (*sample)(void *context, entelea_instant_t *now,
				    struct entelea_timebase *current);
	/* 核验完整声明与已确认摘要的对应关系。健康轮询没有查询者，
	 * caller 可为 NULL，此时不授予主体权限。其他查询逐次重新过滤。 */
	entelea_result_t (*attest)(void *context,
				    const struct entelea_app_manifest *manifest,
				    const struct entelea_principal *caller,
				    struct app_facts *out);
	/* 返回独立解析出的执行主体、工作区、持有关系和产物登记。 */
	entelea_result_t (*access)(void *context,
				    const struct entelea_broker_proposal *proposal,
				    struct app_access_check *out);
	/* prepare 不执行，失败自行归还。交接前重新核对修订和期限。
	 * 成功接手后只能使用自己的输入副本或按原引用保留的资源。
	 */
	entelea_result_t (*prepare)(void *context,
				     const struct entelea_broker_job *job);
	/* 启动前平台须已落实隔离。成功只表明收到启动请求。 */
	entelea_result_t (*start)(void *context,
				   const struct entelea_broker_job *job,
				   enum app_dispatch *out);
	/* 交接前与撤权串行核对。即使应答丢失也不会再次调用。 */
	entelea_result_t (*submit)(void *context,
				    const struct entelea_broker_job *job,
				    enum app_dispatch *out);
	/* 仅获准的管理动作到达此处，清理状态通过 query 另查。 */
	entelea_result_t (*stop)(void *context,
				  const struct entelea_broker_job *job,
				  enum app_dispatch *out);
	/* 取消只指一个请求。失败可按同一引用重试，不得降级为停实例。 */
	entelea_result_t (*cancel)(void *context,
				    const struct entelea_broker_ref *ref);
	/* 逐代查询整个隔离域，不能把单个进程退出当作全部终止。 */
	entelea_result_t (*query)(void *context, struct entelea_app_ref instance,
				   struct app_health *out);
	/* 成功只交出下一份事实，源端保留副本直至 sync 证明落账。 */
	entelea_result_t (*query_request)(void *context,
					  const struct entelea_broker_job *job,
					  struct app_report *out);
	/* 消费确认与最终清理均须幂等。仅在原执行证据持久化后释放。 */
	entelea_result_t (*ack_request)(void *context,
					 const struct entelea_broker_ref *ref);
	entelea_result_t (*release)(void *context,
				     const struct entelea_broker_ref *ref);
	/* 核对原执行记录和残留工作。没有可信清单就不能开放新一代。 */
	entelea_result_t (*sync)(void *context,
				  const struct entelea_broker_progress *progress);
};

struct app_instance {
	struct entelea_app_manifest manifest;
	struct entelea_app_status status;
	struct entelea_timebase health_base;
	bool spent;
	/* 已看到终止但没有清理证明时，不允许迟到健康包重新打开入口。 */
	bool terminated;
};

enum app_action { APP_INVOKE, APP_START, APP_STOP, APP_PLATFORM };

/* 记录只含值，不能将 Broker 的栈地址或旧代次的私有句柄存入恢复数据。 */
struct app_call {
	struct entelea_broker_ref ref;
	struct entelea_broker_proposal proposal;
	struct entelea_principal owner, executor;
	struct entelea_app_call_status status;
	struct entelea_app_item path;
	struct entelea_timebase timebase;
	enum entelea_reservation_outcome outcome;
	enum app_action action;
	uint64_t revision;	/* 受理时固定的授权及映射修订号。 */
	uint64_t sequence;	/* 已经同步的持久证据序号。 */
	uint64_t last_sample;	/* 普通样本已处理序号，与证据序号独立。 */
	uint64_t sample_ticks;	/* 上一条合格样本在原时基内的采样刻度。 */
	/* 异步引用只在首次交接时由后端取得，释放前保留原授权和输入。 */
	uint8_t command[32];
	bool prepared;		/* 预留后端资源成功，最终须调用 release。 */
	bool waiting;		/* 与原调用绑定的同步等待方式。 */
	bool done;		/* 原结果已落账，开始确认消费，关闭新委托。 */
	bool cooperates;	/* 此操作支持单次取消。 */
	bool not_sent;		/* 后端报告未交付，仍待独立证明。 */
	/* 结果先暂存，只有原序号经账本确认且调用未被关权才能消费产物。 */
	uint64_t result_sequence;
	entelea_result_t result;
	size_t length;
	uint8_t data[ENTELEA_BROKER_PAYLOAD];
};

/* 调用方保留独立执行记录。离线重启复用此值存储，不假定内存耐掉电。 */
struct app_store {
	uint64_t generation, revision;
	struct app_instance instances[APP_INSTANCES];
	struct app_call calls[APP_CALLS];
	struct entelea_app_sample events[APP_EVENTS];
	size_t queued;
	struct entelea_broker_progress committed;
};

/* upstream 提供独立身份策略、证明核验和平台端口，绝不能指回自身。 */
struct entelea_app_config {
	uint64_t generation;
	size_t slots;
	struct app_store *store;
	struct entelea_broker_runtime upstream;
	struct app_runtime_ports ports;
};

/* 宿主先收一份意图副本，退出 App 回调以后再向 Broker 排队。 */
struct app_intent {
	struct entelea_broker_ref parent;
	struct entelea_broker_proposal proposal;
	struct entelea_principal owner;
};

struct entelea_app_manager {
	struct app_intent intents[APP_CALLS];
	struct entelea_app_config config;
	struct entelea_broker_runtime adapter;
	/* 旧格式观察员借用到下一次解析，调用者不得保存这些地址。 */
	struct entelea_app_context current;
	struct entelea_app_registry registry;
	struct entelea_app_runtime actual;
	struct app_facts facts;
	struct entelea_timebase clock;
	entelea_instant_t now;
	bool active, restricted, closing;
};

/* 状态及目录读取均由装配方串行化，以下指针只在本次调用有效。 */
entelea_result_t app_status(entelea_result_t rc);
entelea_result_t app_sample_clock(struct entelea_app_manager *manager);
bool app_same_ref(struct entelea_app_ref left, struct entelea_app_ref right);
bool app_same_owner(const struct entelea_principal *left,
		    const struct entelea_principal *right);
bool app_same_operation(const struct entelea_app_operation *left,
			const struct entelea_app_operation *right);
struct app_instance *app_find(struct app_store *store,
			      struct entelea_app_ref instance);
struct app_call *app_request(struct app_store *store, uint64_t request_id);
entelea_result_t app_check_access(struct entelea_app_manager *manager,
				  struct app_call *call, bool first);
struct app_call *app_lookup(struct app_store *store,
			     struct entelea_broker_ref ref);
entelea_result_t app_caller(struct entelea_app_manager *manager,
			    const struct entelea_broker_context *context,
			    struct entelea_principal *out);
entelea_result_t app_attest(struct entelea_app_manager *manager,
			    const struct entelea_app_manifest *manifest,
			    const struct entelea_principal *caller,
			    struct app_facts *out);
entelea_result_t app_path(struct entelea_app_manager *manager,
			  const struct entelea_principal *caller,
			  struct app_instance *instance, uint64_t operation,
			  bool starting, struct entelea_app_item *out);
const struct entelea_app_entry *
app_definition(const struct app_instance *instance, uint64_t operation);
/* 只有可信私有通道适配器使用。取回副本后由宿主再次按当前通道入队。 */
entelea_result_t app_stage_child(struct entelea_app_manager *manager,
				 const struct entelea_broker_context *context,
				 struct entelea_broker_ref parent,
				 const struct entelea_broker_proposal *proposal);
entelea_result_t app_take_child(struct entelea_app_manager *manager,
				const struct entelea_broker_context *context,
				uint64_t request_id,
				struct entelea_broker_proposal *out);
bool app_subscription_current(struct entelea_app_manager *manager,
			      const struct app_call *call);
/* 停止、换包和引入候选提供方前都要核对受保护依赖的维护范围。 */
entelea_result_t app_maintenance(struct entelea_app_manager *manager,
				 const struct entelea_app_manifest *candidate,
				 const struct entelea_principal *caller);
void app_install(struct entelea_app_manager *manager);
entelea_result_t app_check_call(struct entelea_app_manager *manager,
				struct app_call *call, bool first);
entelea_result_t app_invoke(void *context, uint32_t operation,
			     const struct entelea_broker_job *job,
			     struct entelea_broker_evidence *out);

#endif /* ENTELEA_APP_INTERNAL_H */
