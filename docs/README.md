# Entelea 文档首页

**文档类型**　导航 · [项目介绍](../README.md) · [术语速查](terminology.md) · [总开发进度](hld.md#总开发进度)

Entelea 的设计目标是让设备能根据自身需要作出选择，并从经历中学习。
第一次阅读，可以跟着[一只纸杯的两次旅程](../README.md#cup-demo)看它为什么
中途休息、怎样确认杯子放稳，以及下一次会做出什么不同的选择。

## 先找你要解决的问题

| 我想知道 | 从这里开始 | 再看具体规则 |
| --- | --- | --- |
| 一次选择怎样变成下一次的经验？ | [从观测到反馈](hld.md#2-一次选择怎样成为经验) | [如何选择操作](lld/ai-core.md#fast-loop) · [经历中保留什么](lld/storage-memory.md#61-可学习经历与导出) |
| 保存记忆、调用 App、触发急停，哪些要经过 Broker？ | [五条处理路径](hld.md#action-classes) | [内部存取](lld/storage-memory.md#internal-access) · [受控动作](lld/action-broker.md) · [独立保护](lld/safety-identity.md#fixed-control) |
| 驱动已经写入，为什么还不能松开夹爪？ | [放杯时谁确认什么](hld.md#41-合同归属) | [命令提交](lld/safety-identity.md#7-输出提交顺序) · [独立回读](lld/sensorimotor.md#readback) · [查证据](lld/observability.md#一条可复核的证据链) |
| 通信 App 能把什么发给谁？ | [一次网络申请的范围](lld/communication.md#network-channel) | [持续执行与撤权](lld/action-broker.md#bounded-operation) · [Linux 隔离](lld/linux.md#怎样证明隔离生效) |
| 任务超时后，什么时候可以回收资源？ | [任务交接与回收](integration/task-lifecycle.md#lifecycle) | [执行额度与清理](lld/action-broker.md#91-执行额度与清理) · [最小宿主测试](testing/minimal-host.md#walkthrough) |
| 怎样分辨学会了新技能，还是原来就会？ | [成长对照](hld.md#growth-tests) | [能力记录](lld/storage-memory.md#competence) · [旧技能复测](lld/update-delivery.md#retention) |

## 系统设计与参考

| 文档类型 | 阅读入口 | 在这里查什么 |
| --- | --- | --- |
| 高层设计（HLD） | [系统设计](hld.md) · [总架构图](hld.md#architecture) | 系统目标、五个平面的分工、设计取舍和验证路线 |
| 模块低层设计（LLD） | [按职责查模块](lld/README.md) | 谁定义一项事实、允许哪些输入、失败时保留什么、如何验收 |
| 跨模块集成设计 | [宿主任务的交接与回收](integration/task-lifecycle.md)、[可信主体与只读实例](integration/app-discovery.md)、[只读调用的准入与受理](integration/broker-admission.md)、[动作从提案到清理](integration/broker-lifecycle.md) | 宿主如何交接与查找，Broker 如何受理、调度、结算和恢复 |
| 参考资料 | [术语表](terminology.md) | 概念之间的区别、代码符号和原始合同入口 |

页面类型说明内容的用途。判断某个功能能否使用，请从[总开发进度](hld.md#总开发进度)
进入相应模块的开发进度，分别核对设计是否通过评审、代码是否实现、在哪种环境
验证过。示例读数和测试方案只说明如何判断结果。

## 开发与验证

| 文档类型 | 阅读入口 | 适合什么时候看 |
| --- | --- | --- |
| 开发计划 | [阶段与依赖](development-plan.md#stages) · [每批如何交付](development-plan.md#review) | 确定下一批的范围、依赖和验收目标 |
| 开发规范 | [开发环境与目录](development-layout.md) · [代码规范](coding-style.md) · [评审流程](hld.md#27-首批实施接续) | 配置 UCRT64、定位源码和测试、准备评审 |
| 测试方案 | [最小宿主的离线验证](testing/minimal-host.md) | 查看样例输入、故障注入点、预期结果和适用条件 |

维护页面前先看[文档分类](documentation.md#types)，发布时参考[Wiki 侧栏与迁移检查](documentation.md#wiki)。
