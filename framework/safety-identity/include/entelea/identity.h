/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_IDENTITY_H
#define ENTELEA_IDENTITY_H

#include <stdbool.h>
#include <stdint.h>

#include <entelea/time.h>

/**
 * struct entelea_principal - 宿主核实的一次本地通道绑定
 * @device_id: 产生绑定的设备。在不同设备上相同的主体号不能互认。
 * @subject_id: 安全服务分配的主体号。网络地址、角色名不能代替它。
 * @instance_id: 调用者在本机的实例号，不能填被查询的 App 实例号。
 * @generation: 本次调用者实例的代际。同号实例重启后旧通道失效。
 * @credential_revision: 建立通道时核实的凭据版本。换证后重新绑定。
 * @security_revision: 本机安全配置版本。配置改变后不继承旧判断。
 * @revocation_epoch: 该主体的撤销代次。恢复服务也不能复活旧通道。
 * @scope_id: 本次绑定的范围引用。只能精确匹配，不能当作权限位图。
 *
 * 各字段均非零，由各自的登记域分配。只有同一域的同一字段才可
 * 比较。这里的版本和代次只做相等检查，分配方不得回绕复用。
 */
struct entelea_principal {
	uint64_t device_id;
	uint64_t subject_id;
	uint64_t instance_id;
	uint64_t generation;
	uint64_t credential_revision;
	uint64_t security_revision;
	uint64_t revocation_epoch;
	uint64_t scope_id;
};

/**
 * struct entelea_identity_channel - 可信宿主在认证时保留的私有通道
 * @authenticated: 建立通道时的认证快照。不能用当前登记反填旧快照。
 * @expires: 凭据有效期的右开边界，含时钟域。全零不表示永久有效。
 * @timebase: 签发上述期限时的可信映射，按值保留起点和频率。
 *
 * 宿主持有且绑定期间不可变。所有旧引用退出前禁止复用对象地址。
 * 消息解码器和 App 均不能创建或选择这个对象。
 */
struct entelea_identity_channel {
	struct entelea_principal authenticated;
	entelea_instant_t expires;
	struct entelea_timebase timebase;
};

/**
 * struct entelea_identity_binding - 安全服务独立提供的当前登记
 * @channel: 宿主实际绑定的通道对象，解绑后为 NULL。
 * @principal: 本次核对时的主体、当前版本和范围，独立于通道快照。
 * @revoked: 已撤销时立即拒绝，即使期限未到且版本尚未变化。
 */
struct entelea_identity_binding {
	const struct entelea_identity_channel *channel;
	struct entelea_principal principal;
	bool revoked;
};

/**
 * entelea_identity_resolve() - 核对通道来源并取得当前调用主体
 * @channel: 宿主从实际连接取得的私有上下文，不能来自请求正文。
 * @binding: 同一设备的可信登记。只有对象与字段同时匹配才可使用。
 * @now: 宿主已检查连续性的本次时点。到期刻度本身已经无效。
 * @current: 可信的当前时基，缺失时传 NULL。
 * @out: 独立可写存储，成功收到主体副本，失败保持原值。
 *
 * 宿主串行借用各输入直至返回。取得的副本只说明本次核对结果，
 * 不能作为调用许可或下一次查询的凭据。
 *
 * Return: 成功为 ENTELEA_OK。参数或字段非法为 ENTELEA_E_INVALID，
 * 冒用或范围不符为 ENTELEA_E_PERM，解绑、换代、撤销或到期为
 * ENTELEA_E_STALE。时基错误沿用 Common。
 */
entelea_result_t
entelea_identity_resolve(const struct entelea_identity_channel *channel,
			 const struct entelea_identity_binding *binding,
			 entelea_instant_t now,
			 const struct entelea_timebase *current,
			 struct entelea_principal *out);

#endif /* ENTELEA_IDENTITY_H */
