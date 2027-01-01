/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_SECURITY_H
#define ENTELEA_SECURITY_H

#include <entelea/guard.h>

struct entelea_security;
struct entelea_security_config;

enum {
	ENTELEA_SUBJECT_DEVICE = 1,
	ENTELEA_SUBJECT_SERVICE,
	ENTELEA_SUBJECT_INDIVIDUAL,
	ENTELEA_SUBJECT_APP,
	ENTELEA_SUBJECT_PEER,
	ENTELEA_SUBJECT_OWNER,
	ENTELEA_SUBJECT_BUILDER,
	ENTELEA_SUBJECT_WORKCELL,
};

enum {
	ENTELEA_SIGN_DEVICE = 1,
	ENTELEA_SIGN_TRANSPORT,
	ENTELEA_SIGN_ARTIFACT,
	ENTELEA_SIGN_APPROVAL,
	ENTELEA_SIGN_PERMIT,
	ENTELEA_SIGN_COMMAND,
	ENTELEA_SIGN_DOMAINS
};

/**
 * struct entelea_security_snapshot - 受保护域内同一次安装的公开元数据
 * @device: 本地登记的唯一设备号，安装和恢复均不得跨设备移植。
 * @root: 独立验证启动链和配置的根引用，禁止从候选内容建立信任。
 * @root_revision: 根版本。换根必须严格递增，由旧根和独立治理方核准。
 * @revision: 安全版本。每次有效更改均增加，使已有绑定过期。
 * @credential: 本机接受的最低凭据版本，换证不能降低该值。
 * @revocation: 撤销代次。本阶段对整台设备保守失效。
 * @profile: 本机实验或生产环境的登记号。
 * @epoch: 上述配置的代次。换环境必须换代。
 * @experiment: 独立治理方标明的实验配置，不能由 App 选择。
 * @keys: 按签名域分开的受保护密钥号。零号位置禁用，私钥不进入宿主。
 */
struct entelea_security_snapshot {
	uint64_t device, root, root_revision, revision;
	uint64_t credential, revocation, profile, epoch;
	bool experiment;
	uint64_t keys[ENTELEA_SIGN_DOMAINS];
};

/**
 * struct entelea_security_change - 由独立治理路径交付的候选
 * @next: 通过核验后才可安装的完整快照，包含受保护域新生成的密钥引用。
 * @approval: 绑定当前设备、旧版本、具体变更及用途的独立批准号。
 */
struct entelea_security_change {
	struct entelea_security_snapshot next;
	uint64_t approval;
};

/**
 * struct entelea_subject_proof - 认证端记录的用途和通道证明
 * @kind: 上述主体种类之一，不能将应用登记成服务。
 * @credential: 认证提供方索引，绑定原连接及其凭据和有效区间。
 */
struct entelea_subject_proof {
	uint32_t kind;
	uint64_t credential;
};

/**
 * struct entelea_security_content - 签署或验证的一份不可拆换内容
 * @action: 由 Broker 授予的原调度引用。
 * @domain: 指定签名用途。连续遥测仅允许 TRANSPORT。
 * @key: 当前用途专属密钥引用，跨域不可复用。
 * @revision: 签发时安全版本，恢复旧镜像不得降低验证门槛。
 * @target: 实际获准接收方或设备组，不能只填下一跳。
 * @approval: 本次操作的审批依据，独立于提交者的自述。
 * @sequence: 单次操作为 1，持续操作绑定实际逐项许可号。
 * @length: 已固定的规范内容字节数，非零且不超过载荷容量。
 * @digest: 提供方对规范内容计算的完整 SHA-256，签署前重新计算。
 * @bytes: 实际消息或度量副本。只读取 length 个字节。
 */
struct entelea_security_content {
	struct entelea_broker_ref action;
	uint32_t domain;
	uint64_t key, revision, target, approval, sequence;
	size_t length;
	uint8_t digest[32], bytes[ENTELEA_BROKER_PAYLOAD];
};

/**
 * struct entelea_security_envelope - 可信接收方核验的签名副本
 * @content: 必须对同一份内容和元数据验签。
 * @signature: 本机提供方约定的固定 64 字节签名，不能包含任何私钥。
 */
struct entelea_security_envelope {
	struct entelea_security_content content;
	uint8_t signature[64];
};

/*
 * 下列接口由可信宿主串行调用，不得重入。所有指针均为必需。
 * 输入借用至返回，输出由调用方独占且与输入分离，失败保留输出。
 * 配置端口和受保护存储借用至关闭，通道借用至解绑或服务关闭。
 * 实现对象由本模块的可信装配按固定地址提供，首次使用前清零。
 */

/**
 * entelea_security_open() - 核实本机信任链并独占受保护记录
 * @service: 待装配的服务。
 * @config: 本机受保护存储、时钟、认证和密钥提供方。
 *
 * Return: 成功后才接受绑定。缺少端口或根校验失败不开放服务。
 */
entelea_result_t
entelea_security_open(struct entelea_security *service,
		      const struct entelea_security_config *config);

/**
 * entelea_security_recover() - 用独立核实的现状解除恢复封锁
 * @service: 已装配或写入结果不明的服务。
 * @snapshot: 治理方确认的完整版本，须与受保护端现状一致。
 *
 * Return: 核对通过才恢复，旧引用和未决交付不会重新生效。
 */
entelea_result_t
entelea_security_recover(struct entelea_security *service,
			 const struct entelea_security_snapshot *snapshot);

/**
 * entelea_security_close() - 关闭普通入口并归还登记
 * @service: 首次使用前已清零的服务。
 *
 * Return: 有未决记录返回 E_BUSY，只保留对账。重复关闭成功。
 */
entelea_result_t entelea_security_close(struct entelea_security *service);

/**
 * entelea_security_update() - 经原可信根安装获准的更改
 * @service: 当前服务。
 * @change: 独立批准的完整候选。
 *
 * Return: 验证失败保留原配置，安装不明时保持封锁直至恢复。
 */
entelea_result_t
entelea_security_update(struct entelea_security *service,
			const struct entelea_security_change *change);

/**
 * entelea_security_revoke() - 先关权再提交撤销
 * @service: 当前服务。
 * @revocation: 增加撤销代次的获准决定。
 *
 * Return: 同号、同操作和同一快照的重放成功。用更新批准号撤权返回
 * E_CONFLICT。撤权安装失败后继续封锁旧权利。
 */
entelea_result_t
entelea_security_revoke(struct entelea_security *service,
			const struct entelea_security_change *revocation);

/**
 * entelea_security_bind() - 登记经认证的原连接
 * @service: 当前服务。
 * @channel: 宿主保存的原通道，不得复制或在绑定中改写。
 * @proof: 可信认证记录及主体种类。
 * @out: 用于以后核实该连接的非零本地代次。
 *
 * Return: 成功占用一项登记。认证错误、重复绑定和容量不足不占新项。
 */
entelea_result_t
entelea_security_bind(struct entelea_security *service,
		      const struct entelea_identity_channel *channel,
		      const struct entelea_subject_proof *proof,
		      uint64_t *out);

/**
 * entelea_security_resolve() - 重新验证登记与连接
 * @service: 当前服务。
 * @channel: 本次请求实际使用的原通道。
 * @ref: bind 返回的代次。
 * @out: 仅供本次同步调用使用的登记副本，不得缓存判权。
 *
 * Return: 认证返回后主体、时基和期限仍有效才成功，旧引用返回 E_STALE。
 */
entelea_result_t
entelea_security_resolve(struct entelea_security *service,
			 const struct entelea_identity_channel *channel,
			 uint64_t ref,
			 struct entelea_identity_binding *out);

/**
 * entelea_security_unbind() - 作废本次连接登记
 * @service: 当前服务。
 * @ref: 待归还的登记代次。
 *
 * Return: 成功后通道可释放，旧代次不能解绑替代者。
 */
entelea_result_t entelea_security_unbind(struct entelea_security *service,
					uint64_t ref);

/**
 * entelea_security_verify() - 核实规定签名域的完整内容
 * @service: 当前服务。
 * @envelope: 接收端固定的签名与原始内容。
 * @out: 已验签内容副本，不能代替执行许可或新鲜度证明。
 *
 * Return: 内容、版本、域、密钥及签名均通过才成功。
 */
entelea_result_t
entelea_security_verify(struct entelea_security *service,
			const struct entelea_security_envelope *envelope,
			struct entelea_security_content *out);

/**
 * entelea_security_sign() - 按本次许可签署一份内容
 * @service: 当前服务。
 * @job: 真实平台派发或逐项提交任务，仅借用到返回。
 * @content: 策略端可独立重建的消息内容。
 * @out: 交给可信出口的一次性记录引用。
 *
 * Return: 只表示已签入受保护记录。签署已开始时不得自动重签。
 */
entelea_result_t
entelea_security_sign(struct entelea_security *service,
		      const struct entelea_broker_job *job,
		      const struct entelea_security_content *content,
		      struct entelea_guard_ref *out);

/**
 * entelea_security_attest() - 签署设备与运行度量
 * @service: 当前服务。
 * @job: 已核准的证明任务。
 * @challenge: 接收方非零挑战号，与目标及本机度量一并签署。
 * @out: 受保护记录引用，不向 App 公开签名能力。
 *
 * Return: 取得可信度量且签署成功才写引用。调用方还须核实挑战。
 */
entelea_result_t entelea_security_attest(struct entelea_security *service,
					const struct entelea_broker_job *job,
					uint64_t challenge,
					struct entelea_guard_ref *out);

/**
 * entelea_security_release() - 最后复核并交给核准出口
 * @service: 当前服务。
 * @ref: 签署时返回的原引用。
 *
 * Return: 成功表示出口已接手。应答丢失时冻结原记录，禁止重发。
 */
entelea_result_t entelea_security_release(struct entelea_security *service,
					 struct entelea_guard_ref ref);

/**
 * entelea_security_reconcile() - 核实最终交付与清理依据
 * @service: 当前或正在关闭的服务。
 * @ref: 原签署记录。
 * @evidence: 接收及清理事实，须由独立端口确认来源。
 *
 * Return: 证据完整才允许复用槽。冲突或缺失时保持占用。
 */
entelea_result_t
entelea_security_reconcile(struct entelea_security *service,
			   struct entelea_guard_ref ref,
			   const struct entelea_guard_evidence *evidence);

#endif /* ENTELEA_SECURITY_H */
