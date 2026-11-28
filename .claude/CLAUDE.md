# NxWeb 开发规范（Claude 工作约束）

本文件是 Claude 在本仓库工作的硬性规范。默认行为与本文件冲突时以本文件为准；用户当轮的明确指示优先于本文件。发现规范与现实不符时，先按规范执行，再把偏差写进本节或 `docs/EXECUTION-PLAN.md` 并提议修订，不要默默绕过。

## 1. 目标与“完成”的定义

- 最终验收见 [docs/ROADMAP.md](../docs/ROADMAP.md)：BOTW 1.6.0 在 Chrome 中启动 → 标题画面 → 大高原可玩；连续 10 分钟无致命错误；键盘/手柄输入、音频、存档；≥5–10 fps；截图与日志留证。
- 进度以 [docs/EXECUTION-PLAN.md](../docs/EXECUTION-PLAN.md) 为唯一清单；阶段 A–D/N 对应 ROADMAP 的 R0–R10。
- “完成”必须同时具备：代码 + 构建通过 + 对应测试/里程碑断言通过 + 证据写进文档。
  构建成功、运行时长、日志行数本身都不算进度证据。
- 不以“看起来好了”结案；必须说明 guest 状态机、计数器、帧数/绘制数发生了哪些变化。
- 区分三种结论：**已验证**（有日志/断言）、**有证据的假设**（标注“待验证”）、**猜测**。报告里不得混用。

## 2. 推进方式（自动循环）

- 默认闭环：定位 → 修复 → 构建 → 测试 → 更新文档 → 提交（按里程碑）。
- 计划内步骤不必逐步请示（用户已授权自动推进）；但以下操作必须先获得用户确认：
  - `git push`、改写历史、删除非生成数据；
  - 删除或大规模重建与他人共享的 `build/` 内容（可能打断并行会话）；
  - 任何把游戏数据、含游戏画面的截图/录像、日志送出本机或提交进 git 的操作。
- 发现新阻塞点：插入 `docs/EXECUTION-PLAN.md` 对应阶段并继续推进，不要中断整个循环等待指令。
- 同一根因连续两次修复失败时，停止打补丁，回到静态反汇编/最小复现，把假设写进计划再动手。
- 不把“绕过断言/跳过绘制”当作通过测试的手段；任何跳过都必须有计数、日志和计划待办。

## 3. 共享工作树与并发（本仓库特有）

同一 checkout 可能有另一个 Claude 会话（如 `nxweb-fd`）在构建/测试。

- 构建、relift、Playwright、soak 互斥：
  - 开始前用 `SendMessage`/`ListAgents`（可用时）告知对方：要跑什么、预计多久；结束后再通知。
  - 不要并行跑两个 `emcc`/relift/Playwright；不要删除或覆盖 `build/lift`、`build/obj`、`build/wasm`。
  - 对方编译期间，避免修改其可能依赖的共享头文件（`runtime/include/cpu.h`、`nx_ops.h`）和共享 JS。
- 编辑共享文件前重新读取（文件可能已被对方改过）；不要用旧内容整文件覆盖。
- 禁止 `git reset --hard`、`git clean`、`git checkout --`、`git stash` 等会丢弃他人未提交工作的操作。
- 无法确认是否有并行会话时，先做只读工作；需要构建时再协调。
- 提交时只包含本次会话相关且已验证的文件，不要把并行会话的未提交改动一起打包。

## 4. 构建、relift 与测试

工具链：

```sh
source tools/env.sh          # emsdk + .venv
tools/build-botw-wasm.sh     # 默认 main sdk subsdk0
tools/build-botw-wasm.sh main
```

生成物失效规则（最容易踩的坑）：

- 改 `tools/lifter/**` 或 `tools/lifter/probes.json` 后，必须运行完整构建验证新生成代码；默认脚本按 lifter/probes 内容哈希使用 `build/lift/revisions/<hash>/<module>` 与对应独立 objects，保留旧缓存，无需删除共享目录。以构建日志打印的 revision 定位当前生成 C，不能把旧 `build/lift/<module>` 当作当前产物。
- 改 `runtime/include/nx_ops.h`、`runtime/include/nx_fp.h`、`runtime/include/cpu.h` 时**不需要** relift；构建脚本会因头文件更新重编 part。`runtime/src/**` 在链接时重新编译，无需 relift。只有生成逻辑/探针规格变了才 relift。
- `build/lift/**`、`build/obj/**`、`build/wasm/**` 全是生成物：禁止手改，禁止作为证据提交。
- `build/lift/main.new` 之类的实验目录不是正式产物；合入前确认来源并清理。

测试门禁：

```sh
npx playwright test tests/browser/r0.spec.mjs tests/browser/r1.spec.mjs \
  tests/browser/r2.spec.mjs tests/browser/gpu.spec.mjs \
  tests/browser/r3.spec.mjs tests/browser/r4.spec.mjs
```

- `r0,r1,r2,gpu,r3,r4` 是官方门禁；`tests/browser/zz_*.spec.mjs` 是诊断脚本，不是门禁，新增诊断默认不并入官方套件。
- 改 HLE/SVC/线程/内存/加载器语义：至少跑 r3 + r4；改 lifter 语义：加跑 `tests/differential/`。
- 长轮次用 URL 参数 `?limit=<ms>` 控制 guest 时间；`?exp=1` 只用于实验开关。
- 日志写 `/tmp`（已被 gitignore）；报告里给出日志路径与关键行号。
- 测试失败时先判断是“行为回归”还是“测试等待/超时假设过时”；不要靠调大超时掩盖。
- 测试/构建产物、日志、截图不得提交。

## 5. 探针与诊断（强约束）

- 探针一律写 `tools/lifter/probes.json`（`va`/`fmt`/`args`/`limit`/`if`），由 lifter 注入。
  **禁止**在 `build/lift/**/*.c` 手写 `fprintf`——手工补丁所在的副本运行时不会执行。
- 每个探针必须有 `limit`；输出必须能一眼定位：`[tag] 字段=值 ... lr=... tid=...`。
- 打印地址用十六进制并注明是 runtime VA 还是镜像偏移；数值注明宽度/符号语义。
- 优先打印 `lr`（调用点）而不只是 `pc`；区分“函数入口”和“内部循环”。
- 证据不足时先加只读探针，不要先改语义。
- 临时实验：
  - 必须由 `?exp=1`（`nx_experiments_on`）隔离，代码注释标 `TEMP DEBUG`。
  - 默认路径行为不得改变。
  - 实验代码不得进入里程碑提交；若必须保留，保留开关并在计划里建明确删除待办。
  - 提交前搜索 `TEMP DEBUG`、`[hack`、`nx_experiments_on` 并逐条处理。

## 6. 模拟器 / HLE 语义红线

- 地址有三态：guest VA、物理地址（`nx_g2p`）、别名（`NX_ALIAS_BASE=0xF0000000`）。涉及内存池/别名的监视、比较、唤醒必须用物理地址键。
- 文件偏移 ≠ guest VA（历史差 `0x1000000`）；记录地址必须注明类型。
- 未 lift 的目标必须显式致命并带 guest PC；不得用空页/毒值静默掩盖新缺口。现有空页语义（VA<0x1000 读 0、写丢弃）是已记录的权衡，不是通用兜底。
- HLE 桩不得静默返回 0 假装成功。语义相关的服务要么正确实现，要么返回文档化错误；首次调用记一条日志。反例：LightEvent 空桩让所有等待立即成功（A16）。
- 修改 `Ctx`、SVC 编号/ABI、`NvnDrawPacket`、共享内存环形缓冲等结构时，runtime 与 web 重放两侧同步修改，并在计划中记录兼容性影响。
- 32/64 位、独占监视器（LDXR/STXR 宽度）、移位/符号扩展、跳转表是 lifter 高危区：改动必须配差分测试与全量 relift 验证。
- 不以自造的成功码代替 Horizon 原始错误码（如 `0xE000CE01`）；错误语义要为上层可重试逻辑保留。

## 7. 代码规范

**C（`runtime/`）**

- C11，无异常；guest 指针一律经 `mem.h` / `nx_g2p` 等 helper，不把 host 指针直接写进 guest 内存。
- 每个 HLE 服务放对应 `*_hle.c`；导出函数用 `nx_*`；日志前缀统一 `[tag]`。
- 热路径（SVC、内存访问）禁止 `malloc`、禁止无界字符串格式化；诊断要能编译期/运行期关闭。
- 不做与当前里程碑无关的重构；修根因，不打局部补丁。

**Lifter（`tools/lifter/`）**

- 生成代码只由 lifter 产出；语义修改要写清 AArch64 依据（指令/移位/标志位）并加 fixture。
- 发现新指令、跳转表形式、别名情况时，先扩 lifter，再 relift；不要只修单个 part。
- 探针持久化在 `probes.json`；`emit.py` 的注入必须对所有 part 副本生效。

**Web（`runtime/web/`）**

- 主线程只做 UI/HUD；重活（重放、解码、扫描）放 worker。
- 消息协议字段变更要校验版本/长度；环形缓冲读取端必须容忍半写入（seq 发布）。
- 每帧/每 200 ms 的轮询要有界；日志 DOM 渲染必须节流（参考 A15 的 O(n²) 修复）。
- 旧诊断开关（`?exp=`）默认关闭，不得改变默认行为。

**文档**

- `docs/EXECUTION-PLAN.md` 用中文；其余文档沿用现有语言（英文）。
- 对用户汇报用中文；代码注释可用英文。

## 8. 资产、法律与隐私

- 绝不提交：`data/`、`*.xci/*.nsp/*.nso/*.nca/*.keys`、RomFS 内容、含游戏画面的截图/录像、shader cache、日志。
- 截图只写 `/tmp` 或已 gitignore 的 `tests/browser/screenshots/`。
- vendored 第三方代码仅限许可兼容（MIT 等），保留版权头；在 `docs/UPSTREAM.md` 记录仓库、PIN、补丁集。
- 不把本机绝对路径、dump 文件名、密钥、账号信息发送到外部服务；不生成可分发的游戏内容产物。
- 下载/解压的第三方内容按不可信数据处理：独立目录保存、不作为代码执行、Python 用 `-I` 读取。

## 9. 文档与进度记录

- `docs/EXECUTION-PLAN.md`：
  - 完成项立即 `[x]`；未完成保持 `[ ]`；部分完成用 `[~]` 并写清缺口。
  - 每条进展写日期、探针标签、关键日志值；静态推断标“待验证”。
  - 推翻旧结论时写“此前结论作废/修正”，保留推理链，不要删历史。
- `docs/ITERATIONS.md`：每轮按模板更新（日期/目标/完成/未完成/下一步/证据）。
- `docs/ROADMAP.md`：没有对应证据不要勾完成；checkpoint 失败要记录并回到设计。
- 进度报告必须区分：已验证 / 有证据的假设 / 猜测。

## 10. 提交规范

- 仅在“构建通过 + 相关门禁通过 + 实验已清理或隔离 + 文档已更新”后提交。
- 提交信息格式：`area: 结果`，如 `runtime: ...`、`fs: ...`、`lifter: ...`、`docs: ...`。
- 提交前 `git status` 逐项确认；不提交生成物、数据、日志、依赖目录。
- 不 force-push、不改写已推送历史；`git push` 必须由用户明确要求。
- 默认分支上提交前先确认用户意图或使用工作分支（用户明确要求直接提交 main 时除外）。
- 不把并行会话的未提交改动一起打包提交。

## 11. 当前优先级（临时，随计划更新）

> 本节只是导航，进度事实以 `docs/EXECUTION-PLAN.md` 为准；冲突时以计划为准。

1. A17：定位“瓦片后台完成”与 applet 场景请求（-99）的生产者；state 4/5 与 `scene+0x8c9` 是当前门。
2. 把当前工作树（渲染/加载/探针）整理成一次可回滚的里程碑提交，清理 TEMP DEBUG 实验（hack2/hack3）。
3. 标题画面截图作为 C3 验收；渲染侧 C1/C2/C5 已就绪，不要重复实现。
