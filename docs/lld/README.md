# Entelea 模块低层设计（LLD）索引

每个领域或适配边界由一份 LLD 定义详细接口和开发进度；总边界、平台矩阵与
实施顺序只以[系统高层设计（HLD）](../hld.md)为准。Common LLD 只定义可被
其他模块依赖的底层语义，不是第六个运行平面，也不拥有权限、状态机或平台
执行权。

所有 LLD 遵循[术语与文档写作规范](../terminology.md)。每个 Entelea 专有术语
在单篇文档首次出现时必须展开中文含义并链接术语表；代码标识、状态值和
API 名保留稳定英文写法。术语表只统一词义和书写，不改变各 LLD 的语义所有权。

## 共享基础合同

| LLD | 责任 | 首批目标 |
| --- | --- | --- |
| [Common](common.md) | 结果码、标识、时间、digest、schema 与缓冲所有权基础规则 | 为 AIC-1/AIC-2 固定可复用基础合同 |

## AI、控制与安全

| LLD | 模块 | 当前首批目标 |
| --- | --- | --- |
| [AI Core](ai-core.md) | 分配注意力，评估请求，跟进对外[承诺](../terminology.md#term-commitment)。形成目标，按预期后果做[价值评估](../terminology.md#term-value-evaluation)并选择行为 | 固定合同与可替换 ModelAdapter |
| [Action Broker](action-broker.md) | 身份、能力、预算、状态和 Receipt | 跨平台 Action 状态合同 |
| [Sensorimotor](sensorimotor.md) | 感知、世界模型、反馈与感觉—运动闭环 | 统一 sample/state/prediction/effect |
| [Affect/Drive](affect.md) | 根据内感受和驱力产生[冲动](../terminology.md#term-impulse)，说明想改变什么，为学习提供奖惩线索 | 有界调制、不授予权限 |
| [安全与身份](safety-identity.md) | trust root、principal、输出保护和 attestation | 建立不可绕过的安全边界 |

## 系统服务

| LLD | 模块 | 当前首批目标 |
| --- | --- | --- |
| [App Manager](app-manager.md) | 操作发现、实例生命周期、共享管理 API 与运行时适配 | 按已确认方案实现 AIC-3 共享模型与 Linux、Zephyr 适配 |
| [更新/交付](update-delivery.md) | 候选、trial、stable 与回滚 | 定义包校验与试用/晋升边界 |
| [通信](communication.md) | Zenoh、信封、任务和回执 | schema 与离线适配 |
| [存储与记忆](storage-memory.md) | 配置、对象、经历、审计和密钥边界 | 数据域分离 |
| [可观测性](observability.md) | 状态、审计、Receipt 和证据 | 统一 actor 与 request 关联 |

## 领域能力

| LLD | 模块 | 当前首批目标 |
| --- | --- | --- |
| [Factory](factory.md) | 软件、EDA、CAD、产物和工作单 | 数字产物闭环 |
| [具身 I/O 与复制](physical-io.md) | I/O、安全工作单、装配和复制限制 | 只设计与负测合同 |

## 平台适配

| LLD | 模块 | 当前首批目标 |
| --- | --- | --- |
| [Linux 平台](linux.md) | 文件、命令、进程、网络和隔离 | Full profile 最小闭环 |
| [Windows 平台](windows.md) | Windows service/process/file 隔离 | 生产隔离方案 |
| [Zephyr 平台](zephyr.md) | Core-Lite、Wasm/Lua、有限工具、自发 App 演化 | WAMR/Wasm 与 Lua 同板对拍 |

依赖方向为：领域、控制和服务依赖 Common；平台适配实现相应模块端口，但不
重新定义领域状态机；AI Core、App 和 peer 经过 Action Broker 请求受控能力；
Safety Plane 对输出保留独立否决权。

所有 LLD 末尾必须包含“开发进度”表。接口实现后先更新对应 LLD，再更新
[HLD 总开发进度](../hld.md#28-总开发进度)。

## 模块化与升级设计

[HLD §4.2](../hld.md#modular-upgrade)与各 LLD 定义以下可替换边界。
这些是现有模块的扩展责任，不是新增模块或当前依赖：

- AI Core/Sensorimotor：模型角色、观测语义、时序和算法替换。
- Broker/Safety：提案校验、命令绑定、独立停止和不可替换的权威。
- App/Update：运行后端、兼容集合、冷切换、试用和回滚。
- Storage/Observability：经历与训练投影、版本化索引、关联与证据。
- Communication/Factory：外部协议投影、候选生成与独立验证。
- Physical I/O/各平台：设备映射、隔离与资源事实、停止和真机验证。
- Affect/Drive 提供有界的感受与冲动，AI Core 比较候选并结合实际结果学习。
  Common 只约束基础表示，不承载领域权限。

推荐基线与可选升级必须分别验收；无需为未采用的升级创建实现。
后续实现仍按原 AIC 批次确认范围、合同与验收。
