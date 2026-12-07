# Entelea agent entry

- Start with [README](README.md), the [HLD](docs/hld.md), and the relevant [LLD](docs/lld/README.md). These define the new implementation. Do not read or copy the archived implementation, tests, dependencies, or Git history as development references. Do not modify other worktrees.
- Follow the [development layout](docs/development-layout.md) for environments, SDKs, test sources, dependencies, and build outputs. Follow the [coding standard](docs/coding-style.md) for project-owned code and tests.
- Follow the [owner review gate](docs/hld.md#27-首批实施接续): agree on a small batch, its contract and acceptance criteria before writing code; then present the entire diff and verification evidence for explicit owner review. Do not start the next batch or mark this one complete before approval.
- Keep changes reviewable. Include relevant behavior and failure tests; record failed, blocked, and unrun checks. Never weaken tests to obtain a pass, or treat an offline result as hardware or product acceptance.
- Do not bypass authorization, signatures, isolation, egress policy, or the Safety Plane. Acceptance is not completion; cancellation does not undo effects. Do not automatically replay unknown non-idempotent actions.
- Do not push, flash, operate hardware, or invoke real cloud or paid services without explicit authorization. Preserve other agents' changes. Record the source, version, and license of each new dependency.
- Update the affected LLD progress and the HLD progress together. Do not create placeholder modules, duplicate progress ledgers, or add unrelated changes to a batch.
