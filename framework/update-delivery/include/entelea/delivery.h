/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_DELIVERY_H
#define ENTELEA_DELIVERY_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/time.h>

/* 仅本地交付合同采用此算法编号。暂时只接受完整的 SHA-256 摘要。 */
enum { ENTELEA_DELIVERY_SHA256 = 1 };

/**
 * struct entelea_delivery_digest - 交付服务已核实的摘要引用
 * @algorithm_id: 本地算法标识。不能仅凭长度推断算法。
 * @byte_length: 有效字节数，当前必须为 32，不接受前缀或补零扩展。
 * @bytes: 按原顺序比较的摘要字节。整包、声明和载荷分开核对。
 *
 * 不从请求生成或信任摘要。离线测试由可信装配分别提供授权时与
 * 安装时的证据，比较相等本身不能证明包已经验签。
 */
struct entelea_delivery_digest {
	uint32_t algorithm_id;
	uint32_t byte_length;
	uint8_t bytes[32];
};

/**
 * struct entelea_delivery_package - 当前测试包及其实际部署条件
 * @device_id: 安装设备，必须与签发资格的目标设备一致。
 * @app_id: 提供操作的 App 标识。不同 App 即使同版本也不能互认。
 * @version: 实际软件包版本，独立于操作接口和消息格式版本。
 * @platform_id: 经验证的平台配置，包含宿主接口和执行环境。
 * @permissions_id: 精确权限声明的不可变引用，不向 App 授权。
 * @budget_id: 经核验的资源上限组合引用，不代表已预留额度。
 * @slot: 部署槽编号。它与任务槽、运行实例槽分别编号。
 * @generation: 部署槽代次，复用同一槽前必须换代。
 * @test_only: 必须明确标为离线测试。生产目标不得使用这条路径。
 * @archive: 原始完整包的摘要，绑定本次验证的确切产物。
 * @manifest: 包内声明原始字节的摘要，绑定接口和运行条件。
 * @payload: 实际装载目标的原始载荷摘要，防止只核对声明。
 *
 * 各标识、版本、槽和代次均非零。平台、权限和预算的定义发生变化
 * 时必须换号，不能原地修改引用的内容。
 */
struct entelea_delivery_package {
	uint64_t device_id;
	uint64_t app_id;
	uint64_t version;
	uint64_t platform_id;
	uint64_t permissions_id;
	uint64_t budget_id;
	uint64_t slot;
	uint64_t generation;
	bool test_only;
	struct entelea_delivery_digest archive;
	struct entelea_delivery_digest manifest;
	struct entelea_delivery_digest payload;
};

/**
 * struct entelea_delivery_qualification - 交付服务当前提供的独立资格
 * @package: 获得资格时保存的目标和摘要，不能从待查对象临时回填。
 * @granted: 可信测试装配是否已独立确认该包具备离线运行资格。
 * @revoked: 撤销优先于既有确认。撤销后即使内容一致也不得沿用。
 * @expires: 资格截止时点，等于该刻度时已经失效。
 * @timebase: 记录截止时点时的映射，换起点后旧刻度不可复用。
 */
struct entelea_delivery_qualification {
	struct entelea_delivery_package package;
	bool granted;
	bool revoked;
	entelea_instant_t expires;
	struct entelea_timebase timebase;
};

/**
 * entelea_delivery_check_qualification() - 核对一份测试包绑定
 * @package: 可信装配提供的待查部署记录或先前保存的登记副本。
 * @qualification: 当前交付记录，来源独立于待查对象。
 * @now: 宿主核对连续性后的当前时点。
 * @current: 当前可信时基，缺失传 NULL。
 *
 * 调用期间串行只读借用，不缓存资格，不验签或发布软件包。
 *
 * Return: 匹配返回 ENTELEA_OK。参数或摘要格式非法为 ENTELEA_E_INVALID，
 * 无资格、非测试环境或部署范围不符为 ENTELEA_E_PERM，版本、槽、
 * 代次失配或资格失效为 ENTELEA_E_STALE，摘要内容不符为
 * ENTELEA_E_INVALID_SIG。时基错误沿用 Common。
 */
entelea_result_t
entelea_delivery_check_qualification(
	const struct entelea_delivery_package *package,
	const struct entelea_delivery_qualification *qualification,
	entelea_instant_t now, const struct entelea_timebase *current);

#endif /* ENTELEA_DELIVERY_H */
