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

网络服务（原 `framework/services/net/`：心跳、租约、幂等缓存、依赖状态、
有界队列）已于 2026-11-29 删除。目标架构里这些职责属于 Communication
（Zenoh、状态、任务、回执、重连），从零实现、不复用旧代码。在它落地之前，
仓库内没有设备间通信、依赖状态或发送队列。

## 辅助智能与模型

辅助智能服务（原 `framework/services/assistant/`：有界上下文、触发判定、
候选执行门、模型策略层）已于 2026-11-29 删除。目标架构里这些职责属于
AI Core，从零实现。新实现必须保持的不变量：模型只提建议，模型输出不能
构造身份或能力；动作必须经过能力、资源和 safety 门；任务受理不等于任务完成；
只有传输明确保证请求未发送时才自动重试，I/O/超时的未知效果不自动重试。
在 AI Core 落地之前，仓库内没有任何认知或模型调用面。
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
