# Entelea 低层设计（LLD）索引

[高层设计（HLD）](../hld.md)说明目标、运行主线、平台选择和验证路线。
以下各文档定义本领域可观察的行为、失败处理和验收。表中的分工不要求
每行对应一个服务、进程或开发批次。

| 要解决的问题 | 设计入口 |
| --- | --- |
| 如何处理请求、形成目标、选用工具、学会技能？ | [AI Core](ai-core.md) |
| 怎样理解不同感官的输入、估计状态、预测并核对后果？ | [Sensorimotor](sensorimotor.md) |
| 身体负担怎样产生冲动与学习反馈？ | [Affect/Drive](affect.md) |
| 什么能从一次经历里保留和复用？ | [存储与记忆](storage-memory.md) |
| 怎样描述 App 的操作和事件、发现可用操作、管理运行实例？ | [App Manager](app-manager.md) |
| 谁可以执行，何时受理，怎样结算和对账？ | [Action Broker](action-broker.md) |
| 怎样确认身份、约束输出、独立停止？ | [安全与身份](safety-identity.md) |
| 程序或模型何时可用，换版失败怎么办？ | [更新与交付](update-delivery.md) |
| 如何查明一次选择、提交与回读的关系？ | [可观测性](observability.md) |
| 系统怎样运行、隔离并提供资源证据？ | [Linux](linux.md) 优先，[Windows](windows.md) 后续适配 |
| 通信 App 怎样收发消息，宿主怎样核验请求和限制外发？ | [通信合同](communication.md) |
| 怎样组合工具产生候选，接入真实设备？ | [数字设计](factory.md)、[具身 I/O](physical-io.md) |
| 共享的结果码、时钟、标识和编码如何表示？ | [Common](common.md) |

沿[纸杯案例](../../README.md#action-trace)阅读：先看[可用操作](app-manager.md#operations)，
再看[选择](ai-core.md#fast-loop)、[回执](action-broker.md#6-receipt-状态机)与
[经历](storage-memory.md#61-可学习经历与导出)。当前实现以各模块进度和
[总开发进度](../hld.md#总开发进度)为准。
