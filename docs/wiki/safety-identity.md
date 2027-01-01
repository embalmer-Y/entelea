# 如何判断 I42 有没有真的写入

**文档类型**　开发指南 · [集成路径](../integration/safety-identity.md) · [安全与身份](../lld/safety-identity.md) · [总开发进度](../hld.md#总开发进度)

## 先复现，再看回执

从仓库根目录进入 [MSYS2 UCRT64](../development-layout.md#21-windows-宿主测试)，运行以下两条命令。

```bash
bash build-support/test-safety-identity-ucrt64.sh
bash build-support/test-broker-admission-ucrt64.sh
```

第一条验证本模块。第二条末尾运行[受管夹爪示例](../../tests/integration/safety-identity/managed.c)。
只需重新观察两组结果时，可以运行已编译的
`build/windows-x86_64/ucrt64/broker-admission/test-managed-output.exe`。

```text
I42 writes=1 attempts=1 result=0 effect=1
I42 writes=0 attempts=1 result=-10 effect=0
```

两次都已取得子回执。第一行的 `writes=1` 表示模拟驱动收到一条命令。
只有独立端同时核实了承重和姿态，Broker 才能写入 `effect=1`。
第二行在最后一步撤权，驱动见到了尝试，但没有接收命令。
`-10` 是有未交付证明的 `ENTELEA_E_NOT_SENT`。

## 排查时从哪条记录开始

| 现象 | 先查什么 | 再怎么处理 |
| --- | --- | --- |
| 换了连接后签名或交付失败 | 用 [security_resolve](../../framework/safety-identity/include/entelea/security.h) 核对原通道、代次、凭据与时基 | 重新建立获准绑定。不要用新连接续交旧消息 |
| 已经签过名，却没有发出 | 查看 [check_signer](../../framework/safety-identity/src/signature.c) 在签署和交付两次核验中的结果 | 核对签名用途、批准号、接收范围、项号和实际字节。不要重复签同一项 |
| 输出被拒绝 | 读取保护端发布的 [safety_status](../../framework/safety-identity/include/entelea/safety.h)，再查审批、工作许可、限幅和预测 | 普通端无法解除急停。独立端须先取得本次实际停止证据并核实解除条件 |
| 交接返回 I/O 错误 | 用原引用调用 `entelea_safety_query`，分别看函数结果和 `outcome` | `UNCERTAIN` 表示仍需对账。禁止换请求号再做一次 |
| 收到停止请求但槽仍占用 | 检查停止代次、用量记录、证据接收和执行端释放 | 证明齐全才可 `reconcile`。错误通道、旧代次或冲突结论不能释放新任务 |

## 三个可直接跟读的反例

- [签名与撤销](../../tests/unit/safety-identity/security.c)中的 `revoke` 在签名后同时让时钟和安装端失败。旧签名未交付，旧快照也无法恢复授权。
- [独立保护](../../tests/unit/safety-identity/protection.c)中的 `independence` 填满普通槽并单独运行控制线程。急停锁存后，旧停止回音不能让系统复位。
- [输出网关](../../tests/unit/safety-identity/gateway.c)中的 `unknown` 先记录一次实际写入，再丢失回复。重建保护对象后仍只写一次，已发生的用量保留。

## 急停与写入同时发生时怎么查

先在 `gateway.exe` 中查看 `concurrent_stop` 的两条路径。普通线程在驱动接收前暂停时，
独立端先关闭输出资格，普通线程恢复后得到 `E_NOT_SENT`，实际写入零次。
普通线程在驱动接收后暂停时，急停仍会生效，但已经写入的一次保留用量。
两条路径都要等独立端收到匹配代次的停止证明。测试中的线程等待上限只用于发现卡住，
不能用来报告实际设备的急停延迟。

这些示例使用临时测试密钥、模拟输入、内存记录和本机测试线程。真实设备接入要求见[具身 I/O](../lld/physical-io.md)。
