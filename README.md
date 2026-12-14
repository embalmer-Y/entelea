# Entelea

面向 Zephyr MCU 与 Linux/Windows ARM64/x86 设备的自主设备个体运行架构。
系统持续维护自身目标、状态、记忆与可演化 App；人类和其他设备的请求是
输入之一，不是默认命令。当前只有设计基线，尚无可构建的实现。原有内容已
退出开发工作树；归档与 Git 历史仅供恢复，不作为新实现、兼容性或测试的依据。

- [系统高层设计（HLD）](docs/hld.md)：总架构、已确认决策、实施顺序和总进度。
- [模块低层设计（LLD）](docs/lld/README.md)：模块接口、状态、故障处理与开发进度。
- [术语与文档写作规范](docs/terminology.md)：Linux 风格的工程写法、规范用词、
  跨文档术语、禁用混用和标注规则。
- [开发环境与目录规范](docs/development-layout.md)：环境、SDK、构建产物、测试及第三方依赖。
- [代码规范](docs/coding-style.md)：项目自有 C 代码采用 Linux 内核风格。
- [协作与评审规则](AGENTS.md)：从零开发、批次验收与所有者逐批审查。

下一步是评审 [Architecture Increment](docs/terminology.md#term-aic) 1（AIC-1）的
[公共控制合同](docs/hld.md#aic-1-共同控制合同)首个可独立验收改动；
批准范围后才开始实现。

项目采用 [Apache-2.0](LICENSE)。引入第三方依赖时须记录来源、版本与许可证。

[模块化与升级设计](docs/hld.md#modular-upgrade)定义各模块的替换合同、
兼容与验证路径。不改变已批准的首批实施范围，不表示已实现，也不授权模型、
云服务或硬件操作。
