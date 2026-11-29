# 监督与执行

本页描述线程/ISR、权限和安全边界；具体接口和错误码以各公共头及合同
为准，不能把下面的概述当作额外 API。

## 事件、启动与监督

[监督合同](../../framework/runtime/supervision/contract.md)中的事件总线
对线程同步分发，对 ISR 使用有界队列；ISR 异步载荷必须有足够长的
生命周期。队列满会计数，不能把事件通知当作当前权威状态。

[启动表](../../platform/zephyr/boot_steps.c)当前依次执行启动保护、
estop、输出上电安全态、WDT、监督和存储；启动保护判定 SAFE-HALT 的那次
启动只跑建立安全态的步骤，业务步骤不运行（owner 2026-11-24）。步骤
失败或未运行时控制台点出步骤的名字。不同镜像还要落实自己的装配要求。
WDT 时钟持续不可知会进入故障，`system_fail` 使新的巡检不再喂狗；已在
飞的喂狗调用可能完成。当前源码的物理复位时间仍需要独立测量。

## 输出保护与驱动

[安全合同](../../framework/execution/safety/contract.md)区分上电、
断链、故障和 ACTIVE。提交时检查状态、限幅、速率、预算及后端结果；
强停失败不能伪称安全值已经落到硬件。安全影子只记录软件确认的结果。
[drivers.c](../../framework/execution/safety/drivers.c) 是源码分类中
唯一允许直接调用 Zephyr 输出驱动的保护落点；机械检查不是完整链接级
防绕过证明。未绑定通道可作为纯软件通道，不能当作真实设备已工作。

## principal 与能力

[principal/权限合同](../../framework/execution/capability/contract.md)仍在：
`perm.c` 由可信宿主绑定具体权限表，模型输入和 App 整数不构成身份；
`delivery` 与 Wasm 宿主的试用授权仍依赖它。它是 10×6 位图加 4 个主体槽的
旧结构，不符合目标架构（身份含 OWNER/DEVICE/AI_CORE/APP/TOOL/PEER 等，
能力含 filesystem/process/network/tool），已标为待替换、不得扩展，
待 `control/` 的身份与能力模型落地并换接产品路径后删除重写。

外设描述符注册（`desc.c`）、任务状态机（`task.c`）与资源预算（`power.c`）
已于 2026-11-29 删除：描述符与任务跟 Action Broker 重复，资源只做电流预算。
对应的 R04 测试随之删除。

句柄在解绑后失效：同一槽的 16 位代数耗尽后该槽本次运行退役，
所有槽耗尽返回 `E_NOMEM`；句柄不能持久化或跨重启复用。试用确认的权限
列表经 `entelea_trial_grant` 与宿主授权取交集后才可用于 natives，见
[交付页](delivery.md)。
句柄结构对 C 公开、字段可预测；同地址空间的原生代码若构造完全匹配
的字段会被视为同一主体，必须依赖可信宿主和进程隔离，不能称为
不可伪造令牌。Wasm native 接口须由宿主注入主体，不可让 App 自选。

## 资源与任务

电源请求在同一保护锁序内完成预算检查和安全提交，计账使用安全
readback；它不是独立的物理电流测量。任务机区分 ACCEPTED、RUNNING
和终态：取消不会撤回已发生的效果，`UNKNOWN` 的非幂等动作不可自动
重试。带截止时间的任务在时钟不可知时拒绝受理或开始——该规则对
Action Broker 仍然适用；原任务状态机已删除，接口前提见
[权限合同](../../framework/execution/capability/contract.md)（仅 perm 部分）。
