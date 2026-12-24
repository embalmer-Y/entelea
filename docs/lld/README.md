# Entelea 低层设计（LLD）索引

**文档类型**　导航 · [文档首页](../README.md) · [总架构图](../hld.md#architecture) · [合同归属](../hld.md#41-合同归属)

按要核对的事实选择页面。一个模块可以参与多条流程，表中的每一行不要求
单独建立服务或进程。各页开头可直接跳到验证用例和开发进度。
跨模块的评审和验证状态见[总开发进度](../hld.md#总开发进度)。

## 认知与学习

| 模块低层设计 | 它负责回答什么 |
| --- | --- |
| [AI Core](ai-core.md) | 怎样处理请求、形成目标、选择操作和[安排练习](ai-core.md#practice)？ |
| [感知与运动（Sensorimotor）](sensorimotor.md) | 如何[认识身体](sensorimotor.md#body-schema)、解释输入、预测后果并核对回读？ |
| [感受与驱力（Affect/Drive）](affect.md) | 负担和学习进展如何影响冲动、恢复与[探索](affect.md#探索)？ |

## 控制与独立保护

| 模块低层设计 | 它负责回答什么 |
| --- | --- |
| [Action Broker](action-broker.md) | 谁可以执行，怎样[逐层判权](action-broker.md#delegated-calls)、受理、结算和对账？ |
| [安全与身份](safety-identity.md) | 主体如何核实，谁能否决最终输出，哪些[保护功能](safety-identity.md#fixed-control)独立运行？ |

## 系统服务

| 模块低层设计 | 它负责回答什么 |
| --- | --- |
| [App Manager](app-manager.md) | 如何发现操作、管理实例与[依赖](app-manager.md#app-dependencies)、[调用其他 App](app-manager.md#app-calls)？ |
| [存储与记忆](storage-memory.md) | 如何保存经历、提取关系、复用技能和[复查能力](storage-memory.md#competence)？ |
| [更新与交付](update-delivery.md) | 何时允许试用或晋升，怎样[复测旧技能](update-delivery.md#retention)和恢复旧版本？ |
| [可观测性](observability.md) | 怎样沿[证据链](observability.md#一条可复核的证据链)查到选择、实际提交与回读？ |

## 平台、通信与具身能力

| 模块低层设计 | 它负责回答什么 |
| --- | --- |
| [Linux](linux.md) | 首选运行平台如何证明进程、文件、设备和网络隔离有效？ |
| [Windows](windows.md) | 后续适配如何提供同一套行为合同与隔离证据？ |
| [通信](communication.md) | 通信 App 怎样收发消息，宿主如何核验请求和限制[网络出口](communication.md#network-channel)？ |
| [具身 I/O](physical-io.md) | 如何接入设备、核对输出，什么时候需要[工作许可](physical-io.md#work-permit)？ |

## 公共基础

[Common](common.md) 定义共用的[结果码](common.md#3-公共结果码)、
[时间表示](common.md#5-时间与时基)、标识、编码和[缓冲区所有权](common.md#8-缓冲区与生命周期)。
具体期限、准入和清理规则由使用这些表示的模块定义。

## 按调用过程阅读

- **本地任务。** 从[宿主任务的交接与回收](../integration/task-lifecycle.md)追踪
  每一步由谁负责，再用[离线测试方案](../testing/minimal-host.md)查看故障条件。
- **放杯。** 沿[纸杯案例](../../README.md#action-trace)依次查看
  [可用操作](app-manager.md#operations)、[选择](ai-core.md#fast-loop)、
  [回执](action-broker.md#6-receipt-状态机)和[经历](storage-memory.md#61-可学习经历与导出)。
- **改善滑动判断。** 查看[怎样做对照](ai-core.md#例比较两种滑动判断)、
  [如何隔离工具](app-manager.md#在隔离工作区使用工具)、[如何保留产物与来源](storage-memory.md#5-产物与模型)
  和[谁决定试用资格](update-delivery.md#资格绑定)。
