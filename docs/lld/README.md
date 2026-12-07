# Entelea 模块低层设计索引

每个模块由一份 LLD 定义详细接口和开发进度；总边界、平台矩阵与实施顺序
只以 [系统 HLD](../hld.md) 为准。

| LLD | 模块 | 当前首批目标 |
| --- | --- | --- |
| [AI Core](ai-core.md) | 目标、上下文、规划和编排 | 固定合同与可替换 ModelAdapter |
| [Action Broker](action-broker.md) | 身份、能力、预算、状态和 Receipt | 跨平台 Action 状态合同 |
| [Sensorimotor](sensorimotor.md) | 感知、世界模型、反馈与感觉—运动闭环 | 统一 sample/state/prediction/effect |
| [Affect/Drive](affect.md) | 内感受、情感调制、驱力与长期适应 | 有界调制、不授予权限 |
| [App Manager](app-manager.md) | 操作发现、实例生命周期、共享管理 API 与运行时适配 | 按已确认方案实现 AIC-3 共享模型与 Linux、Zephyr 适配 |
| [更新/交付](update-delivery.md) | 候选、trial、stable 与回滚 | 定义包校验与试用/晋升边界 |
| [通信](communication.md) | Zenoh、信封、任务和回执 | schema 与离线适配 |
| [存储与记忆](storage-memory.md) | 配置、对象、经历、审计和密钥边界 | 数据域分离 |
| [可观测性](observability.md) | 状态、审计、Receipt 和证据 | 统一 actor 与 request 关联 |
| [安全与身份](safety-identity.md) | trust root、principal、输出保护和 attestation | 建立不可绕过的安全边界 |
| [Linux 平台](linux.md) | 文件、命令、进程、网络和隔离 | Full profile 最小闭环 |
| [Windows 平台](windows.md) | Windows service/process/file 隔离 | 生产隔离方案 |
| [Zephyr 平台](zephyr.md) | Core-Lite、Wasm/Lua、有限工具 | WAMR/Wasm 与 Lua 同板对拍 |
| [Factory](factory.md) | 软件、EDA、CAD、产物和工作单 | 数字产物闭环 |
| [具身 I/O 与复制](physical-io.md) | I/O、安全工作单、装配和复制限制 | 只设计与负测合同 |

所有 LLD 末尾必须包含“开发进度”表。接口实现后先更新对应 LLD，再更新
[HLD 总开发进度](../hld.md#28-总开发进度)。
