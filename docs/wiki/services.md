# 框架服务

## 存储与配置

[存储合同](../../framework/services/storage/contract.md)将包槽、App KV、
小型 meta、审计和信任材料分开。meta 使用双副本和 CRC；试用恢复额外
要求副本一致。KV 追加写并在受保护记录旁保存 CRC 和提交标记；旧记录
仍可读但无法证明完整性。压实前必须确认活动页已有所有待保留记录；
不安全布局返回 `E_STATE` 并保留数据，需要维护恢复。CRC 不是防篡改。

配置通过 [provisioning 合同](../../framework/services/config/contract.md)
装载，维护写入有专用入口。`guard` 代码承载当前模型频度、冷却、风暴
和启动保护的部分实现：UTC 日额 200 次经持久端口按预留步长写入，掉电后
不重置；互斥、墙钟与持久端口须由装配层绑定，未绑定或墙钟未知即拒绝。
板级 SNTP 尚未接线，墙钟未知时云模型调用 fail-closed；宿主诊断面的持久
为进程内存（重启后不保留）。连续异常复位也不等价于一小时窗口，该项仍未实现，
不能把它视作已实现的产品阈值。

## 网络与依赖

[网络合同](../../framework/services/net/contract.md)包括心跳、租约、
幂等缓存、网络/模型/存储/App 依赖状态以及有界队列。依赖恢复有防抖，
失败侧保守；独立 App 依据自己的依赖运行。队列 sink 没有发送回执，
调用 sink 不证明远端收到，当前不保证至少一次送达。

WiFi/HTTPS 诊断的具体观测和失败清理是平台装配；成功解析凭据不等于
连接成功。同步 DNS、连接及 TLS 后端内部仍可能阻塞，当前时间预算
不是端到端硬截止。

## 辅助智能与模型

[辅助智能合同](../../framework/services/assistant/contract.md)提供有界
上下文、触发判定、候选执行门和模型适配。模型只提建议，候选输出仍须
经过能力、资源和 safety 门；任务受理不等于任务完成。仅当传输明确
保证请求未发送时才自动重试，I/O/超时的未知效果不自动重试。
目前这些是可测试机制及诊断，不能推断完整常驻认知产品已经组装。
目标态的 Fast/Slow Loop、Global Workspace、Sensorimotor、分层记忆与
Affect 调制见 [AI Core LLD](../lld/ai-core.md)；不要把现有 16 项
context 窗口解释为完整大脑模型。

## 媒体

媒体接口（原 `framework/services/media/`）已于 2026-11-29 删除。它只有假后端，
从未接入真硬件，按“可选媒体”设计。目标态的外部感知输入由
[Sensorimotor LLD](../lld/sensorimotor.md)另行实现，不复用旧媒体接口；
在它落地之前，仓库内没有任何图像、音频或显示的采集面。

## 经历记忆与模拟情感

[经历合同](../../framework/services/memory/contract.md)目前是有界 RAM
链：写入要同意，保存来源，删除用墓碑与写入序号防止误复活。它不是
可断电恢复的经历库；持久 schema、巩固、介质恢复和满盘策略未完成。
目标态的 Working/Episodic/Semantic/Procedural/World Model 分域见
[存储/记忆 LLD](../lld/storage-memory.md)。

[情感/适应合同](../../framework/services/affect/contract.md)提供有界、
可回放的示例演进与参数版本回滚；不应修改授权或安全规则。实际长期
体验和经历驱动的完整产品装配仍未验收。目标态 Affect 只作为 attention、
Fast/Slow route、验证与 memory consolidation 的有限调制，见
[Affect/Drive LLD](../lld/affect.md)。
