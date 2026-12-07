# Entelea

面向 Zephyr MCU 与 Linux/Windows ARM64/x86 设备的 AgentOS 架构。
当前只有设计基线，尚无可构建的实现。原有内容已退出开发工作树；归档与 Git 历史仅供恢复，不作为新实现、兼容性或测试的依据。

- [系统 HLD](docs/hld.md)：总架构、已确认决策、实施顺序和总进度。
- [模块 LLD](docs/lld/README.md)：模块接口、状态、故障处理与开发进度。
- [开发环境与目录规范](docs/development-layout.md)：环境、SDK、构建产物、测试及第三方依赖。
- [代码规范](docs/coding-style.md)：项目自有 C 代码采用 Linux 内核风格。
- [协作与评审规则](AGENTS.md)：从零开发、批次验收与所有者逐批审查。

下一步是评审 [AIC-1 公共控制合同](docs/hld.md#aic-1-共同控制合同)的首个可独立验收的改动，批准范围后才开始实现。

项目采用 [Apache-2.0](LICENSE)。引入第三方依赖时须记录来源、版本与许可证。
