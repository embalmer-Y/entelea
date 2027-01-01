# 请求 41 在受管 App 中怎样得到 0.82

**文档类型**　开发者 Wiki · [受管调用设计](../integration/managed-app.md) · [App Manager 合同](../lld/app-manager.md)

## 从原始输入追到返回值

在 UCRT64 仓库根目录执行以下命令。

```bash
bash build-support/test-broker-admission-ucrt64.sh
build/windows-x86_64/ucrt64/broker-admission/test-app-managed.exe
```

找到 `PASS: Managed observer, two windows 82/35, one dispatch per request`。
原 Broker 示例用固定字节 `09` 检查回执与清理。
这组用例让受管测试 App 读取不同的输入窗口。

1. 打开 [observer()](../../tests/integration/app-manager/managed.c)。启动请求 50 先让
   观察员就绪。请求 41 沿用原来的 220 字节消息，输入指向对象 71 的触觉窗口 72。
   原样重投一次，检查执行端的交接次数仍为 1。
2. 在 [submit_app() 和 run_observer()](../../tests/integration/app-manager/managed_fixture.h)
   查看交接与实际计算。后端保存样本副本，原缓冲随即被清空。测试规则取极差，
   第一组 `[10, 21, 49, 92]` 得到 82，对照组 `[20, 5, 40, 20]` 得到 35。
   两组在独立装配中运行。百分制 82 读作 0.82，不能据此推断真实滑动概率。
3. [结果校验](../../framework/app-manager/src/app_execution.c)要求原实例、输出语义 63、
   一个字节、数值在 0～100。信号质量即使恰好也是 82，仍须拒绝。
4. 宿主通过 `entelea_host_runtime_inspect` 读到 Broker 已提交的结果。
   通过 [entelea_app_manager_query_request](../../framework/app-manager/include/entelea/app_manager.h)
   可以查到 `acknowledged` 已成立而 `released` 尚未成立。第二份清理证明落账后，
   才能归还本次工作仍占用的资源。

## 为什么取消后还能再调用

在 [cancellation()](../../tests/integration/app-manager/managed.c) 中，41 的交接应答丢失，
42 只获准取消 41。第一次取消的应答也丢失，宿主只重试原引用的取消。
收到停止与清理后，43 仍由同一常驻实例接手。可核对启动次数为 1、停止实例次数为 0。

| 现象 | 优先检查 |
| --- | --- |
| 能找到操作，却不能受理 | [目录测试](../../tests/integration/app-manager/catalog.c)中的资格、当前健康期限、依赖和执行位置。发现结果不能作调用许可 |
| 合成器消失后朗读不可用 | 查 `entelea_app_manager_impact` 的备选提供方和原因。已有录音的播放应单独核对 |
| 推进返回 `E_STALE` 但原请求已经释放 | [六个中断点对照](../integration/managed-app.md#中断与恢复)中，旧代失效与原执行端清理可以同时成立 |
| 状态事件满载 | [后台测试](../../tests/integration/app-manager/cooperation.c)检查普通队列丢失数、取消次数和清理次数。独立回读不经普通队列 |

所有示例均使用离线测试实例。实际进程隔离、真实设备与产品性能有各自的验收条件。
