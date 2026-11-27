# Forge 工作区（工厂线）

Owner 于 2026-11-27 确认完全退出 OpenHands，现行编程引擎为仓库内
DeepSeek harness v1；本目录 = Forge 工厂面，2026-11-12 并入 entelea 仓库的
`factory/forge/`（快照自 ec24f00；历史 bundle：
`/home/emb/project/forge-ec24f00.bundle`）。

## 边界与纪律

- **不修改** `entelea-legacy`（冻结）；entelea 中的设备侧代码只读消费本目录产物。
- **密钥纪律**：仅使用公开测试材料（旧树 fixtures 测试根——测试信任
  ≠生产信任，Q-29④）。生产信任根/设备 prov 私钥不存在于本工作区。
- **凭据**：优先读取 `DEEPSEEK_API_KEY`；仓库外配置只接受
  `deepseek_api_key` 字段，不把其他 provider 的通用凭据送到 DeepSeek。
  密钥不得复制进本目录、日志或仓库（§10.4-D2）。
- **费用**：工厂线软分配 ≤2/3 总额度（≈18M token）；逐笔记
  `/home/emb/project/.cloud-usage/ledger.md`；80% 预警、上限硬停。
  机器执行（RF1）：`packer/run_factory.py` 是唯一 DeepSeek harness 入口——
  请求前汇总台账“工厂”行（不可解析=拒），剩余额度不足单次上限即拒；
  单次 token 硬上限默认 2M，API usage 缺失时按整轮上限记；
  `run_dir` 须为未产出的 `artifacts/<run>/`（历史 run 不可覆盖）；台账
  行在 finally 写入（用量不可读按单次上限记）。离线负测：`python3 -m unittest
  test_run_factory_budget`（在 `packer/` 下执行）。
- **外发**：法律范围内目的地不设白名单；仅安全下限=信任根/签名
  私钥/凭据不出本机。

## 布局

- `packer/` — TSAP v2 打包签名器（字节格式与设备 R05 验签管线对拍）
- `tasks/` — harness 任务书（工厂 App 规格说明）
- `artifacts/` — 工厂产物（按 run 编号：.tsap 包 + candidate.json + C 头）。
  失败轮次 run001–003 的产物已删除（删除提交 8f63d3f，删除前的版本见提交
  55559c2，败因记于 `AGENTS.md`）；
  run004 = `wasm_gen.py` 确定性组装 + 公开测试根签名（RF1，非 harness 直产、
  无云调用），是设备 `hw_factory_intake` 默认头。
- `gate/gate_run.sh` 默认仅运行两个 native_sim 模式及 PENDING 跨重启
  检查，并在独立临时目录保存日志和模拟闪存；板级模式会烧录设备，
  必须先获得所有者真机授权，
  再明确指定 `board` 或 `all` 并设置 `ENTELEA_HARDWARE_AUTH=1`。
  板级阶段烧录前先擦除设备的存储分区（0x120000 起 1 MB；owner 2026-11-24
  规程，见 `build-support/README.md`“烧录与存储分区”），设备上的持久状态
  随之清掉。
  product 模式仅证明超时后持续拒绝，不能代替用户确认或物理验收。

## 工具链

- DeepSeek harness：`packer/run_factory.py`，Python 3.12+ 标准库，无外部
  Agent SDK。默认 model=`deepseek-flash`、endpoint=
  `https://api.deepseek.com/chat/completions`；pin 见
  `build-support/factory-tools.json`。
- 打包器依赖：pynacl（ed25519——与设备 tweetnacl 实现路径独立互验）
