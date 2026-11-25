# NxWeb — Claude 项目入口

@.claude/CLAUDE.md

## 快速索引（事实以 docs/ 为准，不在此重复）

- 最终验收：[docs/ROADMAP.md](docs/ROADMAP.md)
- 唯一进度清单：[docs/EXECUTION-PLAN.md](docs/EXECUTION-PLAN.md)
- 迭代记录：[docs/ITERATIONS.md](docs/ITERATIONS.md)
- 架构说明：[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- 构建：`source tools/env.sh && tools/build-botw-wasm.sh`
- 门禁测试：`npx playwright test tests/browser/r0.spec.mjs tests/browser/r1.spec.mjs tests/browser/r2.spec.mjs tests/browser/gpu.spec.mjs tests/browser/r3.spec.mjs tests/browser/r4.spec.mjs`
- 规范与权限：[.claude/CLAUDE.md](.claude/CLAUDE.md)、[.claude/settings.json](.claude/settings.json)
