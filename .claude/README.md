# .claude 目录说明

本目录保存对本项目 Claude 会话的行为约束，**随仓库提交**。

| 文件 | 作用 |
| --- | --- |
| `CLAUDE.md` | 项目开发规范（目标、构建/测试流程、探针、HLE 红线、提交与文档规则）。根目录 `CLAUDE.md` 通过 `@.claude/CLAUDE.md` 导入，每次会话加载。 |
| `settings.json` | 工具权限约束：禁止改动生成物 `build/**`、游戏数据 `data/**`、依赖目录；危险 git 操作需确认。 |

约定：

- 修改规范只改 `.claude/CLAUDE.md`，不要在根 `CLAUDE.md` 复制内容，避免两份漂移。
- 个人临时偏好放 `.claude/settings.local.json`，**不要提交**（属于本机个人配置）。
- 规范与 `docs/EXECUTION-PLAN.md` 冲突时：**进度事实以计划为准，行为约束以本目录为准**。
- 若某条权限规则阻塞了合法工作，先改 `settings.json` 并在提交信息里说明原因，不要绕过权限机制。
