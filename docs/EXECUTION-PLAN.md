# NxWeb 执行计划（自动推进）

目标：BOTW 1.6.0 在 Chrome 中从启动走到可玩场景（大高原），持续以“定位 → 修复 → 构建 → 测试 → 提交”的闭环推进。
规则：本清单是唯一进度源；每完成一步立即勾选并继续下一步；发现新问题时**插入**到相应位置并继续，不中断询问。

## 继续执行 — 2026-12-20（渐隐后的暗斜线与缺失索引绘制入口）

- [x] **渐隐后暗斜线定位（1200/1500/2400 s 轮）**：1200 s 轮（1,204.2 s，4,915,247 draws、4,617 frames，`dropped=0`、`programMisses={}`、GPU 错误 0）渐隐到 frame 4323 全黑后，4443 出现 `1.3% max 44`、4563 `0.7% max 53` 的暗蓝斜线；终帧 `/tmp/nxweb-20261220-c3-default-1200.png` 15.5 KiB。1500 s 轮 1,503.8 s、6,741,279 draws、5,195 frames，渐隐结束后 4924 `0.3% max 1`、5044 `0.6% max 3`、5164 `0.0%`；2400 s 轮 11,575,528 draws、5,590 frames，4681–4921 暗斜线（`max 42/44/8`）后 5041–5521 持续全黑（终帧 `/tmp/nxweb-20261220-c3-default-2400.png` 4.4 KiB）。中间纹理读回（frame 4600）：窗口 max 亮度 1/255，`9d36ae00`、`967eb200`、`96c9b600` 为同一暗斜线，`9732b800`/`96f6b600` 接近均匀暗。证据 `/tmp/nxweb-20261220-c3-default-{1200,1500,2400}.{json,log,png,progress.jsonl}`、`/tmp/nxweb-20261220-lateasym.log`。
- [x] **缺失绘制入口（根因级修复）**：`[cbcall]` 首次调用统计确认 `nvnCommandBufferDrawElementsBaseVertex` 被调用但 HLE 未处理（`nvn_specific` 仅匹配 DrawElements/Instanced，`classify` 落入 `K_VOID`，全部静默丢弃）；`nvnCommandBufferDrawElementsInstanced` 参数错位，把 `a5`(baseVertex) 当实例数、忽略 `a7`(instances) 与 baseVertex。已修复两处捕获，重放 `drawIndexed` 传递 baseVertex，`vertexRequiredBytes` 计入 baseVertex；新增原生夹具 `test_indexed_draw_variants` 通过。520 s 复验：1,099,808 draws、4,198 frames、`dropped=0`、`programMisses={}`、GPU 错误 0（仍处渐隐帧 4086 `36.4% max 688`）；900 s 复验：3,514,899 draws、4,624 frames、渐隐到 4561 `0.0%`，结束于渐隐刚完（终帧黑）。证据 `/tmp/nxweb-20261220-basev-default-500.*`、`/tmp/nxweb-20261220-inst-default-{520,900}.*`。
- [x] **识别到尚未捕获的子系统**：`nvnCommandBufferBindStorageBuffer`（stage=5/cs, idx=0, addr=0x9fbe5620, size=0x30）与 `nvnCommandBufferDispatchCompute`（3 个程序 `0x49abce10/0210/8210`，group 1×1×1，pc=`0x2d3f5a0`，tid 6/7/1）每帧多次调用；此外 `BindChannelMaskState`、`BindPolygonState`、`BindMultisampleState`、`SetRasterizerDiscard` 等状态绑定也尚未进入重放。compute 路径日志见 `/tmp/nxweb-20261220-disp2-default-500.log`、`/tmp/nxweb-20261220-cbcall-default-400.log`。
- [x] **BaseVertex/Instanced 长轮**：1500 s 轮 1,503.4 s、7,126,805 draws、5,017 frames、`stage 11 → 12 → 0`、`dropped=0`、`programMisses={}`、GPU 错误 0；渐隐结束后 4804 `0.4% max 3`、4924 `0.6% max 3` 的微亮点，末帧仍黑。说明两项索引绘制修复不足以恢复标题场景。证据 `/tmp/nxweb-20261220-inst-default-1500.{json,log,png}`。
- [x] **compute dispatch 捕获与重放（首版）**：确认 3 个 dispatch compute 键均为 32 线程工作组，storage buffer 数为 12；另有变体含 `cp_s12_` 共 13 个。HLE 新增 `BindStorageBuffer(s)`、`BindImage(s)`、`DispatchCompute/Indirect` 捕获与 4792 字节包扩展；WebGPU 适配器上限为 10 个 storage buffer/阶段，故把 `cp_s3_`/`cp_s11_`（含 `cp_s12_` 时一并）合并进 `cp_s0_`（WGSL 常量偏移改写 + 宿主 scatter/gather），未绑定 storage 槽/非深度占位纹理以零缓冲/深度 dummy 兜底，并请求 `maxStorageBuffersPerShaderStage`。260 s 观察：`computes={enqueued:280, drawn:72}`、`computeReadbackErrors=0`、GPU 错误 0；1500 s 轮（compute 缓存命中路径尚未修复前）`computes={enqueued:6782,drawn:513}`，渐隐后仍只有 `max 44/45` 暗斜线后归零，末帧黑。随后修复 compute 管道缓存在后续命中时返回 undefined 的问题、13-buffer 变体合并、以及深度 dummy 不能覆盖 R16_UNORM 的回归（`depth-array.spec.mjs` 恢复通过，71 项浏览器门禁待本轮后台最终确认）。随后修复 compute 管道缓存在后续命中时返回 undefined 的问题、13-buffer 变体合并、以及深度 dummy 不能覆盖 R16_UNORM 的回归（`depth-array.spec.mjs` 恢复通过，71 项浏览器门禁全部通过）。1500 s `cmp3` 轮：1,503.5 s、7,262,253 draws、4,837 frames、`stage 12 → 13 → 0`、`dropped=0`、`programMisses={}`、GPU 错误 0，`computes={enqueued:6406, drawn:6402}`，`computeReadbackErrors=0`；窗口渐隐到 4324 `0.2% max 1` 后仍仅有 4444 `1.5% max 34`、4564 `1.3% max 39`、4684 `0.6% max 10` 的暗斜线，4804 归零，末帧黑。说明 compute 全量执行后标题/场景画面仍未恢复。关键帧观察轮（frame 4500/4700）确认：窗口与 `9d36ae00` 均为全黑（maxL=0），`9732b800` 仍均匀暗（maxL=51），`96f6b600` 仍有整幅渐变（maxL=191–198），`967eb200`/`96c9b600` 仅在 4500 有暗斜线（maxL=13/15）、4700 归零；读取的全局清屏值在 4500 为 0x0、4700 为 0xff000000，说明此前只用“最后一次全局 ClearColor”做首用清屏，未按命令顺序/附件索引重放。已实现显式 `nvnCommandBufferClearColor/i/ui` 有序捕获（`indexed=3` 包携带 index/mask/rgba + 当时 rtsnap）与重放 `clearColorAttachment`，71 项浏览器门禁通过（16.2 s）。1500 s `cc` 轮：1,504.6 s、6,512,680 draws、5,738 frames、`stage 12 → 13 → 0`、`dropped=0`、`programMisses={}`、GPU 错误 0、`computes={enqueued:6166,drawn:6162}`；渐隐到 5290 `0.1% max 1` 后仍有 5410/5530 `1.2%/1.4% max 26/45`、5650 `0.7% max 21` 暗斜线，末帧黑；`reasons` 新增 `colorClearTarget=3004`。核查发现成功清屏仅主 CB `0x9efe3d0`（serial 41/44，窗口清屏），大量 `ClearColor` 位于 `0x674eca0/0x6646ca0` 且当时 `ncolor=0`（无关/次级 CB，rtsnap 空），被跳过；显式清屏捕获本身未改变最终画面。随后短轮 `mrtobs` 抓到首个多目标绘制：6 个颜色附件均为同一 16×16 guest 纹理 `0xa5745000`（RG11B10 cube, 5 mips）但 `minLayer` 分别 0..5，片元着色器输出 6 个 location；现有 `storageKey`/`targetSlots` 只按底层分配去重，把后 5 层变成 null，导致立方体 6 面只写第 1 面。WebGPU 实验确认同一纹理不同层的同尺寸视图可作为多附件（不同 mip 尺寸非法），且设备已请求 `maxColorAttachmentBytesPerSample=128`。已修复 `targetSlots` 与 render pass 颜色附件按 `view(baseLevel,minLayer,levels,layers)` 去重，新增 `tests/browser/mrt-views.spec.mjs`，72 项浏览器门禁通过（15.3 s）；已启动 1500 s `mrt1500` 轮验证。该缺陷影响立方体环境/反射与多层 MRT 输出，是此前中间目标内容缺失的重要候选。证据 `/tmp/nxweb-20261220-mrtobs.log`、`/tmp/nxweb-20261220-cc-default-1500.{json,log,png}`、`/tmp/nxweb-20261220-cmp3-default-1500.{json,log,png}`、`/tmp/nxweb-20261220-cmpobs.log`。
- [x] **多层 MRT 复验与链路细化**：`mrt1500` 轮 1,503.8 s、7,403,731 draws、6,298 frames、`dropped=0`、`programMisses={}`、GPU 错误 0、`computes={6502/6502}`；渐隐后仍只有暗斜线/黑，标题未恢复。`postfadeB` 观测表明窗口存在周期光球（maxL 250 等）而非单次渐隐；几何 shader（如 `0xa377cbd8`）输出 `[0,1,3]` 到 G-buffer `9732b800/96bab400/96f6b600`，`967eb200` 由后续单目标全屏 pass 写入，最终合成 `0xa538cc08` 只采样 `967eb200`（1280×720 RG11B10）与 `96d8b800`（320×180 RG11B10）；`a4dd*` 系列 pass 采样 cube/2D array 等天空/环境纹理并混入 HDR 目标。证据 `/tmp/nxweb-20261220-mrt1500-default-1500.*`、`/tmp/nxweb-20261220-postfadeB.{log}`、`/tmp/nxweb-20261220-fs967.log`、`/tmp/nxweb-20261220-wkey-default-260.log`。
- [x] **每目标混合状态修复**：检查 `NVNblendState` 低 3 位 `target` 后确认引擎按 target 0..3 依次绑定不同混合状态，旧 HLE 只保留最后一次 `blend_state` 并应用到所有 MRT，导致后续单目标/多目标混合因子错误。已为 `NvnDrawPacket` 追加 8 个 `blend_states`（4,792 → 4,856 字节）、HLE 按 `bw & 7` 存储、worker 解码、`blendFor` 按目标生成状态列表、`gpu-shader.js` 按附件选择对应混合；清理了本轮临时日志（`[ssi]/[ss]/[cskey]/[wkey]/[csdbg]/[csbuf]/[ccall]/[cbcall]/[sbuf*]`）。O1 构建通过，72 项浏览器门禁通过（17.9 s）。`pb` 1500 s 轮：1,507.5 s、6,561,603 draws、6,533 frames、`dropped=0`、`programMisses={}`、GPU 错误 0、`computes={5996/5992}`，峰值窗口 44.4% max 717（略高于 36–37%），但渐隐后 6256/6376/6496 仍仅 `1.3%/0.6%/0.6%` 暗斜线，末帧黑。证据 `/tmp/nxweb-20261220-pb-default-1500.{json,log,png}`。
- [~] **“标题/场景缺失”结论撤回为待验证（用户提示开场过渡）**：此前把光球→黑屏判为标题未渲染过快；实际模拟约 2.5–4 呈现帧/秒，《旷野之息》开场可由蓝白闪光/镜头光晕→暗蓝光带→黑屏（过场语音）→林克苏醒，暗场可持续十余秒以上。1500/2400 s 轮在渐隐后只多观察约 8–16 秒 guest 时间，不足以否定开场过场。镜头证据 `/tmp/nxweb-20261220-long-shot-{1..6}.png`：1=大幅蓝白光斑（99% 非黑，max RGB 145/252/255）、2=暗蓝斜光带（29.5%）、3–5 递减暗光带、6 近黑（max 3）；`timeline-boost.png` 为暗蓝细光带。A 键注入（`[padtest]`/HID `buttons=0x1` 边沿已确认）后 stage 仍 0、末帧黑，但同样只覆盖暗场开始后短时间。已启动 **3600 s 超长轮**（低开销、自动截图/记录窗口读回）在渐隐后继续推进数千 guest 帧，确认是否进入林克苏醒/可操作画面；结果出来前不把开场/标题判为失败。
- [~] **3600 s 超长轮结果（仍待判定）**：7,208 呈现帧、15,382,351 draws；蓝白光斑 4694–5174 → 暗蓝光带 5414–5534 → 5534 后连续 17 次窗口读回（至 7094 帧，约 1,560 呈现帧）均 `0.0%/max 0`，末帧黑；后段绘制量升至约 30k draws/帧仍全黑。未见林克苏醒/可操作画面，但开场过场时长、黑场是否等待音频/输入或淡入层未解除仍未证实；下一步在黑色段检查 G-buffer/scene 内容与过场/淡入状态，并尝试其它按键（非仅 A）。证据 `/tmp/nxweb-20261220-long3600-run.log`、`/tmp/nxweb-20261220-long-shot-{1..6}.png`、`/tmp/nxweb-20261220-long.png`。
- [~] **暂停重放快进验证（ff）**：第一次注入放在 worker 模块末尾（top-level await 之后），定时器已绑定原 `renderFrame`/`scanDraws`，未真正暂停，该轮作废。修正为直接把暂停检查注入函数体并持续 `_nx_nvn_draw_limit(0)`：t=600 s（frame 5081，stage 0、status=loaded）暂停至 750 s，暂停期间 guest draws 1.94 M→5.22 M（+3.28 M）、presents 14,560→14,946（仅 +386，约 16 s guest 时间）、stage 保持 0/status loaded；恢复重放后窗口仍 `0.5% max3` 暗线→0，末帧黑。说明无重放时 guest 仍受呈现/采集节流（约 2.6 presents/s），150 s 墙钟只换来约 16 s guest 时间；已启动更长的 `ff3` 轮（t=420 s 暂停至 1200 s，约 12–13 min guest 时间，再恢复渲染 300 s），继续验证蓝白光→暗光带→黑场→林克苏醒假设。证据 `/tmp/nxweb-20261220-ff2-run.log`、`/tmp/nxweb-20261220-ff.log`。
- [~] **ff3 长暂停结果**：t=420 s（frame 4647、stage 0、status `loaded entry=0x4296c50 cross=7953 unresolved=22`）暂停至 t=1200 s；guest draws 0.75 M→11.55 M、presents 15,156→16,574（+1,418，约 24–47 s guest 时间），stage 始终 0、status 不变；恢复重放后 frame 4694/4814 窗口读回均 `0.0%/max 0`，末帧黑，未出现林克苏醒/可操作画面。说明 1h+ 累计与额外 24–47 s 黑场后仍无场景输出，但尚未排除过场等待输入（A 之外按键）或音频/时序阻塞。已启动 `ff4`：在 frame≥3800 后暂停 720 s 自由推进，同时每秒循环注入 A/X/B/Y/Plus/Minus 按键，恢复后读回/截图，检验“按键推进过场”。证据 `/tmp/nxweb-20261220-ff3-run.log`、`/tmp/nxweb-20261220-ff.log`。
- [~] **ff4 全按键注入结果**：frame 4830 暂停 720 s 自由推进并循环注入 A/X/B/Y/Plus/Minus（日志见 60 条 HID 边沿，`buttons=0x1/0x2/0x4/0x8/0x400/0x800`），guest draws 344,772→9,528,716、presents 14,438→15,850（+1,412，约 24–47 s guest 时间）；`stage=0`、`status=loaded entry=0x4296c50 cross=7953 unresolved=22` 全程不变；恢复后 frame 4877–5128 窗口读回仍 `0.0%/max 0`，末帧黑。未见按键推进过场或林克苏醒。已启动 `ffobs`：快进 400 s 恢复后立即在 +120 帧读回窗口/`967eb200`/`96d8b800`/`9732b800`/`96bab400`/`96f6b600`/`96c9b600` 并列出活跃程序，判断黑场时场景渲染目标是否其实有内容（淡化/合成未解除）还是场景本身为空/阻塞。证据 `/tmp/nxweb-20261220-ff4-run.log`。
- [x] **ffobs 快进后黑场纹理读回**：修正观测输出经 console 实时回传后，frame 4469 暂停 520 s 自由推进并恢复，在 frame 4694 读回：窗口 `da3d000/d1cd000`、`967eb200`、`96d8b800`、`96c9b600`、`9d36ae00` 均 `maxL=0`（全黑）；但 `9732b800` 为均匀 `maxL=52`、`96f6b600` 仍有 `minL=128/maxL=164/avg=152` 的 G-buffer 内容；活跃 190 个程序/2 帧 18,627 次绘制，包含完整 MRT 几何、`967eb200` 单目标全屏 pass（`a538aef0`、`9fb526b0`、`a4dd*`、`9fb5ca40` 等）、`96c9b600`/窗口/合成程序。结论：快进后不是场景完全停止，G-buffer 持续有输出，但最终 HDR `967eb200` 与合成/窗口为零；需继续区分“黑场淡入层仍为 0”与“光照/合成采样 G-buffer 错误”，并保留开场过渡假设（仍未验证到林克苏醒）。证据 `/tmp/nxweb-20261220-ffobs3-run.log`。
- [x] **1200 s 快进 + 全中间纹理读回**：暂停 1200 s（guest draws 至 12.29 M）后恢复，观测 frame 4806：`967eb200` 仅暗斜线 maxL=19、`96d8b800`/`96c9b600`、`9d36ae00`（max1）及窗口近零，但场景中间目标明显非空：`97e5bc00` RG11B10 640×360 `minL=165/maxL=255/avg=206`、`96bab400` sRGB 1280×720 `166..236 avg179`、`96f6b600` `76..139 avg123`、`98180800` R16 `11..152 avg69`、`9732b800` 范围 33..52；`978cbc00` R32F 2..3、`97b23e00` 均匀 51、`9803be00` 局部块 77。结论：场景与多项后处理中间体有明亮/结构化内容，最终 HDR/合成/窗口却被压成 0 或仅斜线；问题位于后处理到最终 HDR/淡入/叠加层（或最后覆盖 pass），不是“没有场景内容”。下一步定位写入 `967eb200` 与 `96c9b600`（斜线来源）的具体全屏 pass/混合/淡入状态并检查 `97e5bc00` 是否有完整场景画面。证据 `/tmp/nxweb-20261220-ffobs5-run.log`、`/tmp/nxweb-20261220-ffobs.log`。
- [x] **全 UBO draw-time 快照捕获（2026-12-22，根因级修复）**：`[udbg]` 在 `nvn_capture_draw` 直接读取绘制时 `stage=1` 的 uniform 数据，证实 `0x9fb57998`（输出 `976eba00` 线性深度）draw-time 前两值为 `f0=4.00002e-06 f1=0.999996`，而 worker/replay 稍后从同一 guest 地址读到 `[0,1,1,249999,...]`；`0xa4ddd7e0`/`0xa4ddbbe0` 的 `stage=1 idx0` 亦在早期读到全 0、后期读到视图矩阵，说明 guest 直接 CPU 写 UBO（不经过 `nvnCommandBufferUpdateUniformBuffer`）在异步重放消费前被后续 pass 覆盖，原有 inline 快照只覆盖 `UpdateUniformBuffer` 绑定。已在 `runtime/src/nvn_hle.c` 新增 `ub_snapshot_locked`：按 `(address,size)` 直接映射 2048 项缓存，draw/dispatch 采集时对无 inline 覆盖的绑定复制页共享不可变版本（未变页复用、变更页新建图像并递增版本），HLE draw 与 compute 两条采集路径均挂接。临时 `[udbg]` 已移除；O1 构建 exit=0；门禁 r0/r1/r2/gpu/r3/r4 6/6 通过（9.0 s），uniform 相关浏览器回归 5/5 通过（1.3 s），原生 `test_nvn_inline`/`test_nvn_uniform_update`/`test_nvn_command_buffers` 3/3 通过（新增 direct-write 快照、旧 sequence 保留与页共享断言）。修复后短轮读回：帧 10495（stage 12）`97e51a00`/`97e44600`/`97c14000` 等输入由全 0 变为 `max=255`，`967eb200`/`98258a00`/`97e5bc00` 为均匀 153、G-buffer 目标为 0；自然 420 s 轮（`?limit=2400000&exp=0`）到 frame 10744 仍为黑/`0.0% max 39`，标题画面尚未恢复。说明该修复解除了 uniform 异步读错的根因，但剩余黑屏链路（例如 `976eba00` 深度输入仍为 0、后续光照/淡入状态）尚未验证。证据 `/tmp/nxweb-20261222-ubsnap-build.log`、`/tmp/nxweb-20261222-ubsnap-gates.log`、`/tmp/nxweb-20261222-ubsnap-uniform-gates.log`、`/tmp/nxweb-20261222-ubsnap-run.log`、`/tmp/nxweb-20261222-timeline2-run.log`、`/tmp/nxweb-20261222-eqtest.log`。
- [x] **同 pass 深度附件作为 float 采样修复（2026-12-22）**：`nvn-replay.js` 的反馈快照循环把 depth 格式描述符也按 `formatBinding` 的 `r16float` 建颜色快照，但源 `targetTexture(device, depthSerial)` 是空 r16float 颜色纹理（真实深度在 `depthKey`），导致同一 render pass 绑定为 `texture_2d<f32>` 的 D32F 附件（`0x9fb57998` 采样 `9642b000`）读到全 0 并输出 `976eba00=0`。已跳过 depth 格式反馈快照，改走 `prepareFloatReads`/`copyToFloat` 的深度浮点副本路径；新增 `tests/browser/depth-resources.spec.mjs` 同 pass 深度采样回归（读回 `[64,0,0,255]`）。门禁+相关 15 项浏览器测试通过（6.3 s）。修复后 stage 0 读回 `976eba00 r32float/r16float` 由 `max=0` 变为 `max=7 avg=3`；`98258a00`/`9803be00`/`97e5bc00`/`967eb200` 仍未恢复（`9803be00` 均匀 77、其余 0），继续查 `a4ddd7e0` 等半分辨率光照 pass 的输出被清零原因。证据 `/tmp/nxweb-20261222-depthfb-run.log`、`/tmp/nxweb-20261222-depthfb-allgates.log`。
- [~] **a4dd 半分辨率光照 depth-equal 实验（2026-12-22，仍待验证）**：全屏 VS `vp_c4_[26][2]`（stage0 snapshot 为 4.0，c1 静态常量 1/255）使 `a4ddd7e0` 输出 z=`4/255≈0.0157`，而其 depth attachment `97aabc00`（depth16unorm 640×360）在重放中首次使用时隐式清为 1.0，`depthFunc=EQUAL`（depthState=13）会拒绝全屏三角。仅在诊断路由把 `a4dd*` 的 equal 改为 always 后，stage 0 读回 `98258a00` 由 0→`max=16 avg=3 nz=63%`、`9803be00` 由均匀 77→`max=51 avg=50`，但 `97e5bc00`/`967eb200` 仍全 0、`976eba00` 仍 `max=7 avg=3`；因此 depth-equal 是 half-res 输出的阻断之一，但非 967eb200 为 0 的唯一原因。未改动正式语义，仍需确认 `97aabc00` 在 guest 侧应被清为何值/由哪个前置 pass 写入，以及 `97e5bc00`/`967eb200` 的后续缺失环节。
- [~] **深度 ID 分层与无隐式清除实验（2026-12-22）**：`[d97new]` 记录共享深度 `0x97aabc00` 的 draw 含 13 个程序：`0xa4ddc7e0/d7e0` z=4、`cbe0/dbe0` z=6、`cfe0/e7e0` z=8、`d3e0/efe0/dfe0?` z=0、`dde?` 等 z=20/22/24，`depthState` 13/17（EQUAL/LEQUAL 写关）；`0x9fb52f00`（depthState=35，ALWAYS 写开，ps `1b7a33a8`）把采样 `9732b800` 与 VS 输出 `vp_c3_[1][2]*255` 按位与编码成 `frag_depth` 写入该深度；其重放顶点缓冲有效（位置 -0.5..1.5、UV 0..2，索引 [0,1,2]）、无 `ClearDepthStencil` 命中 `0x97aabc00`、stage0 stencil/UBO snapshot 与 live z 一致（0/4/6/8/20/22/24）。路由诊断仅把颜色 `loadOp` 与 `depthLoadOp` 首次 clear 改为 `load` 后，`9803be00` 变为 `max=77 avg=45 nz=59%`（部分区保留）、`96bab400/96f6b600` 分布改变、`97e5bc00` 1×1 变 153，但 `98258a00`/`967eb200` 仍为 0；无法确定 9fb52f00 的 `frag_depth` 是否真正落入深度或输入纹理/掩码是否为 0。正式代码未改，`draw-packets.spec.mjs` 仍要求 frame 内首次 clear/后续 load，若要改需补 NVN 目标持久语义回归。
- [~] **9fb52f00 深度 ID 写入参数核对（2026-12-22，仍待验证）**：`9fb52f00` 在约每帧一次绘制（stage0 UBO idx0 地址在 `0xa5bd2200/0xa5bd2300` 间交替），其 VS/PS 顶点缓冲有效（96B、位置 `-0.5..1.5`、UV `0..2`，索引 `[0,2,1]`），`depthState=35`（ALWAYS + 写深度），PS 采样 slot0=`9732b800`（R 约 22、G 约 51）。但 stage0 `vp_c3_[1][2]` 在采集快照与重放 live 均为 `4162871.25`（UBO 前 32B：`[0,0,0,0,4534238,4162871.25,4162871.25,4534121.5]`），`*255` 经 float32 截断后低 8 位为 0，故 `frag_depth = (9732b800.通道 & 0)/255 = 0`，所有像素深度 ID 为 0；依赖 z=4/6/8/20/22/24 的 `a4dd*` 分层 pass 不会通过。该 UBO 值可能来自 GPU/计算写回或错误绑定（尚无法从 guest CPU 内存区分），下一步核对 `9732b800` 目标通道/采样 swizzle 与该 32B UBO 的真实生产者/语义；修正后重测 stage0 并跑长轮。
- [ ] **下一步**：确认 `9fb52f00` 在 stage0 的 `vp_c3_[1][2]` 值与 `9732b800` 通道/掩码（前 32B UBO 与采样结果），核查 `frag_depth` 写入与 `a4dd*` 深度相等消费；追查 `97e5bc00`/`98258a00`/`967eb200` 为 0 的剩余链路，并在修复后构建上重跑长轮/截图验证标题画面或林克苏醒。
- [ ] **下一步**：等待 compute 1500 s 轮；继续核对 `cp_s8_`~`cp_s10_` 未绑定槽、47 个未执行 dispatch 的去向与渲染结果，继续向标题画面/可玩推进。

## 继续执行 — 2026-12-19（窗口裁剪、大帧连续性与着色器就绪）

- [x] **核对现场**。此前 600 s 轮最终重放 4,624 帧、1,789,490 次绘制，采样结束时丢 331 包，最终丢 465 包，队列仍有 8,192 包。程序缺失 958 次，其中未注册 487 次、未编译 471 次，未出现 uncached。三个旧轮次（600、s13b、s13c）的高亮窗口读回都在 stage 12 后回到 0/task 6 时出现。600 轮有 Demo102_0 请求命中记录，不能单凭请求确定画面内容。见 `/tmp/nxweb-20261219-c3-default-{600,s13b,s13c}.{json,log}`。
- [x] **窗口裁剪**。旧日志第 21031 行显示 nvnWindowSetCrop 未实现。窗口独立保存裁剪区域，提交时发布，WebGPU 仅在显示时裁剪，避免线性采样混入边缘填充。原生测试覆盖默认、无效参数、跨窗口及提交时机，浏览器验证非零原点放大后的四角像素及恢复全幅。O1 增量链接通过，复用 136 个对象。见 `/tmp/nx-crop-{native,build,green}.log`。
- [x] **大帧与编译时序**。满队列只有一帧时，先提交一半，保留附件内容和未结束的帧，等帧边界到达再显示。8,657 包回归验证顺序与下一帧首包。遇到未就绪程序时先同步着色器登记，已登记且正在编译的阶段对每批最多等待 250 ms。真正缺失和失败仍按原逻辑计数。三项新增浏览器用例均先失败后通过。见 `/tmp/nx-crop-browser-red.log`、`/tmp/nx-ready-red.log`、`/tmp/nx-crop-gates.log`。
- [x] **660 s 默认轮**。开启窗口、连续性、尺寸、加载、60 s 停滞检测和分段截图，实际 662.824 s，stage 12/task 6 → 0/task 6，未采到 13。2,531,933 次绘制、5,154 个重放帧，跟踪的合成绘制 422/422。128 次分段提交、128 次采集等待，无采集覆盖、重放丢包、等待超时、GPU 错误和 noProgram。600–660 s 游戏提交 19,079 → 19,133，约 0.9 次/秒。见 `/tmp/nx-crop-scene-default.{json,log,progress.jsonl}`。日志 20969、21009 行确认 1920×1080 上的 (0,0,1280,720) 裁剪，第 358295 行首次分段。
- [x] **修正窗口检查**。270 s 蓝白光效已居中，右侧和下方黑边消失。525–555 s 可见点线图案，630–660 s 画布全黑。旧断言通过，但最后配对的窗口读回只到重放帧 4802，之后的常规读回缺写入者信息。现只限制额外采样次数，常规采样始终记录写入者。启用 `NXWEB_SCENE_REQUIRE_WINDOW_PROGRESS=1` 时还检查最终 PNG，排除页面边框。用新逻辑复查 34 张截图，末帧非黑像素 0，故本轮窗口未通过。证据 `/tmp/nx-crop-screen-check.log`、`/tmp/nx-crop-scene-default-{270036,540038,660044}.png`。
- [x] **组合纹理高位槽**。660 s 轮 2,961 次纹理未绑定，首例为片元 cube 槽 16（日志 140058 行）。着色器反射组合表范围 0x20..0x11f，32 个槽，本地清单中槽 16/17/18 各有 209/30/1 条。采集和解码保留原偏移，在包尾追加 16–31 号槽的句柄与快照，包长 3,192 → 4,344。原生覆盖跨界批量绑定、单独绑定、解绑与快照，浏览器覆盖高位句柄、最后槽和截断包。O1 重建，13 项原生测试和 71 项浏览器测试通过。见 `/tmp/nx-high-{native,red,build,gates,runtime}.log`。
- [x] **720 s 默认轮**。开启分段截图、窗口进度、绘制连续性及加载检查，实际 722.827 s，stage 12 → 13 → 0/task 6。片元槽 16 首次采到 serial 358（guest frame 18679），未绑定纹理和默认纹理替代均从 2,961 降至 0。2,804,955 次绘制、5,378 个重放帧，合成 436/436，分段提交和采集等待各 175 次，结束时仍有 4,096 包待处理。采集覆盖、队列丢包、GPU 错误、noProgram、编译等待超时均为 0。证据 `/tmp/nx-high-scene-default.{json,log,progress.jsonl}`，日志第 136273、354975 行。
- [ ] **R6/G3 仍未通过**。新检查正确报末帧全黑。285–525 s 全幅蓝白光逐渐淡出，555–585 s 出现点线，600–630 s 亮度极低。第 67 个窗口采样（日志 379694、379756 行，重放 5348、guest 19520）有一次窗口绘制，但原始窗口纹理已全黑，最终 PNG 也全黑。末分钟游戏提交 19,491 → 19,547，约 0.93 次/秒。见 `/tmp/nx-high-run.log`、`/tmp/nx-high-scene-default{,-300047,-570060}.png`。下一步按分段帧边界追踪最终合成输入及曝光，区分过场淡出与场景缺失。独立检查 1,083 次 uniform 未绑定，六个采样程序均缺顶点槽 2（已有 0、1、3、10，日志 140447–140452 行），尚无证据表明它导致末帧黑屏。

## 继续执行 — 2026-12-19 续（全量着色器缓存与标题过渡渐隐）

- [x] **全量翻译 inventory 缺失着色器**：`translate_wgsl.py` 批量把剩余 9,631 个库存着色器全部翻译并入 manifest（10,168 → 19,755，约 114 s，末尾 `failed 54`）。此后 420 s 严格轮 `shader-cache: miss=0`、`missing shader variant` 为空；`reasons={noProgram:553, pipelineBudget:436}`，`programMisses={incomplete:66, unregistered:487}`，GPU 错误 0。
- [x] **600 s 长轮（严格门禁通过）**：603.608 s，1,789,490 draws、4,624 frames，`stage 11 → 12 → 0`，GPU 错误 0，`uniforms.unbound=1083`，`dropped=465`（连续性要求未开启；需处理新的重放队列丢弃）。窗口读回首次出现连续渐变：frame 4083 36.6% max 719 → 4203 29.4% max 670 → 4323 24.9% max 637 → 4443 9.3% max 223 → 4563 1.8% max 277，随后趋黑；判定为过渡发光/渐隐而非完整标题，仍未验收。证据 `/tmp/nxweb-20261219-c3-default-600.{json,log,png,progress.jsonl}`。
- [x] **晚期帧绘制构成**：对 window 非黑帧（frame 4284/4292）观测：单帧约 3,200–4,000 draws、121–148 个 program，主要写入 6 槽 MRT `0x9732b800,0x96bab400,0x96f6b600,0x967eb200` 等；主链 `967eb200`（RG11B10，径向发光）→ `9d36ae00`（RGB10A2，合成）→ 窗口；另有 0x96c9b600（RGBA16F）等中间体。证据 `/tmp/nxweb-20261219-late2.log`。
- [x] **780 s / 900 s 复验**：780 s 轮 786.645 s、2,519,782 draws、4,595 frames、`stage 12 → 13 → 0`、`gpuErrors=0`、`dropped=0`、`programMisses={}`（全部程序阶段/编译就绪，`reasons` 仅剩 `pipelineBudget=654`）；窗口由 frame 3961 `36.9% max 731` 渐隐到 4561 `0.0% max 1`，后段每帧约 7,000–9,000 draws。900 s 轮 904.752 s、3,497,452 draws、4,833 frames、`dropped=0`、`programMisses={}`；frame 4562 仍 `1.7% max 318`、4682 `0.3% max 1`、4802 `0.0% max 0`，终帧截图仍黑，标题尚未出现。证据 `/tmp/nxweb-20261219-c3-default-{780,900}.{json,log,png,progress.jsonl}`。600 s 轮的 `dropped=465` 在 780/900 s 轮未复现（0），继续观察。
- [x] **1200 s 轮出现渐隐后的新画面**：1204.2 s，4,915,247 draws、4,617 frames，`stage 11 → 12 → 0`，`dropped=0`、`programMisses={}`、GPU 错误 0，仅 `pipelineBudget=468`。窗口渐隐到 frame 4323 `0.0% max 0` 后，frame 4443 出现 `1.3% max 44`、4563 `0.7% max 53` 的新微弱内容；终帧截图 `/tmp/nxweb-20261220-c3-default-1200.png` 为黑底上一道暗蓝斜线（较黑图 4.4 KiB 增至 15.5 KiB），亮度较前一采样上升，判断为标题/新场景刚开始淡入，尚未形成可识别画面。严格轮在该轮因 `presentRows` 为空断言失败（非 GPU/绘制错误，需单独核对）。证据 `/tmp/nxweb-20261220-c3-default-1200.{json,log,png}`、`/tmp/nxweb-20261220-1200-run.log`。
- [x] **1500 s 轮**：1503.8 s，6,741,279 draws、5,195 frames，`stage 12 → 13 → 0`，`dropped=0`、`programMisses={}`、GPU 错误 0，仅 `pipelineBudget=497`；后段约 18 frames/30 s、17 万 draws/30 s（约 9,400 draws/帧）。窗口 frame 4084 `36.9% max 732` 渐隐至 4564 `1.8% max 302`、4804 `0.0% max 0`；随后 4924 `0.3% max 1`、5044 `0.6% max 3`、5164 `0.0% max 0`，末帧截图 `/tmp/nxweb-20261220-c3-default-1500.png` 仍为纯黑（4.4 KiB）。未开启 `REQUIRE_PRESENT` 时本轮通过；1200 s 轮的 `presentRows` 为空疑与长轮末尾证据行裁剪/present 采样窗口有关，待核。证据 `/tmp/nxweb-20261220-c3-default-1500.{json,log,png,progress.jsonl}`。
- [x] **中间纹理读回（观察轮 frame 4600）**：窗口 rgba8 max 亮度仅 1/255，`9d36ae00`（RGB10A2 合成）为同一条暗斜线（maxL=1）；`967eb200`（RG11B10）与 `96c9b600`（RGBA16F 640×360）均为同一暗斜线（maxL=23/24）；`9732b800`（RGBA8）几乎均匀暗（maxL=51），`96f6b600` 仅左侧窄条与主体均匀暗（maxL=134），`96d8b800`（320×180）全 0。核心场景绘制已执行（9k draws/帧）但进入最终颜色的只有一条斜线/极暗内容。该观察轮在浏览器 1500 s 限制内到 frame 4778，`lateasym` 只触发 4600 一档；窗口读回在 4736–4756 出现 `0.4–0.8% max 3`，4760 后归零。证据 `/tmp/nxweb-20261220-lateasym.{log,json,png}`。
- [ ] **下一步**：已启动 2400 s 长轮继续越过淡入/暗场景阶段，确认最终是否显示标题/场景；同时需解释 9k draws/帧主要进入哪些 MRT、为何只有斜线进入合成颜色，并核对 `presentRows` 为空。

## 继续执行 — 2026-12-19（缺失着色器补齐与窗口首次可见内容）

- [x] **缺失变体补齐**：根据 `noProgram` 样本把 20 个不在缓存中的键（12 个 + 8 个 `vs/ps/cs`，全部在本地 inventory 命中）用 `translate_wgsl.py` 离线翻译成功，manifest 10047 → 10095（WGSL 10095）。翻译后 300 s 轮 `uncached=0`（此前 1093），`noProgram` 由 1670 降至 576，窗口与 GPU 错误仍 0。
- [x] **着色器环扩容**：`NVN_SHADER_KEYS` 8192 → 65536（4 MiB 宿主静态环），O1 增量链接通过；短轮仍有少量早期 `unregistered`（例如 SetShaders 调用已在同轮 `[ss]` 出现而首帧先绘制），以及长轮 stage 13 后出现 38 个新的 `uncached`，列入后续核对。
- [x] **窗口首次真实内容（待进一步核对标题）**：统一在 66 项非诊断门禁通过（15.7 s）与 `b01614accdb211f1` 构建上，400 s 默认轮达到 `frames=4208/draws=773324`，`stage 12 → 13 → 0`，`gpuErrors=0`。干净态窗口读回首次出现高占比非黑：frame 4081 `non-black 37.2% max 746`、frame 4201 `non-black 34.1% max 672`，截图 `/tmp/nxweb-20261219-title-{0,1}.png` 为左上方 1280×720 区域的蓝白发光球（右/下大片黑，疑似 viewport/场景阶段，不是标题/大高原验收）。证据 `/tmp/nxweb-20261219-title.log`、`/tmp/nxweb-20261219-shot-run3.log`。此前 300 s 严格轮因重放只到 3489 帧，窗口采样全 0。
- [ ] **下一步**：核对窗口蓝白球对应的 guest 阶段（stage 12/13）与内容来源、1280×720 viewport 写入 1920×1080 目标的关系及右侧黑色区域；排查长轮新出现的 38 个 `uncached` 与 1046 个 `unregistered`；随后继续标题画面/可玩目标。工作树保留并行会话及本会话的大量未提交已验证改动，需后续按归属整理提交。

## 继续执行 — 2026-12-19（顶点格式、min/max 混合与缺失程序分类）

- [x] **重建验证最新源码**：`nvn_hle.c` 的 `nvnMemoryPoolGetBufferAddress` 改动晚于上一构建，重新 O1 构建（`b01614accdb211f1`）后严格轮暴露两类新失败：8 次 `vertexConversion`/`buffers` 与 1 次 blend `pipelineError`。
- [x] **RG16 顶点格式**：`VERTEX_FMT` 缺少 `0x12`（RG16 归一化，参考 `vfmt` 为 `UShort2Normalized`），导致 location 回退成猜测布局并把源 stride 24 误算为 144、顶点源越界 5856 字节。补齐 `0x0e/0x12/0x13/0x26/0x2b`（snorm/unorm 8/16 通道）后，plan 得到 `sourceStride=24/sourceNeed=24`，最大索引 243 需要 5856 字节与绑定完全一致。
- [x] **min/max 混合**：WebGPU 要求 min/max 方程因子必须为 One，NVN 忽略因子。`gpu-shader.js` 对 min/max 颜色与 alpha 方程强制 One；新增 `tests/browser/blend-ops.spec.mjs`（两次绘制验证 max 结果 `[191,64,0,255]` 且无校验错误）。66 项非诊断门禁通过（21.2 s）。
- [x] **缺失程序分类**：实现 `programMisses`（unregistered/incomplete/uncached/uncompiled/unpaired）并随快照输出。300 s 严格轮通过：304.044 s，stage 12 → 0 / task 6，425,368 draws、3,489 frames，`dropped=0`，`bc4Writes=63`、`norm16Copies=205`，GPU 错误 0；`reasons={noProgram:1670, pipelineBudget:381}`，`programMisses={unregistered:577, uncached:1093}`。窗口 29 次读回中仅 frame 3005 一次 max=39，其余全黑，标题仍未验收。见 `/tmp/nxweb-20261219-{c3-default-miss.*,miss-run.log,blendfix-gates.log,gates.log}`。
- [ ] **下一步**：处理 1,093 次 uncached（两阶段键已知但 manifest 缺变体）与 577 次 unregistered（程序无阶段键）；并继续按既定项验证窗口 `max=39` 来源与 HDR 合成输入。

## 继续执行 — 2026-12-18（窗口读回、绘制队列和归一化纹理）

- [x] **核对基线**。构建 `b01614accdb211f1` 已通过 59 项浏览器测试。原 300 s 默认轮到 stage 12 → 13 → 0，628,642 次绘制，窗口第 4,237 帧有 6.1% 非黑像素，RGB 和峰值仅 27/765，重放丢弃 9,707 包。另一次窗口测试只留下空进度文件。见 `/tmp/nxweb-perm-scene-default.{json,log,png}`。
- [x] **并发编译**。同批最多编译 8 种新布局，重复布局共用请求，按原顺序绘制和重试。两项新增回归先失败再通过。61 项浏览器门禁通过。启用窗口检查的 300 s 默认轮有 15/46 次非黑读回，最后一次占 6.4%，RGB 和峰值 23/765。采集环覆盖 0，重放仍丢弃 18,256 包，150 s 采样时已全部发生。单靠并发编译未消除积压。见 `/tmp/nxweb-concurrent-{gates,run}.log` 和 `/tmp/nxweb-concurrent-scene-default.json`。
- [x] **采集限流**。采集端按环形缓冲区和重放队列的剩余空间预留槽位，扣除可能重试的整批包。等待前释放对象锁，1 s 超时后记录并恢复采集。禁用重放或开启诊断暂停时不启用限流。严格轮新增 `NXWEB_SCENE_REQUIRE_DRAW_CONTINUITY=1`，检查反馈已启用、采集无覆盖、队列无丢弃、无超时。
- [x] **RGBA16_UNORM**。原生附件保留 16 位归一化写入。按消费 pass 复制到可过滤的 RGBA32F，支持具备两项能力的二维纹理及其分层视图。实测相邻红色码值 32768/32769 可区分，绿色线性插值为 128/255，越界分量钳制正确。两条新增回归先失败后通过，O1 复用 136 个对象并重新链接，浏览器 63/63。见 `/tmp/nxweb-flow-{red,build,gates}.log`。
- [x] **压力测试**。20 帧各 5,303 包，编译期间继续请求采集，200 次重试、406 次无可用槽位，106,060 包按序各提交一次，保留下一帧首包。提取实际 Wasm 锁和等待函数，用两个线程验证等待期间可取得对象锁、增加额度后唤醒、约 1,001 ms 无响应后恢复采集。见 `/tmp/nxweb-flow-{burst,atomics}.log`。
- [x] **原生测试**。独立测试桩与运行时诊断函数重复定义，RomFS 夹具还缺少扫描函数。仅给测试桩使用弱符号，生产实现优先。运行时 13/13，五组差分 3,685/3,685。见 `/tmp/nxweb-flow-runtime2.log`、`/tmp/nxweb-flow-test_*.log`。
- [x] **窗口与连续性复验**。默认 exp=0，300 s，停滞阈值 60 s，开启窗口、队列、尺寸及加载进度检查，耗时 302.681 s，全部通过。采样到 stage 12/task 6 → stage 0/task 6，未采到 13。548,044 次绘制、3,830 个重放帧，跟踪的合成程序 112/112，采集覆盖、重放丢弃、GPU 错误、管线错误均为 0。实际等待次数为 0，不能将本轮无丢包单独归因于限流。归一化复制 206 次，fmt2a 失败 0。见 `/tmp/nxweb-flow-run.log`、`/tmp/nxweb-flow-scene-default.{json,log,png,progress.jsonl}`。
- [ ] **R6/G3 未通过**。42 次窗口读回中 15 次非黑，第 3,830 帧仅 6.2% 非黑且 RGB 和峰值 24/765，截图接近全黑。最后 30 s 的 guest presents 从 14,422 增至 14,450，不作为可玩帧率。下一步跟踪合成前的 HDR 输入与曝光，核对 28 个缺失着色器键前缀（本地未找到匹配 SPV，不能解释全部 3,311 次 noProgram），并将现有 BC4 体纹理块回拷夹具接入重放。剩余 63 次 renderTarget 均为 0x49，首例为 32³ 六级 mip、0x2c 整数视图。

## 继续执行 — 2026-12-18（碰撞计算与大帧重放）

- [x] **区分慢帧与停帧**：旧构建 280 s 只读观察轮进入 stage 12 后转回 stage 0。145–280 s 的 68 次 tid=30 采样均在 `0x437eb3c`，未重现此前的碰撞任务驻留，不能断言该线程是唯一原因。重放帧 3965 → 4085 间，窗口写入者的 guest frame 从 16417 增至 16531，绘制序号从 139071 增至 398245。第 4085 帧窗口、合成、RG11B10 均全黑，后者的写入程序已从 `95a5a068` 变为 `95b30f68`，需区分两个阶段。见 `/tmp/nxweb-late1.{log,json}`。
- [x] **碰撞路径上的指令错误**：`0x30c613c` 原地 ZIP1 写坏输入第 2 个元素，`0x30c7a28` REV64 按字节反转而非按 32 位元素交换，`0x30c9efc` FADDP 在第二次求和前覆盖第一个输入。修复排列和浮点成对运算写回、短 EXT 拼接边界、MOVI 元素宽度和移位。3 项新增用例先失败，修复后含另外 2 项边界测试共 13/13，五组差分共 3,685 项通过。171 种指令组合共 43,776 组与 Unicorn 一致（浮点使用有限值）。见 `/tmp/nxweb-perm-{red,test}.log`、`/tmp/nxweb-perm-wide.py`。
- [x] **重放丢包**：旧构建 280 s 重放队列丢弃 31,752 包。5,300 包的合成测试帧加下一轮 2,048 包采集会挤掉前 3,252 包。队列上限提高至 8,192，回归验证全部按序绘制，保留下一帧。采集覆盖和重放丢包分开计数。晚期诊断每新增 32,768 次绘制可触发一次额外的窗口读回，总窗口诊断样本受限。见 `/tmp/nxweb-queue-{red,green}.log`。

## 继续执行 — 2026-12-18（Havok 端点越界与 NEON 查表）

- [x] **修正故障归因**：12 月 17 日故障快照中，`0x3041c1c..0x3041d1c` 每轮读取 16 位端点，再以无符号条件与 `w22=0x1feb9` 比较。任何 16 位值都小于该上界，循环无法正常结束，`w28` 已增至 `0x280`。越界后读到奇数记录值才会走 `0x3041bc0`，不能据此判定 `this+0xf8=0` 异常。调用者 `0x3043100..0x3043148` 把 32 位坐标右移 15 位生成端点，上下界 `0x10144/0x1feb9` 均超出 16 位。证据见 `/tmp/nxweb-20261217-c3-default-havok.log:140659–140665` 和返回链 `0x304314c ← 0x30e0fbc ← 0x30a18b4`。
- [x] **修复上游坐标计算**：`0x30a17cc..0x30a1810` 用双表 TBL 解包偏移，再用 USHL 缩放。旧生成物把第二个表寄存器当索引，且原地查表会覆盖后续输入。现按末操作数索引 1–4 个表，延迟写回，USHL/SSHL 按低字节有符号移位，处理超宽计数。未修改 guest 状态或强行截断端点。
- [x] **指令验证**：双表和移位用例先失败后通过，另覆盖 8B 原地反序与越界索引。共享原生测试桩后，5 组差分测试全部通过（19 + 2501 + 20 + 1132 + 6）。以本地实际两组索引常量和 1,024 组随机输入比较 `0x30a17cc..0x30a17e0`，V0–V7 与 Unicorn 全部一致。证据见 `/tmp/nxweb-shift-test_*.log`、`/tmp/nxweb-shift-oracle.py`。
- [x] **第一版实跑**：`ea1408bcf569f523` 全量 O1、57 项浏览器测试通过。两轮默认场景均进入 stage 12，均未复现 `0x3041c08`，但在 167.45 s、181.07 s 中止，窗口最后读回分别为第 3844、3968 帧，全黑。第一轮 `0x3023358` 和 `0x3040f24` 同时读到无效对象指针 `0xffffffff`，前者由 `[0xb6b82e90]` 取得。第二轮 stage 12/task 6 → stage 0/task 6 后 `0x3087238` 虚调用目标无效，索引 `x25=0x66e0`。两轮均经过 `0x309e170 → 0x2ffdae0` 碰撞对处理，分支分别为 `0x2ffdedc`、`0x2ffdd18`。证据见 `/tmp/nxweb-shift-{scene,retry}-default.{log,json}`。
- [x] **端点比较**：`0x3041c3c/44` 的原地 USHLL 每组应扩宽 4 个半字，旧输出只写 2 个并破坏第二个输入。改为先保存源寄存器，按目的通道数扩宽，支持上半区和有符号扩展。新增两条回归先失败后通过。5 组差分共 3,680 项通过，36 种扩宽形式的 9,216 组输入与 Unicorn 一致，`0x3041c3c..0x3041c70` 除掩码加载外的寄存器计算另通过 1,024 组对照。见 `/tmp/nxweb-widen-{red,test}.log`、`/tmp/nxweb-widen-{wide,loop}.py`。
- [x] **第二版构建与管线定位**：`cbdc3115b01cc79f`，O1 编译 136/136，浏览器 57/57。默认严格轮到 stage 12/task 6，第 167.612 秒因 9 次 pipelineError 提前停止，3,937 帧、222,092 次绘制、8 条窗口身份检查，GPU 错误计数 0，最后窗口读回仍全黑。两种报错均为 location 6 的 Uint8x2/Uint8x4 与 WGSL 浮点输入不匹配。见 `/tmp/nxweb-widen-scene-default.{log,json}`。
- [x] **顶点索引**：本地着色器样本 `b9733272` 对 location 6 的分量做 `bitcast<i32>` 再乘 48。按管线的实际字节格式调整顶点入口，保留原始整数位，不改同编号的着色器输出。新增像素回读分别为 [7,254,0,255] 和 [7,254,129,255]，浏览器 58/58 通过。见 `/tmp/nxweb-byte-gates.log`。
- [x] **BC4 体纹理**：顶点修复后 216.055 s、439,074 次绘制，管线错误归零，因设备未启用 BC sliced 3D 触发 18 次 GPU 错误。改为设备支持时同时申请两项 BC 能力，体纹理测试复用游戏设备创建流程。58/58 通过，含末级 mip 回读。见 `/tmp/nxweb-byte-scene-default.json`、`/tmp/nxweb-bc3d-gates.log`。
- [x] **当前基线**：默认 300 s 严格轮耗时 302.076 s，stage 12/task 6 → stage 0/task 6，321,448 次绘制、4,060 个重放帧、8 条窗口身份检查，GPU 和管线错误均为 0。最后窗口读回第 3962 帧仍全黑。195 s 起 presents=14,565 不再增长，210 s 起 guest draws=351,198 也冻结。默认测试通过不代表连续出帧。可选停滞检测已排除 CPU 步数，按 60 s 阈值回放本轮数据于 270.059 s 报停，尚未开启该选项实时复跑。见 `/tmp/nxweb-bc3d-scene-default.{log,json,png,progress.jsonl}`。
- [ ] **下一步**：对 tid=30 的碰撞过滤任务记录输入范围和完成计数。末段多次采到 `0x30c5xxx/0x30c9xxx/0x30dcxxx`，最终返回地址 `0x30d8f48` 所在函数带 `getCollisionFilterInfo` 标记，尚未证明死循环或因果关系。独立追踪 stage 12 → 0 前后窗口输入，按提交采样。标题画面及大高原均未验收。

## 继续执行 — 2026-12-17（stage 12 上游全黑与 0xff 野调用）

- [x] **300 s 严格轮通过**：302.923 s，stage 12/task 6，220,944 draws、3,038 frames；GPU 错误、未绑定 uniform、上传失败均为 0；8 条窗口身份检查通过，窗口仍 0.0% max 0。合成器计数 `compositor {enqueued:47, drawn:46}`；队列 `dropped=8436`（maxBatch 4095、oversized 57），说明合成 pass 基本都进入了绘制，没有被丢弃。证据 `/tmp/nxweb-20261216-c3-default-tlsobj.{log,json}`。
- [x] **逐级读回（replay frame 3001，guest frame 15242）**：窗口 95a08128 → 合成 a538cc08（rt serial 1309，输入 0x967eb200 / 0x96d8b800）→ 0x967eb200 由 95a5a068 采样（1×1 RGBA32F a5b91480 + 128² BC3 4c308e00）→ a5b91480 由 95a4d920 的 MRT 输出、采样 9642b000（1280×720 r16float）→ 9642b000 读回 nz=0。整条链在 stage 12 早期全部为 0；此前出现过非零 14962 像素的采样属于更晚的 replay 帧（>4300），当前机器高负载下 300 s 只到 ~3038 帧。观察器已支持 r16float 读回。证据 `/tmp/nxweb-20261215-chain2.log`。
- [x] **0xff 野调用族**：stage 12 后约 frame 3000–3100 连续出现三处故障：`0x3040f34`（`[[x27]+0x70]=0xffffffffffffffff`）、`0x2ed479c`（TLS 值对象 `+0x58` 的 `[0]=0xffff0030`）、`0x44cb958`（`__memcpy_device` 目的地址 `base + (w9-1)<<8`，容器计数 `w9=0` 下溢成 -256）。全部位于同一子系统 `0x2ed4xxx/0x2ed5xxx`，0xffff 形态与“零计数减一后按有符号下标取址”一致，指向共享容器/状态的瞬时不一致（与 A17 并发类一致，待验证是否 HLE 同步语义缺口）。证据 `/tmp/nxweb-20261216-c3-default-x27c.log:128494–128503`、`x27d.log:128068–128075`、`/tmp/nxweb-20261215-chain2.log:125530–125533`。
- [ ] **下一步**：①给 0x2ed5ad0 前的容器写入与读取加只读 ring（w9 计数、x26 基址、tid/pc），确认谁把它清零/未初始化；②在故障前增加读回采样频率，确认 replay 帧 4000+ 后上游是否转为非零（机器降载后跑 600 s）。

## 继续执行 — 2026-12-17（Havok 字符串映射与 stage 12 停滞）

- [x] **长轮停滞定位**：480 s 严格轮在 200 s 后不再新增绘制（draws 215,294、frames 3,070 冻结，watchdog steps 继续增长）。结束时线程快照：主线程在 SDK 条件等待（`pc=0x437eb2c`），`tid=21`（thread 19）位于 Havok 字符串映射函数 `0x304193c` 内循环（`pc=0x3041c20..0x3041d1c`、`x0=0xed1ef60`），即 stage 12 加载收尾的 Havok 任务未完成导致画面停帧。
- [x] **对象字段**：`0x304193c` 的 `this=0xed1ef60`（`[sp+0x10]`），`this+0xf8`（字符串映射池基址）为 0，`this+0xe8=0x200000000b4`；记录字段里的 bit0 标记指针（0x36b30e9）按“相对池偏移”掩码后落到静态字符串表 `0x36b30e8`。该函数由 `0x3043084`/`0x3043148`/`0x3049ce4` 等 Havok 生成循环调用，属 `hkaiNavMesh` 构建路径。
- [x] **池字段写入追踪**：对 `0xed1f058`（`this+0xf8`）开物理写历史（`traceWrites=1`，范围 `0xed10000–0xed1ffff`），整轮只有一条写入：`pc=0x3043444`、主线程 tid=1、`str xzr,[x19,#0xf8]`、值 0，发生在启动早期（与 `nn::os` 线程创建交错）。这是 `0x3043170` 构造/初始化函数内的显式清零；随后 `cbz w27, 0x3043570` 在 `w27==0` 时跳过后续填充/池初始化分支，之后整轮再无对 `0xed1f058` 的写入。
- [x] **构造参数推导**：`0x3043170` 以 `w22=arg3` 计算 `w25=1<<w22`、`w27=w25-1`，写入 `+0xf0/+0xf4`；`str xzr,[+0xf8]` 后 `cbz w27` 跳过池初始化分支。本对象构造时 arg3=0 ⇒ 容量 0、池不分配（非随机破坏）。调用链：`0x3049e04`（经 TLS 分配器虚调用取得 `x0`，将原 `x0/x1/x2` 移到 `x1/x2/x3`）→ `0x3043170`；即 `this` 实际上由 TLS 分配器虚方法返回，需核对 `x0` 来源与该对象类型是否匹配。
- [x] **构造调用探针**：全量 relift `841ff3daa96713f7`；运行中仅两次构造（启动阶段 st=0、tid=1、lr=0x3078bcc），分别建 `0xed1ef60` 与 `0xed1f5a0`，两次 `x2=0`。该轮无故障通过。构造函数以 `arg3=0` 得 `w25=1<<0=1`、`w27=0`，`cbz w27` 跳过 `(w27*24)` 字节的桶数组分配（`0x3043464 mul w1,w27,#0x18; 0x3043468 bl 0x2ec5c28(alloc)`），故 `+0xf8` 保持 0。
- [x] **参数来源**：函数 `0x30788b4` 中 `0x3078adc..0x3078af0` 执行 `memcpy(sp+0x2a0, x21+0x80, 0x7d)`，随后 `0x3078b98 ldr w2,[sp,#0x2a0]` 送入 `x19+0x420` 并传给包装器；`x21` 为该函数第二参数（输入结构体指针）。即 `arg3` 直接来自输入结构 `[x21+0x80]` 的首字，该值为 0。
- [x] **调用来源**：实际函数入口为 `0x3078894`（`0x30788b4` 只是 prologue 之后），唯一直接调用点 `0x2c9ef44` 位于 `fn_main_1c9ea60`；调用前 `x0` 来自虚调用返回值（`x1=0x440, x2=0x10`），`x1=sp+0x40` 为调用者栈上结构，`x2=0x13350a8`。该栈结构先经 `x0=sp+0x40, x1=6` 调用 `0x30962c4`，随后写 `sp+0x50`（16 字节）、`sp+0x90`、`sp+0x68`、`sp+0x130`、`sp+0xc4` 等字段；结构偏移 `+0x80`（即 `sp+0xc0` 首字）在调用点附近无 `sp` 相对写入，可能由 `0x30962c4` 经指针填充或读取了未初始化栈槽。证据 `part_0069.c:64634-65408`。
- [x] **字段写入核对**：`0x30962c4` 的 lifted 代码只写结构偏移 `0x88/0x8c（st64 0x8c）/0x00/0x24/0xd0/0xd4` 等（连同后续子指针偏移），不写 `+0x80`；`fn_main_1c9ea60` 全函数（capstone 扫描所有 sp 相对存储）对 `sp+0xb0..0xd0` 只有 `0x2c9ef18 strb w22,[sp,#0xc4]`，从未写 `sp+0xc0` 首字。即本路径下传入的 `[x21+0x80]` 未被显式赋值（guest 栈初始为零，得 0）。
- [x] **后续调用**：`0x30962c4` 唯一调用点即上述 `0x2c9ef04`，调用后以 `x0=struct+0x50, x1=0` 调用 `0x2ec98e4`（该函数先经 TLS 取分配器再走 `0x2ec5c6c` 等），未见向 `struct+0x80` 的明显赋值；此子对象初始化路径是否覆盖 `+0x80` 仍未确认。
- [x] **运行时字段验证**：探针 `[hkarg-pre]`/`[hkarg-post]`/`[hkarg-call]` 显示 `0x30962c4` 调用前后 `sp+0xc0`（struct+0x80）均为 0，邻近 `struct+0x84=2`；调用 `0x3078894` 时 `x1=0x9ef5420`、`x2=0x13350a8`、`[x1+0x80]=0`，两次构造（`x0=0xa96c8720`/`0xa96caa20`）一致。即 `(0,2)` 是该结构的默认值组合，字段从未被写入为 0 之外的值。证据 `/tmp/nxweb-20261218-c3-default-hkarg.log:11831–11859`。
- [x] **`+0xb0` 写入来源**：写历史显示 `+0xb0`（映射记录数组指针）先被构造清零，随后由 `0x2ec661c`（hkArray/动态数组扩容助手）经 `memcpy` 后写入新缓冲区指针 `0xeca8ce0`（`pc=0x2ec66a4, str x21,[x19]`）；`+0xf8` 在整个运行中始终只有构造时那一次写 0。即数组侧正常扩容，桶池侧从未分配。
- [ ] **下一步**：确认该映射为何以 `bits=0` 构造仍会进入 `+0x3041bc0` 的池偏移分支——它查到的记录（record+0x10=0x36b30e9）来自 `hkArray` 记录数组，可能是指向静态字符串表的带标签指针，而该分支按“池偏移”解析；核对 `0x304193c` 该分支的基址语义（`[this+0xf8]` 是否应为该映射所属对象的其他基址，或 `this` 传错）。

## 继续执行 — 2026-12-17（深度附件按浮点纹理采样）

- [x] **链上根因**：`95a4d920`（VS `590001db`，绑定 `texture_2d<f32>`）采样存储 `0x9642b000`（格式 0x34 = D32F，1280×720）的深度附件。重放只对 `texture_depth_*` 绑定走深度路径；普通 `texture_2d<f32>` 走了 `textureFor` 的 CPU 解码上传，得到全 0 的 r16float 纹理，而渲染出的真实深度在独立 depth 存储中，导致后续 1×1 RGBA32F → RG11B10 → 合成 → 窗口整链为 0。
- [x] **修复**：新增 `prepareDepthFloatReads`/`copyDepthToFloat`：消费 pass 前把深度附件用全屏 `textureLoad` 复制到 r16float 颜色纹理，按 (mip,layer) 生成视图；`bindGroup` 在绑定为非 depth 浮点类型且描述符为深度格式（R16_UNORM 除外）时改用该复制。新增回归用例：D32F 写入 0.25 后以 `texture_2d<f32>` 采样读回 `[64,0,0,255]`；57 项非诊断门禁通过（12.9 s）。证据 `/tmp/nxweb-20261217-depthfloat-gates2.log`。
- [x] **实测**：默认严格轮 `depthFloatCopies=563`，GPU 错误 0；读回 1280×720 深度复制纹理 `nz=921600 max=0x3b97`（非零），`95a4d920` 绑定 `copy=true snap=false`。但 1×1 RGBA32F 输出 `a5b91480/a5b91500` 读回仍为 0，`0x967eb200` 与窗口仍 0；说明该 VS 的输出/条件路径（`590001db` 中基于采样值与大矩阵 `member[4..16]` 的计算）仍需继续核对。证据 `/tmp/nxweb-20261217-c3-default-depthfloat.{log,json}`、观察器 `/tmp/nxweb-20261215-chain2.log`。

## 继续执行 — 2026-12-17 续（stage 12 多子系统野调用）

- [x] **池探针**：在 `0x2ed5aa4`/`0x2ed5aac` 加入 `[pool]`/`[pool-fb]` 只读探针并全量 relift（revision `4ab09a9f90fdb7f2`，136/136 O1）。正常调用显示 `x24=0xecb9f00`、`x27=1`、`[x22]` 回退槽值 2，槽位计数正常；300 s 轮在 5 次正常分配后于 `0x3041c08` 故障，未复现 `w9=0` 的下溢现场。证据 `/tmp/nxweb-20261217-c3-default-pool.log:126479–127167`。
- [x] **新故障点静态分析**：`0x3041c08` 为 `strh w10,[x9,w8,sxtw #1]`，`x19` 指向 Havok 字符串表地址 `0x36b30e8`（“hkaiNavVolume…”），`x9=[x19+8]`、`w8=[x19+0x10]` 被当作缓冲指针/计数使用；该指针来自 `hkStringMap` 类结构（`[obj+0xf8] + (x8 & ~1)`，bit0 为标记位）。即 Havok 导航网格序列化/字符串表路径把字符串常量区误当成记录区，与此前 UI/任务池的 0xffff 下溢同属“结构字段为脏值”一类。
- [x] **共同特征**：0x3040f34（虚表槽 -1）、0x2ed479c（TLS 对象 +0x58 首字 0xffff0030）、0x44cb958（容器计数 0 下溢成 -256）、0x3041c08（字符串表被当对象）均在 stage 12 进入后 ~frame 3000 出现，跨 UI/任务池/Havok 三个子系统，更像 guest 堆/共享状态被覆盖或生命周期错乱，而非单一指令语义错误；是否与 lifter 修复后的新执行路径相关待验证。
- [x] **Havok 故障现场**：`0x3041c08` 故障时 `this=[sp+0x10]=0xed1ef60`，`[this+0xf8]`（字符串映射池基址）为 **0**；`this+0xe8=0x200000000b4`，`+0xf0..+0x130` 全为 0。记录 `+0x10` 中的带 bit0 标记指针 `0x36b30e9` 被按“相对池偏移”去掉标记后加到池基址 0 上，得到静态字符串表地址 `0x36b30e8`，于是把它当记录解引用。即根因是池基址字段未初始化/被清零，而非字符串表本身被写坏。证据 `/tmp/nxweb-20261217-c3-default-havok.log:140659–140673`。
- [ ] **下一步**：定位 `this=0xed1ef60`（对象 0xed… 低堆段）的分配/构造点与 `+0xf8` 的写入者；确认是构造未执行、销毁后复用，还是场景切换期间另一线程清空。可用分配栈探针或给该字段写路径加只读监视。

## 继续执行 — 2026-12-15（lifter NEON lane 修复）

- [x] **根因（矩阵写坏）**：`tools/lifter/emit.py` 的 `emit_vec_mov` 把 `mov vD.s[3], vN.s[1]` 生成为写 lane 0，视图/窗口矩阵在 guest 侧被静默破坏。修复为按目的 lane 与实际元素宽度逐 lane 赋值；`emit_dup` 同步改为按源元素宽度取值。
- [x] **单 lane 结构载入/存储**：`ld1/st1 {vD.s}[i], [xN], #imm` 原先按 128-bit 整向量搬运且丢失 post-index。现按 lane 宽度逐 lane 访问并从反汇编文本补读 post-index 立即数；64-bit 形式（未写 lane 数的 `vD.s`）只搬低半寄存器，不再覆盖高半。`ld2/ld3/ld4/st2/st3/st4` 的寄存器列表改为按大括号整体解析（原按逗号切分导致整条指令未 lift）。
- [x] **标量比较**：`cmeq d4, d3, d2` 这类 capstone 打印为 `d3` 的标量形式此前直接抛 `NotImplementedError`。现同时识别 `dN/sN` 与 `vN.elem[i]`，立即数比较保持原语义。
- [x] **差分回归**：新增 `tests/guest/simd_lane.c` 与 `tests/differential/test_simd_lane.py`，覆盖 lane 搬移、单 lane `ld1/st1` 含 post-index、`ld4 {v.2s,...}` 解交织，3/3 通过。
- [x] **覆盖扫描**：`tools/lifter/coverage.py --module main --sample-mb 34` 显示 8,693,304/8,693,481 指令可 lift（100.00%），剩余 177 条为反汇编边界（`CsError`），不再是语义缺口。
- [x] **构建与门禁**：全量 relift revision `f05806b786bd486e`，136/136 分片 O1 编译、链接 exit=0；56 项非诊断门禁通过（13.1 s）。证据 `/tmp/nxweb-20261215-lifter-fix4-build.log`、`/tmp/nxweb-20261215-lifter4-gates.log`。
- [x] **严格默认 210 s**：211.713 s 自然 stage 12/task 6，217,843 draws、3,889 frames，GPU 错误、未绑定 uniform、上传失败均为 0；c1 绑定 222,535，深度清除 668，8 条窗口身份检查通过。修复前同一构建在 161.8 s 因 `cmeq`、更早因 `ld4` 直接 abort；现已消除。窗口 1920×1080 仍全黑（non-black 0.0% max 0）。证据 `/tmp/nxweb-20261215-c3-default-lane4.{log,json,png}`。
- [~] **窗口仍黑（2026-12-15 续查）**：只读链式观测显示 0x9d36ae00 在 stage 12 无写入者、读回全 0；窗口 uniform 0x9d74c000 的内存实值已有正确缩放矩阵（对角线 2,2,2,1），但包内快照 `member[3]` 行滞后，说明该行由绘制录制之后的写入提供，需按帧序复核。
- [x] **合成程序键定位**：窗口链程序 `0xa538a278` 在 HLE 记录到 vs=`af34a859`（stage 0）、ps=`ecb4242e`（stage 1），两键均在 manifest 中；120 s 的 `npdiag` 报告“没有程序因未编译键而缺失管线”，因此早期 noProgram 属编译排队瞬态，不是永久 miss。证据 `/tmp/nxweb-20261215-c3-default-pss.log:78103–78106、78208、92373`。
- [x] **合成目标绑定实测（2026-12-15）**：guest 确实把 0x9d36ae00 绑定为 slot 0 渲染目标（serial 44，1280×720，RGB10A2），但只出现在 st=10/11，共 24 次绑定，分布在 cb `0x9efe3d0/0x674eca0/0x9eff420/0xe2ad3e0`；st=12 之后不再绑定。证据 `/tmp/nxweb-20261215-c3-default-rtb2.log:95670–96296`。
- [x] **没有绘制进入该目标**：新增 `[d44]` 探针（`nvn_capture_draw` 中 `rtsnap[0]==44` 时记录）在整轮 200 s 内 **0 命中**；JS 侧 `enqueue` 观测同样显示没有任何包携带 serial 44（`[rt44] pkts=0`）。即 guest 绑定该目标后没有记录任何 draw，窗口程序采样的始终是未被绘制的内容。证据 `/tmp/nxweb-20261215-c3-default-d44b.log`（0 条）、`/tmp/nxweb-20261215-rt44-run.log`。
- [~] **绑定后命令追踪受阻**：`[w44]` 探针（绑定 0x9d36ae00 后记录随后 6 条 draw/clear）本轮在 st=11 停滞（steps 冻结于 1129025338，draws 14422），未取得日志。该停滞与历史 A17 stage-11 间歇停顿一致，暂不能归因于探针；下一轮重试并同时保留 guest 停顿证据。
- [x] **合成目标确有绘制（按存储而非 serial）**：`[w44]` 显示绑定后紧随 `ClearColor(index 0)`（此前误把 a1 当 mask，实际 ABI 为 `(cb,index,rgba,mask)`）与窗口 blit；同存储 0x9d36ae00 的绘制使用 **serial 1309**、程序 `0xa538cc08`（`cb=0x674eca0/0x6646ca0`，3 个顶点）。此前 `[d44]` 只匹配 serial 44 才 0 命中，结论作废：目标是按存储复用、serial 会变，后续诊断一律用存储地址或 `storageKey`。
- [x] **队列丢弃**：lane4 严格轮 `queueStats.dropped=8821`（maxBatch 4095，oversized 56），而此前较瘦轮次为 0；合成 pass 每帧 3 个绘制，若在丢弃时段被淘汰，窗口只能采样到未渲染内容。证据 `/tmp/nxweb-20261215-c3-default-lane4.json`、日志 119017 行 `[draw-queue] overflow`。
- [~] **合成器计数上线但复测被 guest 故障打断**：`nvn-replay.js` 新增 `compositor {enqueued,drawn}` 计数（随快照输出），用于区分“从未入队”与“入队后被跳过/丢弃”。两次 200 s 复测均在 stage 12 达到后因同一 guest 野调用中止（`pc=0x3040f34`，指令 `blr x8`，`x8=[[x27]+0x70]=0xffffffffffffffff`），未取得计数。该 PC 属既有 A17 野调用类，需与 `0xca674101` 一并追踪对象生命周期；本轮不归因于 lifter/合成器改动。
- [x] **野调用静态定位**：`pc=0x3040f34` 属于函数 `0x3040e30`；`x27 = *(argv1)`，随后 `x8 = [[x27]+0x70]` 并 `blr x8`。故障值 `x8=0xffffffffffffffff` 表示该对象的虚表槽 `+0x70` 是 `-1` 占位（未被该对象类型实现的虚函数或未初始化槽），不是指针位错。函数本身以 `argv0+0x20` 数量、`argv0+0x18` 缓冲做循环，属 UI/布局类调用。待验证：该槽由谁写入 `-1`（引擎占位符还是 A17 坏槽复制的又一形态）。
- [ ] **下一步（合成目标无绘制）**：区分两类原因：①队列丢弃集中在 stage 11→12 过渡（丢弃最旧包，恰好淘汰合成 pass）还是稳态持续；②`0xa538cc08` 是否因 noProgram/pipelineBudget 被跳过。先统计每分钟 dropped 与合成 pass 的入队/绘制比，再决定扩大队列、回压 guest 录制，或按帧优先级丢弃。临时诊断 `[rtb]`/`[w44]`/`[pss]` 位于 `runtime/src/nvn_hle.c`，均有上限，调查结束后删除。

## 继续执行 — 2026-12-15（着色器 c1 常数段与帧内保序）

- [x] **c1 根因**：缓存中 5,658 个着色器的资源表引用 Maxwell 槽 1（c1），本地参考实现将其作为着色器包自带的静态常数段（256 字节）绑定，而重放层按 reserved 绑定 64 KiB 全零。manifest 增加可选 `c1` 十六进制字段，`translate_wgsl.py --refresh-c1` 从本地 inventory 回填 5,621/10,047 项；重放层按设备/着色器缓存零填充 64 KiB 常数缓冲，缺失 c1 时保持原 reserved 计数与零缓冲。新增浏览器像素回归（[255,128,191,255]，`uniforms.c1=1`）与 Python 单测通过，56 项非诊断门禁通过（13.7 s）。证据 `/tmp/nxweb-20261215-c1-gates.log`、`/tmp/nxweb-20261215-deferral-gates.log`。
- [x] **管线预算保序**：只读逐 pass 观测 `/tmp/nxweb-20261215-scene-pass-summary.json` 显示 0x967eb200 曾有 14962 个非零像素，随后一个因预算被推迟的包（seq 30196 在 30197 之后执行）在新的 `render` 调用中以全新 `touched` 映射重新开始，使用 `loadOp=clear` 把附件清回 0。修复为遇到首个 `pipelineBudget` 即按原顺序推迟整段尾部，并在同一帧跨 `render` 调用保留首次使用状态（有界 4 帧）。新增回归通过；真实运行 `pipelineBudget` 跳过计数 3439→16，210 s 绘制数 42560→269693。
- [x] **实测**：严格默认 210 s 运行通过，212.155 s 自然 stage 12/task 6，269,693 draws、4,641 frames，GPU 错误 0，c1 绑定 91,163，reserved/unbound/unreflected/uploadFailed 均为 0，深度清除 2,449 次，8 条窗口身份检查通过；1920×1080 窗口仍全黑（non-black 0.0% max 0）。同轮另一次运行在 158 s 命中既有间歇 guest 故障 `unlifted target addr=0x1000000000e pc=0x2ffbfdc`（stage 11/task 3），与 JS/manifest 修改无关，归入 A17 既有故障继续追踪。证据 `/tmp/nxweb-20261215-c3-default-ordered.{log,json,png,progress.jsonl}`、`/tmp/nxweb-20261215-ordered-run.log`。
- [ ] **下一步**：窗口仍黑。逐 pass 观测已证明 0x967eb200 有非零内容；需确认跨 descriptor serial 的纹理/G-buffer 目标身份（1043/1225/1049）及最终合成（0x9d36ae00、0x96d8b800、窗口程序 0x95a08128）在帧末的读回内容与采样绑定。

## 继续执行 — 2026-12-12（C3 窗口输入读回）

- [x] **重放里程碑**：`a58a6c9` 已提交，严格轮 stage 12/task 6、GPU 错误 0，标题仍黑。
- [x] **只读取证**：本地 Playwright 仅对本轮加载的重放模块附加观察器，按真实反射槽追溯窗口大图来源。限制最多 6 次、每次 6 张纹理，统计提交后 RGB 非零像素，忽略 alpha 和行填充。读回仅说明批次结束时的内容，不能直接等同于 shader 执行瞬间的内容。未改动 guest、生成代码或默认路径。
- [x] **窗口链路**：205 s 默认路径，stage 12/task 6，289007 次绘制，GPU 错误、未绑定 uniform、队列丢弃为 0。共 4 组采样，首组未找到 RGB10A2 的写入者；随后 3 组均找到。窗口程序 0x95a08128 从 RGB10A2 0x9d36ae00 采样，该图最后由 0xa538cc08 绘制，其主输入来自 RG11B10 0x967eb200，最后一次观察到的写入程序为 0x95a5a068。后 3 组这三张图的 RGB 非零像素均为 0。证据 `/tmp/nxweb-20261212-window-chain.log` 125695–125696、134998–135005、148170–148174、159598–159602 行。另有 320×180 输入未读回。不能据此排除中间曾有颜色。
- [x] **逐 pass 验证**：`/tmp/nxweb-20261212-scene-passes.log:131179–131379`，默认运行 GPU 错误 0。同一编码器内在 0x967eb200 的渲染结束后插入只读拷贝，24 个样本覆盖 guest 帧 16165/16167/16169/16171。每帧序号 1064 的一次 draw 后均有 70428 个非零 RGB 像素，紧接着序号 1246 的 9 个 draw 使用 loadOp=clear，读回均为 0。其后序号 1064 继续 load 仍为 0。两个 pass 之间丢失了图像，末帧黑色不能推断该目标一直没有内容。
- [x] **同子资源重新绑定回归**：同一纹理切到另一层和另一 mip 后，用新序号重新绑定原层。旧代码将应保留的红色误清为蓝色。改按缓存的实际附件视图（分配、mip、层/体切片）追踪帧内首次使用，完整 pass 结束后才标记；MSAA 保留多采样内容。新测试原层红、另层和另一 mip 蓝，4 项相关门禁通过（1.3 s）。证据 `/tmp/nxweb-20261212-attachment-{red,green}.log`。
- [x] **整套回归**：52 项非诊断门禁通过，12.1 s，见 `/tmp/nxweb-20261212-attachment-gates.log`。
- [x] **默认窗口复测**：`-attachment` 211.998 s 严格轮通过，自然 stage 12/task 6，302162 次绘制，GPU 错误、uniform 未绑定/上传失败、队列丢弃均为 0。窗口身份检查通过，真实 RG11B10 描述符 1082→1076→1258 已走 load（本轮序号有变）；1920×1080 窗口 RGB 最大值仍为 0，截图全黑。证据 `/tmp/nxweb-20261212-c3-default-attachment.log` 124144、124716–124719、157402–157464 行。当前仍按帧首次使用推断清屏，尚未完整捕获逐条显式清屏命令。
- [x] **修复后逐 pass 复查**：185 s、213981 draws，GPU 错误和队列丢弃为 0。帧 15826/15828/15830/15832 共 24 个读回全部为 0。每帧首个 MRT 之后的 5 次均使用 load，包含原有非零样本的程序 0xa538aef0。本轮没有复现其颜色输出；不同帧、颜色与深度同时保留，不能归因于某个状态。见 `/tmp/nxweb-20261212-attachment-passes.log:130830–131077`。
- [x] **深度状态复现**：现有 HLE 能设置深度描述符，但未捕获 BindDepthStencilState，重放固定 less + 开写。用同一程序和相同目标的像素测试验证比较、写掩码、禁用测试、显式清深度，再核实默认路径是否使用。
- [x] **像素基线**：同程序同目标下 never 和 greater 两列都误画红，见 `/tmp/nxweb-20261212-depth-state-red.log`。附件保留修复已提交 `ceb6a41`。
- [x] **原生层**：追加 8 字节（3192 字节包），绑定时保存深度测试、比较和写开关。深度清除独立占用一个有序槽，不依赖后续 draw。命令缓冲区隔离、描述符重用、仅清模板、0.25 深度值通过 ASan/UBSan，见 `/tmp/nxweb-20261212-depth-state-native.log`。
- [x] **重放与验证**：按深度格式、比较方式、写入开关缓存流水线。显式清深度单独分组，不占用着色器预算。旧包、截断包、零值、帧内二次清除及七列像素通过，54 项非诊断门禁全过（12.4 s）。O1 构建通过，0/136 分片重编，lifter `e42f1642be7f9b35`，compiler `ce966e06b23cc1d8`。见 `/tmp/nxweb-20261212-depth-state-{build,gates}.log`。
- [x] **真实窗口**：严格默认路径 210 s 通过，214.278 s 自然 stage 12/task 6，exp=0，42,560 draws、3,010 frames，GPU 错误、未绑定 uniform、上传失败、内联失败均为 0。深度状态分布 `{9:6098,11:3789,13:1297,16:422,17:1652,19:3422,25:80,35:239}`，清除 595 次；8 条窗口身份检查通过，1920×1080 窗口读回仍全黑（RGB 最大 0）。剩余原因 pipelineBudget=3439、renderTarget=230、noProgram=36，纹理默认替代=未绑定=186。证据 `/tmp/nxweb-20261215-c3-default-depth-state.{log,json,png,progress.jsonl}`，构建 `/tmp/nxweb-20261215-depth-state-build.log`，运行 `/tmp/nxweb-20261215-depth-state-run.log`。
- [x] **补齐原生门禁**：原生 8 项中 sampler、uniform_update、window、write 4 项链接失败，缺少生产监控回调和浏览器入口的两个监控变量。见 `/tmp/nxweb-20261212-depth-state-{native-suite,link-red}.log`。统一链接并新增深度清除覆盖旧环槽的测试，8 项均通过（42.782 s），见 `/tmp/nxweb-20261212-depth-state-native-green.log`。

## 继续执行 — 2026-12-12（C3 重放完整性与黑屏）

- [x] **首轮基线**：`-core-affinity` 的 300 s 采样 guest draws=669035，replay draws=366634，结束时 pending=3993/4096，textureUnbound=textureDefaultsUsed=438955。计数口径不同，不能把差值直接当成丢包数。实际窗口读回全黑，标题未验收。
- [x] **最小复现**：C 端 NvnDrawPacket 保存 6×16 个纹理句柄及快照，worker 却只传前 8 个非空绑定。稳定单槽输入含 8 个顶点绑定、fragment slot 2、最后一个 slot，旧 scanDraws 仅传 8 个，fragment 丢失。证据 `/tmp/nxweb-20261212-packet-{repro.mjs,red.log}`。
- [x] **队首停滞复现**：700 个同帧包后已有第 701 个下一帧包，旧 worker 每次仅取 512 个，render 视其为未闭合帧并回填。连续 3 次实际绘制 0，队首不动。证据 `/tmp/nxweb-20261212-queue-{repro.mjs,red.log}`。
- [x] **线程里程碑**：已提交 `df3c883`，两次 300 s 自然进入 stage 12。保留接手时已有的诊断改动。
- [x] **修正与验证**：worker 按原 6×16 槽位解码，按闭合帧边界切批，单个大帧可超过 512 包，pending 仍上限 4096。独立记录溢出、宽绑定包与最后参与窗口目标写入的 pass。最小复现现为 10/10 绑定、700 次绘制且下一帧 1 包保留。跨 stage、旧包、512/700 包、队列溢出等 47 项非诊断门禁通过（13.6 s）。证据 `/tmp/nxweb-20261212-{packet-green,queue-green,replay-gates}.log`。
- [x] **窗口像素回归**：第 513 次绘制选用第 9 个纹理绑定，窗口像素为绿色 [0,255,0,255]，无默认替代。全套 48 项通过（11.6 s），`/tmp/nxweb-20261212-replay-pixel-gates.log`。
- [x] **严格轮暴露深度绑定错误**：`-replay-packets` 在 137.701 s stage 11/task 6 因 GPU 错误停止。宽绑定包 4023、超预算帧 5、最大 1615、队列丢弃 0；窗口存储 0xd1cd000 参与真实绘制（125630 行）。720²/360² 三层纹理被以 R16Float 交给 texture_depth_2d_array，含级联共 229 条错误（126258 行起）。不是标题通过。
- [x] **深度数组回归**：三层 D16 在旧路径复现 R16Float/Depth 错配。深度附件按完整层数分配，每次渲染只绑定选定层，深度读取复用同一 GPU 纹理的 depth-only 视图，读回 [128,64,191,255]。4 项测试通过（1.2 s）。证据 `/tmp/nxweb-20261212-depth-array-{red,green}.log`。
- [x] **实测深度来源**：`-depth-sampling` 在 137.553 s 仍因 GPU 错误停止。720²×3（NVN D16 0x32）已从真实附件读取 21 次。剩余 360²×3 是 0x06 R16_UNORM，并非 D16，见日志 127182、127213–127215 行。
- [x] **R16 深度比较**：只对反射为深度采样的 R16_UNORM 资源，在消费者 pass 前逐层逐 mip 以 textureLoad 和 frag_depth 转入 D16，普通颜色读取不变。精度受原有 R16Float 中间表示限制。独立夹具修复前仅 R16 失败，修复后 D16/R16 及 4 个绘制回归全过（1.4 s），`/tmp/nxweb-20261212-r16-{red,green}.log`。
- [x] **扩展 uniform 槽**：`-core-recheck.log:125065–125073` 显示片元 cbuf=7/index=4 未绑定。重放器按 c3..c16 反射 14 个用户槽，C 端与 worker 仅保留前 4 个。已在原有 2224 字节前缀追加 6×10 组地址/长度，包长 3184。旧模块仍按原偏移读取，截短扩展不读取。真实绑定已在组合轮次验证。
- [x] **扩展槽回归与构建**：旧实现读取 stage 1/slot 4 断言失败。修复后 ASan/UBSan 验证单绑、批绑、最后合法槽、越界拒绝、版本和回绕；原生测试直接链接生产诊断回调。O1 重链通过（0/136 parts）。日志 `/tmp/nxweb-20261212-ub-{check,fixture,build}.log`。
- [x] **整套回归**：51 项非诊断门禁通过（12.3 s），暂存内容独立 ASan/UBSan 通过。见 `/tmp/nxweb-20261212-{depth-ub-gates,ub-index}.log`。O1 构建仍有原有生成 dispatch 和 NVN 历史诊断的编译警告。
- [x] **组合实测**：`-depth-ub` 严格轮 241.945 s 通过，exp=0，自然 stage 12/task 6。目标尺寸、8 条窗口身份检查通过，416504 次重放绘制、4368 次窗口 blit，GPU 错误、坏槽、未 lift、无效 present、uniform 未绑定和上传失败均为 0。420473 个包使用扩展 uniform，首次 slot 10 见 89580 行。369087 个包包含超过 8 个纹理绑定。546 个超预算批次，最大 1617，队列丢弃 0，剩余 1（不含 C 环覆盖统计）。D16 附件读取 1632 次，R16 转 D16 共 1633 次。证据 `/tmp/nxweb-20261212-c3-default-depth-ub.{log,json,png,progress.jsonl}`，日志 96047–96048、124174、124196 行。
- [ ] **未完成**：纹理默认替代 3808，noProgram 1255，pipelineBudget 2868，renderTarget 1595（本轮均为 fmt2a）。42 条窗口 pass 样本，最后一次写入 0xd1cd000 的 pass 记录 1 draw，随后 1920×1080 RGB 最大值 0（174886、174911 行），截图仍黑。不能计为标题或可玩验收。继续关联窗口绘制的实际采样输入。

## 继续执行 — 2026-12-12（线程核亲和性语义补齐）

- [x] **索引实测**：152.275 s 自然到 stage 12 后同故障；`record=0x9fae3088`，tid=7 的合法发布和 tid=6 的 `strb` 覆盖均保存 `stack_word_u32=0`，tid=1 的同区写入亦为 0；3 条不同栈分别 `0x674e4f0/0x66464f0/0x9efdc20`。证据 `/tmp/nxweb-20261212-c3-default-workspace-index.log:123249–123266`。确认不同线程选中同一工作区索引，而非事后读取复用栈造成假象。
- [x] **确定的 HLE 缺口修复**：CreateThread 保留 w5 核号；Get/SetThreadCoreMask 使用线程自身状态并验证特殊核号/允许 mask；GetCurrentProcessorNumber 返回该线程当前虚拟核，替换恒 0。allowed mask 与 GetInfo 保持 7，boot 默认 core 0/mask 1。参照本机 MacNativeGames 的 BOTW 内核路径，来源记录在 UPSTREAM。
- [x] **验证**：ASan/UBSan 覆盖 8 个创建核号、6 个非法组合、3 种特殊核号，以及失败后完整保持旧状态；O1 runtime 重链通过（0/136 parts 需重编），44 项门禁通过（11.8 s）。证据 `/tmp/nxweb-20261212-core-{native,build,gates}.log`。
- [x] **带追踪长轮**：`exp=0&traceWrites=1` 303.016 s，自然 stage 12/task 6，371003 次重放绘制、749965 次 uniform 绑定，上传失败和 GPU 错误均为 0。日志 2609、2626 行确认两个工作线程分别选中虚拟核 1、2，未再触发旧坏槽或野调用。无故障转储，不能直接读出修复后的 publisher 索引。窗口目标 1920×1080 多次读回 RGB 最大值 0，截图仍黑。证据 `/tmp/nxweb-20261212-c3-default-core-affinity.{log,json,png}`。
- [x] **关闭写追踪复测**：此前 `-core-default` 只有启动日志，不计入结果。重跑 `exp=0` 302.935 s 通过，stage 12/task 6，384018 次重放绘制，773777 次 uniform 绑定，80/80 次纹理写入，GPU 错误、上传失败、坏槽、野调用和无效 present 均为 0。核号 1/2 见日志 2526、2543 行。窗口 RGB 最大值 0（216505 行），截图仍黑。证据 `/tmp/nxweb-20261212-c3-default-core-recheck.{log,json,png}`。暂存版独立 ASan/UBSan 见 `/tmp/nxweb-20261212-core-index.log`。
- [ ] **后续边界**：本次实现核状态/亲和性，不序列化共享同一虚拟核的宿主线程；如仍有同核并发覆盖，需基于现场补虚拟核调度及阻塞/唤醒交接，不能按 host tid 随意造工作区索引。

## 继续执行 — 2026-12-12（工作区索引取证）

- [x] **里程碑**：R1 握手修复 `f1299ca`；物理槽位历史与已定位的重叠字节写路径 `a6176ed`。均只提交本轮验证过的修改，原有临时诊断继续保留。
- [x] **写者 frame 快照**：追踪开启时可额外配置一个只读栈偏移，在事件发生时保存 SP 与该偏移的 u32 值，避免故障后读取已返回/复用的栈帧。当前选择 +0x3c；仅 publisher PC 范围内按“保存的 w4 工作区索引”解释，其他 PC 保持原始数据。默认关闭，越界/alias SP 返回 unknown。
- [x] **回归/构建**：加入 stack spill 捕获断言的 ASan/UBSan 回归通过；O1 runtime 重链通过，0/136 parts 需重编（compiler `ce966e06b23cc1d8`）。证据 `/tmp/nxweb-20261212-workspace-{native,build}.log`。
- [x] **实测**：同一工作区索引 0 已在故障现场确认，证据见上方线程核亲和性记录。

## 继续执行 — 2026-12-12（R1 子 worker 启动握手）

- [x] **重复失败定位**：槽位追踪构建后的门禁中，R1 首轮及单独复核均在 `readBlocking` 的 30 s `Atomics.wait` 超时，其他 43 项通过；此前“服务器偶发抖动”的定性不足。R1 父 worker 创建子 worker 后未等待其脚本就绪，可能先阻塞父事件循环，使嵌套 worker 无法完成启动。
- [x] **修复与针对验证**：fs-worker 安装请求处理器后发出 ready；父 worker 在首次阻塞读之前 await 握手，并为启动失败/超时给出明确错误。R1 回归人为延迟子脚本 250 ms，连续两轮通过（2.3 s），3 个 RomFS 文件大小及 SHA-256 均匹配。未增加读超时，也未改生产 guest 的 XHR 路径。证据 `/tmp/nxweb-20261212-provenance-{gates,r1-retry}.log`、`/tmp/nxweb-20261212-r1-ready.log`。
- [x] **整套回归**：44 项非诊断门禁通过（13.1 s），`/tmp/nxweb-20261212-provenance-ready-gates.log`。

## 继续执行 — 2026-12-12（A17 按物理槽位保留写入历史）

- [x] **取证机制替换**：新增默认关闭的 `traceWrites=1` 只读诊断。按可配置物理范围（最多 64 KiB）的每个 8 字节槽保留最近 4 次写入，故障时输出 `[write-last]`，正常 publisher 不再消耗目标槽的历史。记录 guest VA、物理槽、PC/LR、线程、宽度和合并后的槽值。
- [x] **覆盖与边界**：普通写入记录执行前意图；成功独占存储及宿主 memcpy/memset、文件读、NVN uniform update、MapMemory 记录写后采样。别名使用物理键，批量写只采样与目标范围相交的字节，不依赖旧全局扫描预算。序号只表示元数据观察顺序，不宣称线程间实际完成顺序；每槽最多 4 条、每次故障最多 8 槽。
- [x] **最小回归**：实际 store/exclusive helpers 覆盖 10000 次邻槽发布、单字节修改、别名半字写、跨页 SIMD、CAS 成败和宿主 span；ASan/UBSan 通过。TLS 生命周期与 guest TLS 页隔离回归同时通过。证据 `/tmp/nxweb-20261212-provenance-native.log`。
- [x] **构建**：O1 全量 136/136 编译、链接通过；lifter `e42f1642be7f9b35` / compiler `ce966e06b23cc1d8`，`/tmp/nxweb-20261212-provenance-build.log`。不修改已有生成 C，不改变实验推进开关。
- [x] **实测捕获实际覆盖路径**：`exp=0&traceWrites=1` 计划 300 s，146.126 s 自然到 stage 12 后同一故障中止。坏记录 `0x9fae3080/count=7/iter=0`。`[write-last]` 显示 seq 72826：tid=7、`pc=0x24e8da4` 向该槽发布 `0xca6741b8`；seq 72919：tid=1、`pc=0x24e8d94` 对同一地址写 1 字节 `1`，合并值变成 `0xca674101`（此前 tid=6 亦有同地址字节写）。该指令实际为 `strb w8,[x9,#0x10]`，所以另一条记录的 +16 字段覆盖了消费者的指针槽。证据 `/tmp/nxweb-20261212-c3-default-write-history.log:124367–124385`。
- [x] **边界与结论修正**：确认是普通 guest 单字节写覆盖，不是未知批量拷贝/未初始化快照；旧“从未显式写入”结论作废。观察顺序不能替代跨线程完成顺序，但实际 fault-time 槽值、合法发布意图和重叠 `strb` 意图一致指向多线程记录区重叠。最后 140 s 完整采样 replay draws=26795/GPU errors=0，仍未完成标题/可玩验收。
- [x] **提交隔离验证**：不含原有临时诊断的暂存版本通过同一 ASan/UBSan 回归，`/tmp/nxweb-20261212-provenance-index.log`。
- [x] **索引追踪已完成**：见上方工作区索引取证。核号与工作区索引的对应关系仍需区分现场与推断。

## 继续执行 — 2026-12-12（A17 写监视覆盖修正）

- [x] **当前进度复核**：HEAD `4083430`；本轮接手时已有 10 个已跟踪文件的未提交改动，保留。最近留存默认运行证据 `/tmp/nxweb-20261207-c3-default-consumer-watch.log:161408–161415` 显示自然 stage 12，`desc=0xb6686a88/base=0x9fae2ec0/count=4`，坏记录 `0x9fae2ed8`，故障 PC `0x24eef84`；标题/可玩场景仍未验收。
- [x] **此前“写入侧穷尽”结论收回**：`nx_watch_store` 的 `[lwrite]` 外层地址条件为 `0x09000000..0x0a000000`，排除了实际 `0x9fae....` 元素表。页范围 `[stack-slot]` 的 1200 条配额在日志第 108516 行已耗尽，首批 `[par]` 在 119282 行以后；无命中不能证明发布期没有写入。修正为已观察到的 `0x9fae0000..0x9faf0000`，只让 record+0..7 的指针字段消耗配额，保留有界日志与原始存储语义。
- [x] **最小复现红绿验证**：实际 `nx_st8/16/32/64/128` + runtime 内存接口，先写 300 次 record+8 标志，再写指针/低字节；旧代码 `[lwrite]=0`，修正后 5 条，均最终保持 `0xca674101`，ASan/UBSan 通过。证据 `/tmp/nxweb-20261212-watch-{red,green}.log`、`/tmp/nxweb-20261212-watch-fixture.c`。这是监视覆盖验证，尚未证明真实坏值由低字节写产生。
- [x] **表来源静态校正**：`0x24e887c..0x24e8884` 从 `[[0x3cc2928]+s32(w4)*0x58+0x40]` 读取工作区游标，`0x24e88a4` 保存到 descriptor+0x88；`0x24ee3c0..0x24ee404` 按记录数、flag bit1 和 32 字节对齐推进对应游标。因此应追踪工作区索引/游标复用；旧“guest 栈表”归属未经证明，不能仅凭地址定性。故障线程 SP 为 `0x674e510`，与元素表地址不同。
- [x] **TLS 复用另发现确定缺陷（尚未证明与坏槽相关）**：`nx_guest_tls_reset` 只清 guest 页，`overrides.c` 中按同一 TLS base 缓存的 `g_tls[].v[256]` 保留旧线程值。实际 SDK Get/Set 的 native 最小复现返回 `inherited=4369/other=8738`，而新线程应为 0。已在线程开始分发前同步重置宿主 TLS，并验证活线程隔离与复用。
- [x] **TLS 生命周期修复与验证**：新线程/boot 分发前按 TLS base 清空宿主 256 槽，活线程基址保持隔离；stack/TLS 预留区统一复用 `guest_layout.h`。ASan/UBSan 实际 SDK 回归覆盖 256 槽、2000 次复用、4 个并发线程，通过；原 guest 页隔离测试也通过。O1 全量 136/136 构建及随后 runtime 重链通过（lifter `e42f1642be7f9b35` / compiler `3dfe6c3cc1935d9c`），44 项非诊断浏览器门禁通过（13.4 s）。证据 `/tmp/nxweb-20261212-tls-{red,green,build}.log`、`/tmp/nxweb-20261212-all-gates.log`。
- [x] **默认长轮完成取证（验收失败）**：计划 300 s、`exp=0`，228.210 s 因同一野调用中止，故障位于 stage 11 收尾：`record=0x9fae35e0/count=1/iter=0/value=0xca674101`，`pc=0x24eef84/target=0xb5a0bce8`（日志 139137–139141）。最后完整 220 s 采样为 replay draws=27491/GPU errors=0；8 条 `[fbpass]` 已使用反馈快照，旧“反馈冲突仍待修复”不能直接沿用为当前阻断。截图仍黑，未到标题。证据前缀 `/tmp/nxweb-20261212-c3-default-tls-reset`。
- [x] **TLS 修复实际生效、但不是坏槽充分修复**：真实运行记录 16 条限流 `[tls] reset`，同一基址 `0x6024000` 的不同新线程分别清掉 2–4 个旧槽（日志 13471、20371、26900 等）。独立暂存版本的 ASan/UBSan 回归也通过（`/tmp/nxweb-20261212-tls-index.log`），未混入原有未提交改动。
- [x] **旧监视局限已确认**：240 条配额在 138392 行耗尽，故障在 139139 行。CPU 临时监视未纳入 TLS 提交，后续已用独立的物理槽历史定位写者。
- [x] **后续取证已完成**：见物理槽位写入历史和工作区索引。未掩码或跳过记录。

## 继续执行 — 2026-12-07（A17 badslot 写入侧收束）

- [x] **坏槽精确定位**：badslot 探针在多轮稳定捕获 `record_va` 位于 guest 栈表（如 `0x9fae31a0/0x9fae3640`）、`count` 与 `iter` 均合法（本轮样本 `count=5,iter=0` 或 `count=1,iter=0`），值为 `0xca674101`，并在 `0x24eef68` 原始 `ldr [x25]` 路径被当作对象解引用后触发 `0xb5a0bce8` 未 lift 调用。
- [x] **发布/写入侧边界**：`0x24e8da0` publisher 读值采样只有合法 `0xca6741b8`，`pub*` 从未命中；普通 4/8-byte、16-byte `nx_st128`、alias 物理地址、独占 CAS、override/MapMemory/NVN 大小拷贝、fs 直接读回写入、stack 区间/精确 badwrite 均无 `0xca674101` 命中。按描述符哈希计数显示 `use=published`，不是简单 count 越界。
- [x] **描述符/表关联修正**：实际分支由 `byte[desc+0x98] bit1` 选择外部表；错误的 `x1+0x18` 解析结论作废。真实消费者在 `0x24eeeb4` 读取动态 `desc+0x80/+0x88`；badslot 记录的是该时刻的栈表内容。publisher-derived `record_dst=x9 - index*0x18` 的 `[par]` 在多轮未注册坏表，说明坏栈表并非当前 publisher 新建的表。
- [~] **当前根因假设**：坏值来自已存在/复用的 guest 栈表内容（旧栈页、临时表或外部初始化快照），随后被描述符在 st=11→12 收尾阶段重新引用；“publisher 写入坏值”“消费 count 越界”均已被当前证据否定。尚未证明具体的栈页生产者/清零者。
- [ ] **下一步**：只读追踪该栈表地址的来源与生命周期（调用者 frame、`[sp+...]` 保存的容器指针、栈页复用/清零时机）；优先在 `0x24eeeb4` 记录 `desc/base/count` 与 fault-time ring 对齐，避免再做无界全堆写扫描。不得掩码 bit0 或跳过坏记录作为修复。


## 继续执行 — 2026-12-06（逐槽MRT格式与稀疏附件）

- [x] GPU最小回归旧代码复现实际六附件格式错配，日志 `/tmp/nxweb-20261206-mrt-formats-red.log`。
- [x] pipeline与render pass共用逐slot目标格式及null洞，去掉末尾未绑定槽；color target writeMask/blend保持原slot语义，pipeline缓存包含完整格式列表。继续保留无附件canvas/default路径及depth-only colorCount0。
- [x] 7项相关GPU测试通过（2.0 s）：六附件RGBA8/RG11B10/R8逐个读回预期颜色；只改第二附件格式时生成独立pipeline；稀疏slot1/3保留位置，3次draw/3个cache entry且GPU错误0。日志 `/tmp/nxweb-20261206-mrt-formats-green.log`。
- [x] 同TLS/O1 wasm、JS-only 44项门禁通过（18.4 s）：`/tmp/nxweb-20261206-mrt-formats-gates.log`（`r1` 一次 `RomFS read timed out` 瞬时失败，单独复跑 1.1 s 通过，判为服务器抖动）。
- [x] 严格 300 s `-mrt-formats` 串行验证（O1，`/tmp/nxweb-20261206-c3-default-mrt-formats-run4.json`）：自然 `stage 12 / task 6`，`mixedTargetPipelines=33`、`depthOnlyPasses=26`；修复后 `pipelineError` 6→0，`mergedVertexStreams=13`。
- [x] 严格轮新暴露并已修复的 GPU 校验缺口：①RGBA32Float 混合需 `float32-blendable` 特性；②9 个顶点流超过 WebGPU 8 缓冲上限（同 stride 的 instance 流两两交织）；③颜色附件别名同一 storage（`targetSlots()` 按 storageKey 去重，pipeline targets 与 render pass 同 shape，`aliasedColorSlots`）；④BC 纹理尺寸须为 4×4 块倍数（分配向上取整，350×256→352×256）；⑤索引 strip 缺 `stripIndexFormat`；⑥属性 offset 非 4 对齐（新增 `copy` 重定位）。
- [~] **剩余首个阻断**：同一 1280×720 RGBA8Unorm 纹理同时作为附件与采样纹理（`[tex-feedback]`，WebGPU 同同步域禁止）。非严格 300 s 基线因 guest 中止未取得完整分布。
- [~] **间歇 guest 野调用（近几轮稳定复现）**：`[nx] guest memory fault: unlifted target addr=0xb5a0bce8 pc=0x24eef84`（`fn_main_14eec60`，`[[x25]]+0x38`）；元素表记录 `x25=0xca674101`（未对齐，邻近元素为 `0xca6741b8` 合法对象 vtable `0x3bb7170`）。**结构已校正（2026-12-06，静态）**：`0x24eec60` 的外层循环以 `x0` 为对象（`entries=[x0+0x10]`、`count=[x0+0x1c]`），每个 entry 的子描述符在 `[entry+0x18]`；崩溃所在的**内层元素表基址是 `[[entry+0x18]+0x88]`**，元素为 16 字节记录且对象指针在 record+0。此前用 `x1+0x18` 解析的 `[s+0x88]=0` 是**错误描述符**，不能据此判断并发发布；`[narrbase]` 的旧观察作废。目前已改为从 `x0` 解析每个 entry 的子表基址并记录 `[narrbase2]`，同时监视首个非空元素表 `[base, base+0x400)` 内 8 字节指针写（`[narr]`）。`[oddp]`（真奇数）显示该二进制常用 bit0 标记（`0x49c9f6d`、`0x9eff88f`、`0x…101`），元素指针可能带标记或处于半更新状态。下一步：核对崩溃元素表的入口状态与写者 `pc/tid`；必要时用物理地址或按元素槽监视。**地址区间修正（已验证）**：模型堆范围为 `0xb5a37830..0xcaa37830`（placement 请求 0x14800000），`0xca674101` **位于模型堆内**（此前误写为“heap 之下”作废）；其首字 `0xb5a0bcb0` 落在 heap 基址前的元数据区（`heap_va-0x2BB48` 附近），形态与 ExpHeap 空闲链表的 next 指针一致 ⇒ **use-after-free（节点已释放/槽位复用）**是当前首选假设。`[narrbase2]` 的 70 条记录全部来自 tid=7，崩溃线程（tid=6）未出现在日志中，说明其调用复用了已记录的外层数组而未重新解析；已改为**每次调用都解析并优先监视“外部元素表”基址**（`[narrext]`），以覆盖崩溃 entry。**入口环终局证据（2026-12-06，`/tmp/nxweb-20261206-c3-default-ring.log`）**：`nx_fault` 新增按宿主线程的最近 16 次入口环（`[ering]`）。崩溃线程最后一次进入为 `a=0x24eec60 x1=0x674e618 st=12`（此前 15 次同入口、`x1` 为 0x674e618/0x674e318），确认崩溃调用确实走 `nx_override` 入口，只是此前配额/阶段门控没采到。对齐对象窗口显示：`0xca674100` 首字为 **0**，`0xca674108=0x3bbf188`（镜像内 vtable 形态），`0xca674128=0xca6741b8`（相邻合法对象）。因此元素指针 `0xca674101 = 0xca674100|1` 更像**带 bit0 标记的指针**；若按 0xca674100 解引用得到空 vtable（本运行时空指针分发会被静默跳过），说明该记录可能指向“尚未就绪/占位”的槽位，消费者却按对象处理。**结论**：优先假设从“堆元数据被当对象”修正为“**带标记/未就绪槽位被消费者当作对象解引用**”；需要确认标签语义（谁把 bit0 置 1、消费者是否应在另一状态才遍历）以及该槽位的生产者。若继续，下一步是在该元素槽（记录+0，动态基址 + 索引）上按运行期解析做写监视，或在 `0x24eec60` 入口按 `x1` 解析出的元素表做全量快照对比。**控制流已厘清（2026-12-06，静态已验证，`part_0054.c:59855-59880`）**：`0x24eec94..0x24eecb8` 由 `x8=[x1+0x18]`、`[x1+0x20]`、`[x0+0x30]` 计算出一个描述符 `x9`（含 min/max 选择），随后读 **`byte[x9+0x98]` 的 bit1**：置位则走 `L_14eeea8` 的“外部元素表”分支（`count=s32[x9+0x80]`、`base=[x9+0x88]`、记录 24 字节、对象指针在 record+0）；否则走 `x0` 外层 entries 分支。崩溃发生在 bit1=1 的分支，说明该描述符确实声明了外部表。**下一步（待执行）**：在 `tools/lifter/probes.json` 为 `0x24eecb8`（分支前）和 `0x24eeeb4`（基址加载前）各加一条探针，记录 `x9/x10/[x9+0x88]/[x9+0x80]`；这会改变 lifter 内容 revision，需要一次全量 relift（自动、按 revision 隔离），但能给出该表在**构造期**的真实写入者与标签来源。若 relift 成本不可接受，备选是在 `0x24eec60` 入口复刻同一描述符计算并监视外部表。**元素发布路径（2026-12-06，静态已验证，`0x24e8d74..0x24e8da4`）**：发布循环从 `[desc+0x80]`/`[desc+0x88]` 取元素表，按 0x18 步长写入记录，其中 **record+0 = `[node+0x20]`**（节点里的对象指针），记录其余字段来自节点 +8/+0xC/+0x10。有效节点给出 `0xca6741b8`，崩溃节点给出 `0xca674101`。**动态监视结果**：模型堆内精确匹配 `0x…101` 形态（高 32 位 0、低 3 位 1、写入地址在堆内，4/8 字节）的存储共 258 条，均为浮点位型等数据，**没有一条等于 `0xca674101`** ⇒ 该字段在本轮**从未被显式写入**的可能性上升（分配后未初始化、沿用堆块旧内容；该值跨多轮稳定，符合确定性分配复用），或经宿主 memcpy 快路径写入。下一步：在发布点 `0x24e8da0/0x24e8da4` 加 lifter 探针记录 `x22` 与 `[x22+0x20]`（需一次自动 relift），并回溯该 node 的分配/初始化路径；不得用掩码或跳过遍历来“修复”。**发布点读取探针（2026-12-07，已验证）**：在 `nx_ld64` 命中 `pc=0x24e8da0` 记录 `node=x22` 与 `[node+0x20]`；24 条采样全部为 `0xca6741b8`，**奇数发布值 0 条**（`[pub]*` 计数 0，独立于采样配额）⇒ 该发布指令本轮从未发布 `0xca674101`。**全堆写入监视（2026-12-07，已验证）**：`[mptr]` 按物理地址覆盖 alias 窗口、匹配 `0x…101` 形态（高 32 位 0、低 3 位 1），并在加入“跨 >1MB”过滤以排除分配器自相对空闲链指针后，305 条命中均为浮点位型等数据，**没有一条等于 `0xca674101`**。**结论**：崩溃槽的坏值既不来自该发布点的读取，也不来自普通/别名 8/4 字节存储；剩余可能是①宿主 `memset/memcpy` 快路径（绕过 store hook）写入、②该数组槽在发布之外被其他记录写入者/生命周期路径复用、③count 与已发布记录数不一致导致读到未发布槽。下一步应覆盖 `nx_override` 的批量拷贝区间（按物理地址匹配上述范围）并对该描述符记录“发布次数 vs 消费 count”；在拿到证据前不改语义。**后续验证（2026-12-07）**：①`[bcopy]`（≤256 KiB memcpy/memmove 源扫描，4 字节步长）仅 3 条命中且均为浮点位型（`0xbef747e1`），无 `0xca674101`；②`[cntcmp]`（发布点记录 `(desc,count)`，消费入口比较）本轮仅 2 条且**无 MISMATCH**，但发布点与消费点跨线程交错，`pub_desc` 可能来自另一描述符，结论有限；③崩溃入口环本轮显示调用发生在 **st=11**（此前一轮为 st=12），消费 count=4、索引=3（`x24=3`、`x19=4`），说明触发发生在装载收尾阶段的并发遍历。⇒ 当前最可能是“外部元素表在装载/场景线程之间缺少同步，消费者遍历到尚未初始化或已被复用的槽位”；仍需一次能稳定捕获该描述符发布历史的探针（例如按描述符哈希保存发布计数表，而不是单个全局）。**按描述符计数表 + 16 字节存储覆盖（2026-12-07，已验证）**：`[cntcmp]` 改用 64 项按描述符哈希表后，崩溃描述符 `desc=0xb64c2928` 显示 `use=4, pub_found=1, pub=4` ⇒ **count 与已发布数一致，不是读到未发布记录**。发现并修复了一个监视盲区：`nx_st128`（16 字节 SIMD/成对存储）**完全不调用 `nx_watch_store`**；已让它在实际写入前把两个 8 字节半字送入监视。即使如此，`[mptr]`（物理地址、跨 >1MB、4/8 字节）与 `[bcopy]`（≤256 KiB 批量）仍未观察到 `0xca674101`。⇒ 该值不通过任何已覆盖的写入路径产生；剩余可能：>256 KiB 的宿主拷贝、`nx_g2h` 直接写、或负载来自未被覆盖的初始化快照。下一步应扫描大拷贝并对 `nx_g2h` 写入路径加区间检查；在此之前不改语义。**写入侧取证已穷尽（2026-12-07，已验证边界）**：`nx_scan_tagged` 已接入 `nx_override` memcpy/memmove 快路径、MapMemory guest→guest 复制、`nvnCommandBufferUpdateUniformBuffer` memmove，带 512 MiB 预算并按上尾段 `[0xca000000,0xcaa37830)` + `0x…101` 形态过滤，结果 **0 命中**；`[mptr]`（同形态、物理地址、跨 >1MB）在同值域过滤下整轮仅 1 条（`0xca290e51`，写者 `pc=0x24e8e00`），仍非崩溃值；新增 `[xptr]` 覆盖**独占存储/CAS**（此前唯一未覆盖的写入入口），整轮 4 条（`0xca237851`/`0xca4bdc41`，`pc=0x225f1c8`），也非崩溃值。⇒ **`0xca674101` 在任何已覆盖的写入/拷贝路径中都没有被观察到**；同时已证实该引擎确实广泛使用 bit0 标记指针（普通写入 `0x24e8e00` 与 CAS `0x225f1c8` 都写过 `…|1` 形态）。下一步方向转为：①确认消费者是否本应对标记位掩码（我们反汇编在 `0x24eef68` 未见掩码，需核对 FDE 副本/调用约定）；②若消费者不应看到标记值，则查列表槽在装载/场景线程间的生命周期与同步（此前 count==published，说明不是简单越界）。在获得新证据前不再追加存储探针。

## 继续执行 — 2026-12-06（深度绑定与depth-only pass）

- [x] 新2项最小回归在旧代码复现实际根因：RGBA8/Depth绑定类型不符、depth-only pipeline误进无深度canvas pass。首轮depth fixture漏传clear参数，只作fixture错误记录；补参数后的red2明确复现GPU附件不匹配。日志 `/tmp/nxweb-20261206-depth-resources-red2.log`。
- [x] 默认纹理按规范化完整WGSL类型缓存，复用公共sample type/view dimension规则；2d-array/cube/cube-array与颜色/深度/整数分离，cube底层为2d六层，各面初始化。浮点白色默认保持；整数默认采用匹配类型的1，深度默认为GPU零初始化。缺失真实纹理仍保留textureUnbound/textureDefaultsUsed计数，不当作真实shadow数据通过。
- [x] 无color但有depth的packet单独分组，pipeline支持colorCount0，按实际depth附件构建/绘制；仅color pass参与canvas fallback blit，depth-only sample count从depth描述读取。合成GPU读回深度0.25，canvas acquisition0；默认资源矩阵颜色/深度/数组读回[255,0,255,255]，cube六面+整数读回全255，6项相关通过（2.1 s）。日志 `/tmp/nxweb-20261206-depth-resources-final.log`。
- [x] 同TLS/O1 wasm、JS-only全部 **43/43 gates passed (13.3 s)**；日志 `/tmp/nxweb-20261206-depth-resources-gates.log`。
- [x] `-depth-resources`严格轮159.854 s，默认exp0、swb0，自然stage12/task6；25808 replay draws、80/80 writes、pipelineErrors=[]、present invalid0。旧Depth/数组/canvas附件错误消除，GPU错误由459降至2（MRT格式1根因+1级联）。实际转换24stream/23523vertex、插值2；textureUnbound=textureDefaultsUsed=721，仍须保留资源内容核验。PNG仍黑，不计300 s/标题通过。证据 `/tmp/nxweb-20261206-c3-default-depth-resources.{log,json,png}`。
- [~] 下一步MRT：实际pass六个color slot格式为RGBA8/RG11B10/RG11B10/RG11B10/R8/RGBA8，pipeline错误复制首个RGBA8格式至全部slot；保留逐slot格式及null洞，测试实际混合格式和稀疏槽。既有A17默认writeback hook本轮swb=0且无[swb]日志，未触发；该hook尚待在标题验收前移除或隔离，不把保留hook的源码称为已清理版本。

## 继续执行 — 2026-12-06（顶点格式与插值接口）

- [x] 失败快照`-pipeline-state`完整164.275 s，取得两对实际VS/PS和原始va/stride：首例va1=0x08000069，为stream1、offset0、NVN signed 10:10:10:2归一化属性，原映射遗漏后错误猜为stream0/offset16/float32x4；另例确实是VS默认perspective、PS明确linear，不是TLS破坏。证据 `/tmp/nxweb-20261206-c3-default-pipeline-state.{log,json,png}`。
- [x] 对0x69逐字段有符号扩展、SNORM端点钳制并转float32x4，保留原始stream前缀/半精度UV，转换字段追加到独立GPU布局；按真实源stride和实际引用的最大index/first/instance数限定读取，GPU buffer上限/越界失败有明确计数与有界诊断。GPU binding index与NVN source slot分离，缓存键含转换源offset/stride及VS/PS身份，避免同program重用误取旧pipeline。
- [x] 修复声明fallback属性的缺失byte width；共用字节宽度也纠正f16计算。插值只按已识别entry接口和同location/同type匹配，把fragment插值限定附到VS输出；保留shader运算、PS语义、整数flat、注释及未知/不匹配接口的显式失败。
- [x] 最小fallback用例旧代码stride0、预期24失败；修复后绿色像素正确。插值旧代码真实GPU匹配失败；修复后线性/默认透视/centroid像素[64,36,64]。packed真实形状（pos/uv均声明vec4、source分别float3/half2）验证4次draw、17次vertex转换、SNORM边界、UV原字节/部分末record、稀疏source slot5、index7/5/6及offset0/4缓存分离。5项相关测试通过（1.7 s），全部 **40/40 gates passed (14.6 s)**；实际接口focused2项亦通过（1.1 s）。日志 `/tmp/nxweb-20261206-{vertex-layout-red,interpolation-red,stage-io-final3,stage-io-gates,vertex-actual-interface}.log`。
- [x] 默认严格`-stage-io`在164.022 s因新深度资源验证错误停止；**自然stage12/task6**、25441 replay draws、80/80 writes，pipelineErrors=[]、vertexConversion=0，实际转换22个stream/23452个vertex，插值链接2次，present invalid=0。已验证两项根因解除，整体GPU错误459（含级联）仍失败，不计300 s/标题通过。证据 `/tmp/nxweb-20261206-c3-default-stage-io.{log,json,png}`。
- [~] 下一步深度路径：dummy缓存仅按维度复用，导致Depth绑定取到RGBA8；缺少2d-array视图、cube创建维度亦需核对。无color/depth-only的packet被送进无depth的canvas pass，pipeline仍有Depth16附件，须支持真实depth-only pass与零color targets；保留显式unbound/unsupported资源计数，不能拿占位纹理替代真实shadow内容验收。

## 继续执行 — 2026-12-06（TLS独立保留区）

- [x] 当前HEAD `0987924`已提交ROM缓存根因修复；已实测自然stage12，但标题仍黑。保留原未提交工作。
- [x] TLS/heap重叠最小回归在旧常量下失败；新TLS/异常上下文放入0x06000000..0x06400000保留区，SDK stack从0x06400000开始，堆预算/arena不变。boot使用TLS slot0，512线程槽各有固定页，slot仅沿既有join完成后回收路径复用，移除无界g_tls_next。QueryMemory明确报告TLS/上下文保留区，GetInfo的SDK栈范围同步。
- [x] ASan/UBSan回归通过（1.914 s）：513页各自隔离、10000次复用、boot页保留、非法slot/内存不足拒绝、全部guest heap canary未改。日志 `/tmp/nxweb-20261205-tls-layout-red.log`、`/tmp/nxweb-20261206-tls-layout-green.log`。
- [x] 同lifter19b2d1c2debbd372 / -O1构建完成；新头文件触发compiler cache2a7b8f0202eacc86下136分片重编，36门禁全部通过（17.7 s）。日志 `/tmp/nxweb-20261206-tls-layout-{build,gates}.log`。
- [x] 默认严格轮154.208 s因2项独立pipeline错误停止：stage11/task3、24961 replay draws、GPU0、80/80 writes；present窗口身份检查通过，**present invalid=0**。680次线程启动复用41页，TLS范围0x6001000..0x6029000，未进入guest堆。PNG仍黑，不计300 s/标题通过。证据 `/tmp/nxweb-20261206-c3-default-tls-layout.{log,json,png,heap.json}`。
- [~] 下一步GPU最小复现：缺失vertex属性fallback字节数导致stride校验失败，及VS/PS interpolation不匹配；此轮已证明两项不依赖旧TLS覆盖，按各自根因处理。

## 继续执行 — 2026-12-05（RomFS缓存预算根因修复）

- [x] 新只读启动快照定位SystemManagers64.0016 MiB来自FileDeviceMgr64.0007 MiB；本地HLE `nx_fs_query_rom_cache`固定返回64 MiB，但`nx_fs_mount_rom`从未使用guest cache，RomFS index/Range读取由宿主维护。公开sead FileDeviceMgr源码只作调用语义参考，本地实际构造/快照确认游戏按查询值分配并长期保留。不能通过改guest堆大小绕过。
- [x] 新ASan/UBSan最小回归在旧实现明确失败（64位cache query值断言），修复只将ROM缓存需求报告为宿主实际需要的0；覆盖输出canary、零缓存挂载、真实HLE open/size/read/close及不存在路径/ROM写入拒绝。修复后通过（0.925 s）。日志 `/tmp/nxweb-20261205-rom-cache-{red,green}.log`。AOC未支持路径不在本改动范围。
- [x] 同lifter19b2d1c2debbd372 / -O1增量构建完成，36项门禁全部通过（12.1 s）；日志 `/tmp/nxweb-20261205-rom-cache-{build,gates}.log`。
- [x] 新默认轮149.271 s严格失败，但**自然进入stage12/task6**；FileDeviceMgr降至0.000740 MiB，328 MiB模型堆返回有效0xb5a37830，11次节点分配均非空、无no-heap/iterate-null。26644 replay draws、GPU0、77/77 writes。新失败为present invalid及2个pipeline根因（vertex offset/stride、interstage interpolation），PNG仍黑，不计标题/300 s通过。证据 `/tmp/nxweb-20261205-c3-default-rom-cache.{json,log,png,heap.json}`。
- [~] 已定位present新失败：原TLS0x0e000000位于guest堆内，先前被未使用缓存遮掩；新布局window0xe2ad1e0，日志109508新线程TLS0xe2ad000清零后109545开始present invalid。TLS单调递增还会越过异常上下文0xe300000。下一步迁入模块/栈之间的独立保留区、按已join才回收的线程slot复用；shader两项另立待办，不掩盖新错误。

## 继续执行 — 2026-12-05（heap探针构建续接）

- [x] 核实上一19b2d1c2debbd372构建在main提升阶段中断，manifest尚未生成、无在运行进程，门禁/场景日志未生成；不计构建或复验完成。旧日志保留为`/tmp/nxweb-20261205-placement-heap-build-interrupted.log`。
- [x] 同源码完整构建完成（19b2d1c2debbd372 / -O1 / 136分片），36项门禁全部通过（13.0 s）；日志 `/tmp/nxweb-20261205-placement-heap-{build,gates}.log`。
- [x] 默认场景完整202.705 s，exp0，自然stage11/task6，24146 replay draws、GPU0、77/77 writes；后台子集PASS，PNG实看仍黑，标题未验收。证据 `/tmp/nxweb-20261205-c3-default-placement-heap.{log,json,png,heap.json,trace.log}`。
- [x] request/result/forward各1条：PlacementMgr0xb9a0b380向OpenWorldStage父堆0xb9a0b250请求0x14800000（328 MiB），返回NULL并传给ModelMgr0xb0fb1d88。之后再次11次no-heap/NULL insert，calc不退出。父堆对象+0x40的size为0x135f4db0（309.956 MiB），其父GameScene size为0x17f405c0（383.251 MiB）；本地构造0x225e0c8确认+0x40存size。因此请求已超过父堆总容量，不能归因于TLS丢值或仅碎片化。上游为何给出过小预算尚待验证。
- [x] 已提交取证里程碑`ff85ad8`，原有未提交工作完整保留。
- [x] 同wasm串行 `-heap-ancestors`完成204.675 s：stage11/task6、24019 replay draws、GPU0、77/77 writes，后台子集PASS。已回读6级祖先：RootHeap3088 MiB→TaskMgr2988.102→RootTask2988.026→System383.254→GameScene383.251→OpenWorldStage309.956。OpenWorldStage free block283.031 MiB。证据 `/tmp/nxweb-20261205-c3-default-heap-ancestors.{json,log,heap.json,png}`。
- [x] `-heap-children`完整201.649 s：stage11/task6、26215 replay draws、GPU0、77/77 writes，后台子集PASS。六级child prefix全部读取成功；RootTask的KingSystem子堆2604.340 MiB是主要占用，另有System383.254 MiB。GameScene其余子堆含Terrain25、Ui28、MemoryResidentActor10、ForBaseProcDual8 MiB。free list已从next(+0xe8)遍历；此前从prev起只能读末块的诊断限制已修正。证据 `/tmp/nxweb-20261205-c3-default-heap-children.{json,log,heap.json,png}`。
- [~] 同wasm串行200 s `-heap-reservations`继续检查KingSystem大额子堆：祖先及>1 GiB分支共享最多12堆，每堆32 free/child上限，无guest写入。日志 `/tmp/nxweb-20261205-heap-reservations-scene.log`。静态已确认guest自身固定调用SetMemoryHeapSize(0xc3000000)，不能假设提高HLE pool就能改变此预算。

## 继续执行 — 2026-12-05（恢复producer指针图取证）

- [x] 复核HEAD f81e6a6及保留工作树；341 MiB wasm仍在，旧/tmp证据已不存在。此前producer-graph缺少当前可验证的最终产物，按中断/待复验处理，不计通过。
- [x] 只读接口当前源码重新验证：3项浏览器用例通过（7.1 s），日志 `/tmp/nxweb-20261205-readback-check.log`。首轮全门禁35通过、R1因RomFS 30 s读取超时失败；相同代码R1单独重跑通过（892 ms），未调超时，相同代码全门禁重跑 **36/36 passed (11.6 s)**，日志 `/tmp/nxweb-20261205-readback-gates-r2.log`。
- [x] 默认200 s `-producer-graph`已完成，exp0，实际24节点全部回读成功；自然stage11/task6、27935 replay draws、GPU0、77/77 writes，后台子集通过，标题仍未验收。证据前缀 `/tmp/nxweb-20261205-c3-default-producer-graph`。
- [x] 实际delegate位于0xb9a0b4c0，包含PlacementMgr=this0xb9a0b380、直接回调0x2c2fba0。对象+0x198为0，+0x1a0线程heap为0xb9a37830；本地指令0x2c3191c把+0x198传给模型创建，不能仅归为Thread TLS问题。
- [x] 静态继续定位0x2c3790c调用heap创建0x2a52160，请求三选一0x14800000/0x0da00000/0x08f00000；0x2c37910写入PlacementMgr+0x198，0x2c37944再写ModelMgr+0x10。下一步验证此路径实际是否执行、返回值与parent heap，尚不能直接断言OOM。正式probes追加request/result/forward三点，每点12条上限，完整重建已启动（revision 19b2d1c2debbd372，上一可验证wasm为b0d307db9b00cb9a）；后续全门禁及200 s默认实测通过脚本严格串行执行，任一步失败立即停止后继步骤。日志 `/tmp/nxweb-20261205-placement-heap-{build,gates,scene}.log`；新增request日志也会触发parent heap只读指针图，与Thread图共用最多4根上限。不修改已生成C。

## 继续执行 — 2026-11-30（producer当前heap生命周期）

- [x] 空heap→11个NULL节点→calc任务不退出的证据已提交`f81e6a6`。TLS返回的Thread对象非空，不能把它直接归为TLS slot丢值，也不凭空补默认heap。
- [~] 修复已有`__nxDump`请求无worker响应的诊断缺口：只读guest VA最多64 KiB，逐4 KiB页用既有nonfaulting转换，拒绝未映射/无效范围；返回自有copy和非一致性标记。独立夹具检查跨alias页、数据生命周期、范围拒绝，并验证真实worker请求。3项focused (2.6 s)和全部36 browser tests (12.4 s)通过；日志 `/tmp/nxweb-20261130-heap-readback-{focused,gates}.log`。
- [~] 默认诊断新增可选`NXWEB_SCENE_HEAP_EVIDENCE=1`：从新no-heap日志动态解析选中cell，最多4个Thread对象前512字节写本机`.heap.json`，每次最多24节点、2跳、96队列项的只读指针图，以确定worker的虚表/任务delegate和其heap来源；无guest状态改写、无native重链接。默认240 s `-producer-heap`已串行启动，wasm仍b0d307db9b00cb9a/O1。首个512字节快照成功，Thread vtable0x3bb4800、name指针0x3642755（ELF静态字符串PlacementMgr）、currentHeap0、delegate+0x100=0xb9a0b4c0；virtual calc0x226d640经delegate虚表调用。指针图扩展已串行启动200 s `-producer-graph`，尚待结果；非稳定性验收轮。

## 继续执行 — 2026-11-30（calc链表空节点）

- [x] 新轮已确定NULL来源：目标sentinel先自链；producer tid575随后 **11次走no-heap分支**，TLS已返回有效线程对象，但其current-heap cell runtime VA0xb9a37a10为0；0次allocated分支。11次插入node=0，第一次old_first为原sentinel，之后为0；随后calc worker tid7进入iterate-null。不是0x68字节节点分配失败，缺口位于当前heap的选择/生命周期，尚不能据此改TLS语义或提供兜底heap。完整244.211 s，stage11/task6、24728 replay draws、GPU0、77/77 writes，fmt49=63/fmt2a=105；后台子集PASS仍不计标题验收。证据 `/tmp/nxweb-20261130-c3-default-calc-node.{log,json,png,progress.jsonl,trace.log}`。

- [x] `-thread-snapshot`完整242.254 s：stage11/task6，25105 replay draws，GPU0、77/77 writes；实际v1快照可用。两次独立近似快照均为worker tid7 runtime PC0x2566684，LR0x2852720、x0=x20=0，sentinel x24=0xb1259de8，x22(offset)=0；sentinel两个链接均0、count11。主线程与另一worker等待calc完成事件，数据符合空节点遍历不收敛，而非guest task6未完成。证据 `/tmp/nxweb-20261130-c3-default-thread-snapshot.{log,json,png,progress.jsonl,trace.log}`。
- [x] 静态确认0x2569624/28初始化sentinel自链；0x2573f40取得0x68字节节点的分配结果，另有0x2573fc8缺少当前heap时直接产生NULL，随后0x2573f90/94无条件插入并加count。**尚未证明实际走哪条NULL来源**，不能改head/跳过节点来绕过。
- [~] 在正式probes.json新增5个有界只读点（init24、allocated40、no-heap24、insert40、iterate-null8），完整relift/-O1构建进行中（revision b0d307db9b00cb9a，三模块136/136按-O1重编和重链接exit0，5点注入已静态核验；全门禁34/34 passed (10.5 s)，日志`/tmp/nxweb-20261130-calc-node-{build,gates}.log`；默认240 s `-calc-node`已串行启动，10 s间隔落盘新节点探针）；保留此前8001fbaecf905caa缓存。新轮70 s已确认目标sentinel runtime VA0xb1259de8最初两链接均指向自己（tid36）；尚待实际节点producer证据，继续区分heap缺失、分配失败和后续覆盖，再修对应runtime语义。

## 继续执行 — 2026-11-30（stage11后段等待）

- [x] 数组层范围修复里程碑已提交`b928e5e`，原有10文件527+/54-未提交诊断完整保留。
- [~] 在JS worker加可选`traceStacks=1`，180 s后每30 s调用已有只读backtrace/thread导出，最多8次；默认关闭，不回写guest。串行240 s默认`-array-layers-serial`验证最终guards版本并采集新等待main调用链，不把黑屏后台子集PASS当标题通过。
- [x] 最终guards串行`-array-layers-serial`完整244.304 s：stage11/task6、25602 replay draws、GPU0、77/77 writes，截图实看仍黑。main后段调用链0x284f34c→0x1e1cee0；静态确认依次提交`ksys::calcEntryJob1/2/3`再等待0x23a03d0，不是输入等待的证据。fmt49=63、fmt2a=102，标题未验收。
- [~] 新只读v1 thread snapshot导出39×u64，逐字段近似采样并由JS立即自有复制；最多512槽、16帧、8活跃线程×11寄存器×16内存word，逐byte走已有非faulting物理地址转换。只在traceStacks开启时调用，不暂停/修改guest；-O1重链接exit0、0/136重编，lifter8001fbaecf905caa/compiler63bb5ca186165810。全门禁 **34/34 passed (10.4 s)**，覆盖snapshot scratch复制、跨alias页读栈和循环边界；日志 `/tmp/nxweb-20261130-thread-snapshot-{build,gates}.log`。默认240 s `-thread-snapshot`已串行启动，取calc worker栈和链表寄存器，避免凭PC猜循环损坏。
- [x] 独立BC4体积shadow能力GPU夹具 **1 passed (1.1 s)**：本机支持sliced-3d，RGBA16_UINT渲染后经buffer按原block字节回拷，mip0/slice3邻block保留64、修改block128、邻slice0；末mip5正确128，GPU错误0。日志 `/tmp/nxweb-20261130-bc-volume-capabilities.log`。生产后端尚未接入shadow，不能消除fmt49计数。

## 继续执行 — 2026-11-30（数组层读取上界）

- [x] 三对实际VS/PS静态解析确认layer来自VS常量UBO字段，分别offset56/64/48，不以固定program/字段硬编码。只识别完整accounted sampler引用、有限cast/round/clamp和规范UBO varying；所有可能vertex分量写入均加入上界，未知/动态写入保留完整view。
- [x] 从**实际已上传GPU UBO快照**读取整数层值，仅缩小arrayLayerCount，保留原base layer和shader index。新GPU夹具旧JS复现scope错误，新JS像素 **[64,96,96]**、view范围[base0,count1]/[0,2]/[1,1]，包括上传后guest内存改写保护；非整数运行值保留4层。
- [x] 14项负例覆盖queries、bulk/component写入、动态嵌套索引、parenthesized写入、指针escape、额外算术、bitcast和UBO padding。首轮负例发现嵌套索引regex漏检，已改为平衡括号扫描后通过；不把该失败版本投入真实游戏。新相关6项GPU测试通过（1.8 s），日志 `/tmp/nxweb-20261130-array-layer-{red,green,green2}.log`。
- [x] 最终guards版本串行全门禁 **32/32 passed (10.2 s)**，日志 `/tmp/nxweb-20261130-array-layer-final2-gates.log`。JS修改无需wasm重链接，仍使用f697d88原生修复的8001fbaecf905caa / -O1产物。
- [x] 默认`-array-layers`完整242.070 s，exp=0，**自然stage11/task6**、24999 replay draws、77/77 writes，GPU/pipeline/unreflected/upload/inline失败0；严格后台子集通过。证据 `/tmp/nxweb-20261130-c3-default-array-layers.{log,json,png,progress.jsonl,trace.log}`。约180..190 s间补充guards回归误与长轮重叠3.7 s，已披露；且guards为启动后补充，本轮仅作功能证据，不计最终版本性能/稳定性验收，须串行新轮。
- [~] PNG实看仍黑，R6/G3不勾。约180 s后draw/present固定28681/16124而CPU steps继续增长；main与tid7均等待runtime VA0xad7e36d8(word1)，tid36已休眠，不能再归因为task未完成。先对新等待点取后段调用栈/事件来源，BC4 block shadow和norm16继续保留显式待办，不改guest状态。

## 继续执行 — 2026-11-30（隐式采样的sampler mip上界）

- [x] 真实sampler116的clamp2..2已证明1024²数组只读mip2，附件写mip3/layer6。新最小GPU夹具在旧JS复现同类scope冲突；日志 `/tmp/nxweb-20261130-sampler-mips-red.log`。
- [x] 所有纹理引用均能对应textureSample/Level/Bias/Grad时，根据**实际已创建sampler**的最大LOD推导读view上界；保留原base mip，未知LOD表达式仍受真实clamp约束，load/query/别名保留原view。显式已知LOD继续用更窄的范围，不改LOD、shader或layer。
- [x] 新GPU回归隐式array采样maxLOD1/0.5均只读mip0..1、写mip2，读回128/96，旧3D fractional回归亦通过；日志 `/tmp/nxweb-20261130-sampler-mips-green.log`。
- [x] query/load/别名负例保留完整view；同原生f697d88 wasm的全部 **30 browser tests passed (10.3 s)**，日志 `/tmp/nxweb-20261130-sampler-mips-gates.log`。
- [x] `-sampler-mips`已核验原mip3 case的view缩为mip0..2；首个错误移到64²RGBA8数组mip0/layer1。整体126.285 s严格失败，stage8/task6、8702 draws，6条GPU消息；另有512²RGBA8及后续R16F数组scope错误，不能笼统宣称整个R16F资源已解除。证据 `/tmp/nxweb-20261130-c3-default-sampler-mips.{log,json,png,progress.jsonl,trace.log}`。

## 继续执行 — 2026-11-30（Sampler对象按值复制）

- [x] 原生dispatcher回归复现：builder设为minFilter3、LOD2..3，复制到新地址再Initialize/Register后，旧实现读回默认值；源builder复用进一步证明旁表不代表对象值。日志 `/tmp/nxweb-20261130-sampler-copy-red.log`。
- [x] 参数改为guest对象内紧凑存储，builder48字节≤预留96、sampler44字节≤预留48，保留device与copied/initialized值；补齐参数读回、compare/finalize，注册时再冻结参数。CPU浮点参数来自v0/v1，未改lifter/guest状态机。
- [x] 包括48字节sampler尾部canary在内，**8项ASan/UBSan全部通过（17.059 s）**，日志 `/tmp/nxweb-20261130-sampler-copy-green.log`。
- [x] -O1增量重链接成功，0/136重编，lifter8001fbaecf905caa / compiler63bb5ca186165810；注册快照getter与writer共用锁，补测sampler回归通过（2.409 s）。全部 **28 browser tests passed (10.5 s)**，日志 `/tmp/nxweb-20261130-sampler-{build-final,gates}.log`、`/tmp/nxweb-20261130-sampler-copy-final.log`。
- [x] `-sampler-copy`已验证真实参数恢复：128.121 s自然stage8/task6、6017 draws、77/77 writes，inline/unreflected/upload/write错误0。mip生成sampler ID97..101的minFilter1、LOD clamp分别0/1/2/3/4；首个数组sampler116为minFilter3、clamp2..2，不再是默认4/0..32。
- [~] 严格轮仍失败，仅捕获R16F 1024²×8数组scope根因+1级联；read view仍mip0..3而sampler只允许mip2，write仅mip3/layer6。接下来对仅有sampler操作的纹理，用实际sampler clamp推导上界；不改变LOD、layer或shader表达式。证据 `/tmp/nxweb-20261130-c3-default-sampler-copy.{log,json,png,progress.jsonl,trace.log}`。

## 继续执行 — 2026-11-29（数组反馈取证与norm16能力边界）

- [x] 旧R8 volume/1D维度错误本轮已解除，当前2类根因均为array资源读写scope；追加实际已创建sampler的min/mag/mip/LOD模式快照，以及最多8条失败RT descriptor/view诊断，避免从NVN ID猜参数。
- [~] `fmt2a`不能仅启用tier1后直接绑定现有filtering布局：本机adapter广告`texture-formats-tier1`，但RGBA16_UNORM仅支持unfilterable-float。旧设备配置回归先失败于feature未启用，尝试原格式接入后真实GPU复现Float/UnfilterableFloat不匹配；已撤回未通过的生产映射，保留fmt2a显式计数，后续需要精确保真且支持过滤的表示方案。
- [x] 独立capability夹具通过：raw upload读回[255,128,64,255]，同原格式附件clear后读回[64,128,255,255]；filtering布局拒绝由error scope捕获并断言。全套 **28 browser tests passed (9.9 s)**。证据 `/tmp/nxweb-20261129-norm16-{red,mapping-failed,capabilities}.log`、`/tmp/nxweb-20261129-array-diagnostics-gates.log`。
- [x] `-array-state`已取证，130.256 s严格失败，自然stage8/task6，GPU22条、仍为2类数组scope根因。相关sampler实际缓存参数均为NVN minFilter4、LOD0..32。fmt49实际是BC4 32³六mip，通过format0x2c RGBA16_UINT view写block；须实现真实block shadow与回拷，不能直接跳过。fmt2a为256²×8数组及64²线性2D。证据 `/tmp/nxweb-20261129-c3-default-array-state.{log,json,png,progress.jsonl,trace.log}`。

## 继续执行 — 2026-11-29（快照锁与日志代理重入）

- [x] `-inline`120..210 s无进展后主动中断（exit130），仅progress/trace，无最终JSON/PNG；不计240 s运行通过。记录时持锁的stdio代理与主worker快照读取存在互等。
- [x] 新最小回归用日志回调重入真实draw_uniform_read：旧提交b1d9548在3 s超时（`inline-lock-red.log`），新代码在锁内复制diagnostic packet、发布draw并释放锁，再记录日志；回调可读到正确快照。7项ASan/UBSan通过（13.410 s）。
- [x] -O1重链接成功，0/136重编，**27 browser tests passed (9.4 s)**；证据 `/tmp/nxweb-20261129-inline-lock-{red,native,build,gates}.log`。
- [x] `-inline-lock`已验证解锁和UBO根因解除：132.252 s自然stage8/task6，8699 draws，77/77 writes，inlineFailures/unreflected/upload/write错误0；真实LOD依次 **0/1/2/3/4**，源kind=inline、独立version1850/1898/1922/1934/1940。原R8 volume feedback及1D/2D错误未再出现。
- [~] 整体严格轮仍失败：34条GPU消息、2类根因（1024² R16F数组和512² RGBA8数组同scope读写），rtWhy fmt49=63、fmt2a=23，绑定维度诊断为空。截图仍黑，标题未验收。证据 `/tmp/nxweb-20261129-c3-default-inline-lock.{log,json,png,progress.jsonl,trace.log}`。新增可选30 s停滞检测保留。

## 继续执行 — 2026-11-29（Inline uniform按draw版本保留）

- [x] 长度修复默认`-uniform-length`仍失败（132.202 s）：stage7/task3，3233 draws，77/77 writes，2条GPU错误（R8 volume feedback+级联）。关键因果证据：draw端LOD已正确为mip1..5对应0/1/2/3/4，但异步上传全部变为最后值4，keys一致。长度修复有效，尚缺版本生命周期。
- [x] 为inline更新后的UBO建立不可变版本，每draw保留当时版本；256字节共享页减少64KiB反复复制，draw前也刷新CPU直接改写页。JS扫描通过加锁导出复制到自有数据，以版本区分上传缓存；不改变draw packet ABI，新增导出保留旧module兼容。普通CPU buffer/secondary命令继承生命周期仍另待核验，不跳过draw。
- [x] 实际GPU回归旧JS将两draw均读为191，新JS正确读回64、128；保留同地址与同batch缓存条件。原生验证旧版本、Finalize后保留、跨页subrange、CPU直接写入刷新、2048槽wrap拒绝旧sequence及未变页共享。7项ASan/UBSan通过（13.252 s）；日志 `/tmp/nxweb-20261129-inline-{red,green,native-final}.log`。
- [x] -O1重链接成功，0/136分片重编，revision8001fbaecf905caa / compiler63bb5ca186165810；全部 **27 browser tests passed (9.5 s)**，日志 `/tmp/nxweb-20261129-inline-{build,gates}.log`。
- [~] 默认`-inline`发生新停滞：120..150 s固定stage5/task6、guest draws2132、replay1813，GPU0；无真实LOD反馈数据，不计通过。已定位新日志位于obj_lock内，wasm pthread fprintf可能代理主worker，主worker同时读快照自旋取锁形成互等（native测试不经过该代理）。终止该轮并把diagnostic packet复制到栈、释放锁后才记录，重链接/复验待进行。
- [x] NVN1D→高度一的2D有本地原生实现及全部shader类型统计支持；独立GPU回归旧代码复现1D/2D错误，日志 `/tmp/nxweb-20261129-one-row-red.log`。表示修复已随27项门禁通过，后段真实绑定结果待验证。

## 继续执行 — 2026-11-29（Uniform更新长度ABI）

- [x] 实际dispatcher原生夹具在旧源码复现：bufsz512、offset32、n16却复制512字节，破坏未请求区；日志 `/tmp/nxweb-20261129-uniform-length-red.log`。
- [x] 修改UpdateUniformBuffer使用a4的update size，a2只限定offset+n范围；零长度不写，非法范围有界日志，不更改guest成功/失败状态。源/目标均经非faulting guest地址检查。
- [x] 6项原生ASan/UBSan回归通过（10.564 s），-O1增量重链接成功（0/136重编）。证据 `/tmp/nxweb-20261129-uniform-length-{green,build}.log`；全套25项浏览器测试通过（9.4 s），日志 `/tmp/nxweb-20261129-uniform-length-gates.log`。默认240 s严格`-uniform-length`已启动，结果待验证。
- [~] Inline命令的源字节生命周期另列待办，不能把长度修复等同完整命令重放。

## 继续执行 — 2026-11-29（命令缓冲区隔离与3D资源）

- [x] 原生真实dispatcher夹具在旧代码复现第65个command buffer串用CB0状态，Finalize未实现。改为按对象分配的加锁hash表，Initialize清空旧状态、Finalize释放；1024对象/4线程/复用回归与既有原生回归 **5 tests passed (9.212s)**，ASan/UBSan无错误。真实LOD360是否由此造成尚待验证。
- [x] GPU最小夹具复现3D离屏目标被fallback blitter当成2D采样；真实present必须使用窗口descriptor serial，不能以最后离屏目标代替。日志 `/tmp/nxweb-20261129-volume-present-red.log`。
- [x] 窗口present导出descriptor serial并按该快照上传/复用真实图像；有真实present接口时不再blit最后离屏目标，3D→2D错误由GPU像素回归复现并解除（绿色窗口/蓝色LUT独立）。volume rowsPerImage改为单slice行数，mip解码边界改为layer终点，RGBA8/RGBA16F三mip末slice像素通过。
- [x] 当前-O1重链接成功（0/136重编），5项原生ASan/UBSan及全套 **25 browser tests passed (8.9 s)**。证据 `/tmp/nxweb-20261129-cb-volume-{build,native,gates}.log`；修复前复现日志 `/tmp/nxweb-20261129-volume-{present,stride}-red.log`。
- [~] 默认`-cb-volume`严格轮 **失败**，130.205 s，exp=0，**自然stage8/task6**，9769 draws、77/77 writes、unreflected/upload/write错误0；新增48条GPU错误，3类根因（R16F数组采样/附件冲突、RGBA8数组同scope冲突、1D绑定2D）。原3D blitter和volume stride根因本轮未再出现，真实标题截图仍黑。证据 `/tmp/nxweb-20261129-c3-default-cb-volume.{log,json,png,progress.jsonl,trace.log}`。
- [x] 发现新根因：`UpdateUniformBuffer(cb,buf,bufsz,off,n,data)`误将bufsz(a2)当作复制长度，a4(n)被误注释为align；本地原生参考明确复制n。实测同VA draw-time LOD为8/4/2/1/0.5，延迟上传变0，VS/PS keys一致；先验证修复越界复制，再处理inline更新按命令顺序保留，不以此次无反馈宣称数据正确。

## 继续执行 — 2026-11-29（采样LOD范围）

- [x] 默认任务自然完成证据已提交`cd9739a`，stage4→6/task6，真实writer 0x2c4afb0，实验回写计数0；当前第一阻塞是R8 32³采样view覆盖写入mip1。
- [x] 新实际GPU回归在旧JS复现相同read/write同scope错误；同期-O1 wasm的既有21门禁通过（`/tmp/nxweb-20261129-lod-red.log`）。
- [x] 加入保守显式LOD分析：只识别literal或canonical vec4-f32 UBO常量索引，immutable let链；其他操作、纹理查询、歧义/动态索引保留原view。取**实际上传UBO前缀快照**及**已创建sampler的clamp**，只限制最大mip，原base不变；不改shader/UBO/LOD、不复制texture或跳过draw。
- [x] 新GPU像素回归通过：同3D存储LOD0→mip1、LOD1→mip2、LOD0.5→mip2读回 **[64,128,96]**，view范围[0,1]/[0,2]/[0,2]，包括上传后guest内存变化、sampler状态再次查询变化的保护；未知数据流6种负例保留原view。当前全门禁 **23 passed (8.8s)**（`/tmp/nxweb-20261129-lod-gates.log`）。
- [~] 默认严格`-lod-o1` **失败**，126.116 s提前结束；自然stage6/task6、3053 draws、77/77 writes，无upload/unreflected/写入错误。实际上传LOD为360、sampler clamp0..32，保守分析正确保留6级，**未解除真实feedback**；另有3D→2D blitter及RGBA16F volume image-stride错误。证据 `/tmp/nxweb-20261129-c3-default-lod-o1.{log,json,png,progress.jsonl,trace.log}`。

## 继续执行 — 2026-11-29（命令缓冲区对象隔离）

- [x] 真实NVN dispatcher夹具在旧源码复现第65个command buffer串用CB0，Finalize未实现；日志 `/tmp/nxweb-20261129-cb-state-red.log`。
- [x] 改为按对象分配的加锁hash表，Initialize清空旧状态、Finalize释放，不改变draw packet ABI。1024对象独立program/UBO、销毁复用与4线程创建检查通过；全部5项原生ASan/UBSan回归通过（8.832 s），日志 `/tmp/nxweb-20261129-cb-volume-native.log`。
- [x] 当前8001fbaecf905caa / -O1 wasm重链接成功，0/136分片重编；日志 `/tmp/nxweb-20261129-cb-volume-build.log`。
- [~] 真实LOD360与CB上限是否有因果关系尚待新默认路径实测，不把独立正确性修复当成标题通过。

## 继续执行 — 2026-11-29（编译配置缓存隔离）

- [x] 最小无游戏数据构建夹具复现旧脚本OPT切换时0/3分片重编（应3/3），日志 `/tmp/nxweb-20261129-build-cache-red.log`。新对象key包含compiler版本/路径、真实编译flags、EMCC_CFLAGS及本地headers内容；同秒头变更不再依赖mtime，保留所有旧缓存。
- [x] 完整夹具矩阵通过：OPT/编译器版本/头内容变化分别触发重编，切回OPT及恢复头内容均复用正确缓存，旧objects保留；日志 `/tmp/nxweb-20261129-build-cache-matrix.log`。
- [x] O0 baseline的JS/wasm/data完整复制并校验SHA256到`build/wasm/revisions/8001fbaecf905caa/O0/`；`OPT=-O1`真实构建exit=0、136/136分片按新flags重编，compiler cache `63bb5ca186165810`，wasm约341 MiB。既有21门禁已通过；日志 `/tmp/nxweb-20261129-optimized-build.log`与`/tmp/nxweb-20261129-lod-red.log`。
- [~] 默认OPT仍-O0；O1为明确标注的构建配置对照，后段实际运行结果待验证，不单凭wasm体积推断性能或完整语义正确。

## 继续执行 — 2026-11-29（MapUnit初始化进度取证）

- [x] 写入修复里程碑`7bba823`已提交，旧采样活锁与写入越界已分别闭环；默认150 s仍stage4/task3，标题未验收。
- [x] 静态确认`0x2775070`路径引用“MapUnitロード開始 過去地形 怨念マージ有効”及MainField。`0x2776b78..0x2776c10`外层按`[resource+0x14]`组数增长w21，内层按`[group+4]`初值逐减x27，步长0x20；调用`0x27a9d10`又逐减x24、步长0x88。结构是有界资源条目处理，实际计数/完成回调仍待新探针验证。
- [~] 按规范在`tools/lifter/probes.json`追加3个只读`[mu]`探针：group、抽样remaining及complete；每点160/200/160条上限，地址明确runtime VA，不写guest状态。完整三模块重建exit=0，136/136分片重编（revision `8001fbaecf905caa`，旧缓存保留）；日志 `/tmp/nxweb-20261129-mapunit-build.log`。当前源码官方门禁/GPU **21 passed (8.5s)**（以 `/tmp/nxweb-20261129-mapunit-gates.log` 为准）；默认300 s严格`-mapunit300`已启动，每30 s写进度JSONL。不把运行时长当作进展。
- [~] 首轮`-mapunit300`进程已不可续接，仅保留30..180 s的`.progress.jsonl`，无最终JSON/PNG，按**中断**处理，不计300 s通过；150 s快照已捕获tid36、resource runtime VA `0xb1f4db40`的20组循环完成。注意`[mu] complete`只代表该分组循环出口；静态后继`0x2776c24..0x2776c34`仍会推进外层resource索引，尚非整个MapUnit函数/guest task完成。
- [x] `-mapunit300r2`已取得关键默认路径证据：`exp=0,swb=0`，tid36在runtime PC **0x2c4aed8写5、0x2c4afb0写6**（实际task物理地址0xb5101430），随后watchdog自然到**stage6/task6**。此前默认stage4等待已经解除，原“必须强制3→1才会完成”的结论不适用于当前CPU修复构建。`[mu]` group160/item200达到上限，complete80未达到上限；只把80条分组循环出口当作该阶段证据，不把抽样条数当完整资源数。
- [~] 整体严格轮仍**失败**，233.768 s因GPU错误提前结束，不计300 s完成：3350 draws、6700 support、3403 bound、77/77 writes applied、unreflected/upload/write失败0。32³ R8在同pass采样+写mip1导致1条根因及1条级联错误；`renderTarget=63`（BC4）仍有明确待办。证据 `/tmp/nxweb-20261129-c3-default-mapunit300r2.{log,json,png,progress.jsonl,trace.log}`。
- [~] 下一GPU根因已定位到明确shader数据流：PS `7ae747c2…`唯一纹理引用为`textureSampleLevel`，LOD来自c3 UBO的vec4[15].x；读取view覆盖mip0..5，写附件仅mip1。须取真实UBO LOD与sampler clamp，只有证明读取范围不包含写入mip时才缩小采样view；不复制占位资源或跳过draw。尚未到标题，不勾G3/R6。


- [~] 后续性能对照准备（缓存源码候选尚待实际游戏构建）：最小无游戏数据构建夹具复现旧缓存切换OPT时0/3分片重编（应为3/3），日志 `/tmp/nxweb-20261129-build-cache-red.log`。编译器版本/选项与本地头文件内容加入独立对象缓存key，保留所有旧objects；夹具还暴露同秒头文件mtime判断不可靠，改用内容hash，切换/复用/编译器版本/头变更矩阵已通过（`/tmp/nxweb-20261129-build-cache-final.log`），补充头内容恢复后复用的检查。当前实际游戏轮仍使用未改变的-O0 wasm，不以源码中的OPT声明代替已编译产物证据。

## 继续执行 — 2026-11-29（延迟纹理写入快照与发布）

- [x] CPU位域修复提交`d9351b3`；新默认轮已离开随机采样活锁，但126.499 s发现128×128×1 BC3目标收到64×64×16写入，严格检查失败。当前仍stage4/task3，未到标题。
- [x] 新最小回归先复现旧源码同类越界：记录数组纹理写入后复用guest对象，旧drain解析成128×128×1二维纹理；同时原生真实dispatcher回归失败于view字段。日志 `/tmp/nxweb-20261129-write-{red,native-red}.log`。
- [x] 写入ring保持72字节，用原padding字保存descriptor serial；写入时冻结完整descriptor/view，level/layer复用公共view解码。v2按record seq=reservation+1 release发布，JS遇到未完成slot等待，避免count先增导致半写记录。新增导出版本号，旧module保留明确兼容路径；v2缺少serial不退回可复用指针。
- [x] JS统一写入/复制存储创建的真实target/depth/mips，并把dimension/depth/mips加入资源key，避免同storage/宽高/格式的二维与数组/3D资源碰撞；image stride逐block row重排，保留任意padding、mip/layer与压缩块布局。非法region/data显式计数并输出最多8条诊断，严格启动测试拒绝这些原因，不缩小区域或静默跳过。
- [x] 首轮新源码原生ASan/UBSan **4 tests passed (8.015s)**，包括write快照/view、窗口、六面view及233组布局；GPU相关6项通过（2.0s）。扩展后的GPU回归覆盖未发布slot、同地址不同extent，以及BC3数组与非整行image padding。当前源码 **20 passed (9.4s)**，日志 `/tmp/nxweb-20261129-write-gates.log`；原生合法array/view fixture重测通过（2.003s）。
- [x] 当前revision `d5aa58438ca5d552`重链接成功、0/136分片复用，日志 `/tmp/nxweb-20261129-write-build.log`，新增write版本导出已包含。
- [x] `-writes`严格新轮**失败**，89.585 s提前停止：GPU错误0，但写入2/12明确报`textureWriteTarget`，均为target3一维数组（4×1、format37）；37条记录中35条上传，未把拦截非法上传计成通过。最近8条快照显示3D R8 32³等原始对象身份已保留；证据 `/tmp/nxweb-20261129-c3-default-writes.{log,json,png}`。
- [x] 核对本地参考`nvn_mtl.m::tex_desc`与`nvn_tex.c::shape`：target3按height为层数、物理height=1创建二维数组。补齐相同表示及decode输出高度，多层GPU回归要求形状[4,1,3]与蓝通道[30,60,90]；当前源码全门禁/GPU **21 passed (9.7s)**，日志 `/tmp/nxweb-20261129-write-array-gates.log`；默认150 s严格`-write-array`已完成，guest state实验关闭（结果如下）。

- [x] `-write-array`完整152.638 s：1803 draws、3606 support、1803 bound，**76/76写入应用**，GPU/pipeline/unreflected/upload/写入失败均0、reasons={}，真实present与尺寸断言通过。旧BC3越界和target3缺口本轮未再出现。证据 `/tmp/nxweb-20261129-c3-default-write-array.{log,json,png}`。
- [~] 整体加载验收仍**失败**：stage4/task3，截图仍黑，不勾R6/G3。tid36已进入后续资源初始化，后段PC分布`0x27ac7a4/0x27ae9ec/0x27aa640/0x2a04520/0x27af98c/0x27add9c`，`wait=0`，等待地址随资源变化；`[bt]`含`0x27a9db4→0x2776be8→0x1f5cea4→0x1e16138`。下一步静态核对该循环边界与进度字段，再做有进度快照的后段默认轮，不把延长运行本身算进展。
- [x] 本节点按纹理写入修复提交，保留stage4负面证据、source字节生命周期后续核验项及所有原有未提交诊断；无游戏数据/日志/截图入库。

## 继续执行 — 2026-11-29（BFXIL位域与默认加载任务）

- [x] 复核最新默认`-window-submit`日志：标题job tid36已通过unit就绪轮询（`[tx]`/`[tx2]`各1次），之后持续活跃于runtime VA `0x29ec620..0x29ec9c0`及其调用者`0x29eae34`，`wait=0`；此前“仍卡在LightEvent等待”的推断不适用于当前构建。
- [x] 静态确认`BFXIL`翻译错误：真实`bfxil w13,w12,#9,#23`应保留浮点指数并把源bits9..31放到目标bits0..22；当前emitter却用`0xfffffe00`同时清/写目标bits9..31，破坏指数。该路径正在生成随机采样数据；其与加载任务不返回的因果关系**待实测**，不强改guest task状态。
- [x] 独立Unicorn差分先复现旧源码：**1632/2501通过、869失败**，涵盖32/64位BFXIL/BFI边界、重叠/零寄存器及float mantissa构造，日志 `/tmp/nxweb-20261129-bitfield-red.log`。修正BFXIL写入mask为低width位，BFI仍保留偏移mask；新源码 **2501/2501全部通过**（`/tmp/nxweb-20261129-bitfield-green.log`）。
- [x] 静态进一步收敛：调用者`0x29eae34..0x29eaeb0`检查样本是否重复，拒绝分支`0x29eaea0`先减后加w21，计数不增长并重试；随机数据失真可使此循环不收敛。与本轮长期活跃PC吻合，默认加载能否解除仍待新wasm实测。
- [x] 既有CPU回归同过：整数/内存19/19、浮点20/20、标量转换1132/1132；证据 `/tmp/nxweb-20261129-bitfield-{arith,fp,convert}.log`。
- [x] 完整三模块relift/构建exit=0、136/136分片重编，独立revision `d5aa58438ca5d552`，旧revision缓存保留；日志 `/tmp/nxweb-20261129-bitfield-build.log`。实际random路径新生成C已核对使用低23位mask `0x7fffff`。
- [x] 当前新wasm官方六项+GPU回归 **18 passed (8.2s)**，日志 `/tmp/nxweb-20261129-bitfield-gates.log`。
- [x] 新wasm默认真实复验（`-bitfield`）确认旧随机采样活锁已解除：tid36后段不再停在`0x29ec620..0x29ec9c0`，转入`0x2ad0328`/`0x227fbe8`及资源等待，`[cp]`0条；但**严格检查失败**，126.499 s因新增GPU错误提前终止，1261 draws、2522 support、1261 bound，默认仍stage4/task3，未到标题。BC3目标128×128×1收到64×64×16写入；pipeline/upload计数0不代表该异步writeTexture合法。证据 `/tmp/nxweb-20261129-c3-default-bitfield.{log,json,png}`、`/tmp/nxweb-20261129-bitfield-scene.log`。新增可选加载断言`NXWEB_SCENE_REQUIRE_LOAD_PROGRESS=1`要求stage>4且exp=0，本轮未通过。
- [x] BFXIL修复作为独立CPU里程碑提交，差分/全量构建/18项门禁通过，保留真实启动失败边界与全部原有诊断。
- [~] 下一节点：纹理WriteTexels仅记录可复用对象指针，延后drain时读到别的descriptor；同时view level/layer偏移仍是旧布局、ring先发布count后写payload。先加对象重用与有界区域诊断/回归，核对真实写入身份，不靠缩小region或跳过上传掩盖。

## 继续执行 — 2026-11-29 上午（真实窗口present与Acquire结果）

- [x] 权限恢复后重测：本地监听成功，独立Chrome启动 **1 passed (829ms)**，日志 `/tmp/nxweb-offline-restored.log`；此前环境阻塞解除。
- [x] 本版官方六项+GPU回归 **17 passed (9.7s)**，日志 `/tmp/nxweb-20261129-window-restored-gates.log`；这次是当前present源码的结果。
- [x] 首轮`-window`真实present身份断言已通过：8条记录中index0/1分别稳定对应真实1920×1080 RGBA8的0x111cd000/0x11a3d000、固定serial1/2，与首帧pool/Initialize一致。整体严格检查仍**失败**：95.59 s遇到1条`Destroyed texture ... IOSurface ... used in a submit`提前结束，503 draws，stage4/task3；不计150 s完成。证据 `/tmp/nxweb-20261129-c3-default-window.{log,json,png}`。
- [x] 静态定位与最小GPU复现：`render`在提交包含canvas当前texture的encoder前先`await probeTarget`；真实RGBA8窗口使读回跨浏览器task，canvas texture在提交前失效。新增真实HTML canvas+强制异步readback回归，旧源码按同一Destroyed texture错误失败（`/tmp/nxweb-20261129-canvas-red.log`）。改为先submit绘制、再异步probe，读回也由上一帧变为本帧结果；GPU实际像素 **[64,128,255,255]**，官方六项+GPU回归 **18 passed (8.4s)**（`/tmp/nxweb-20261129-canvas-gates.log`）。
- [x] 修复后默认150 s严格复验（`-window-submit`）**通过**：elapsed=152.589 s，1815 draws/frames、3630 support、1815 bound，unreflected/upload/GPU/管线错误均0、reasons={}；8条真实present记录保持两张1920×1080 RGBA8的固定身份，`initHistory.bad=[]`。证据 `/tmp/nxweb-20261129-c3-default-window-submit.{log,json,png}`。截图仍黑、stage4/task3，**未到标题，不勾G3/R6**。

- [x] 静态与实测日志闭环：`-layout` 同一window/tex首次present为真实RGBA8的0x111cd000/1920×1080，注册加载/UI纹理后却变为0xa136ae00/1280×720。根因是`tex_reg_window`按RGB10A2/尺寸猜测并优先于真实对象；此前“present身份正确”的结论不适用于该路径。
- [x] 移除两个registry猜测入口。WindowBuilder在SetTextures时复制最多4个texture指针；WindowInitialize复制builder并冻结实际对象descriptor serial；present只读该window/index的快照，不受调用方数组/builder复用或相似纹理注册影响。补齐相关getter/interval/finalize，每个window独立Acquire索引。
- [x] 修复Acquire返回值：NVN Window/Queue Acquire的SUCCESS是**0**、NATIVE_ERROR是**1**，旧HLE一直返回1。现在有效window返回0，缺失/已Finalize的window返回1；Sync仍由既有HLE置就绪，不强改guest场景状态。
- [x] 直接编译真实`nvn_hle.c` dispatcher的原生集成回归通过：复制builder、调用方数组清空、1280×720 RGB10A2 decoy注册后present身份不变；两/四缓冲循环索引、两种Acquire成功码与Finalize错误码均验证。全部runtime **3 passed (5.84s)**（含233组C/JS布局、ASan/UBSan与六面view），shader **3 passed**。日志 `/tmp/nxweb-20261129-window-{native,runtime-all,shader}.log`。
- [x] 新wasm构建 exit=0、0/136 parts复用，日志 `/tmp/nxweb-20261129-present-build.log`。当前受限环境不能hard-link外部runtime tables，也不能写SDK cache锁；构建输入增加原子copy fallback、编译器缓存默认复制到工作区（尊重显式EM_CACHE），重试成功，未修改外部数据或旧lifter缓存。
- [x] 早先环境阻塞已复核并解除：受限环境曾在127.0.0.1:8080监听报`listen EPERM`，独立离线Chrome也在launch阶段SIGABRT，均未执行断言；恢复权限后已完成上列当前源码浏览器回归与真实150 s检查。旧失败日志 `/tmp/nxweb-20261129-window-gates.log`、`/tmp/nxweb-offline-launch.log`保留，不作为代码失败或通过证据。
- [ ] 下一步回到默认stage4/task3的加载任务门控，先对照现有A17静态链与当前证据定位停滞原因；真实present正确不等于场景已推进。后续exp23后段只用于取证32³ R8读写反馈/BC4附件问题，不替代默认启动验收，不猜测或强改guest状态。
- [x] 本节点源码与验证记录作为真实window/present生命周期里程碑提交；保留全部原有未提交诊断，未加入游戏数据或构建产物。上轮`-layout600`只有启动日志，未生成JSON/PNG完成证据，按中断处理，不计600 s稳定性；早先审查补丁 `/tmp/nxweb-20261129-present-milestone.patch`已落入工作区，不要重复apply。既有关键提交`2a4484e`、`7a9f3ce`已存在。

## 继续执行 — 2026-11-29（纹理分配与解码footprint统一）

- [x] CPU根因修复节点提交 `2a4484e`，保留所有原有未提交诊断；默认真实纹理无零尺寸，后续继续核对分配。首帧记录确认两张1920×1080 RGBA8目标`flags=1`（非linear），第二张offset=8,294,400、pool总长16,588,800；JS分块footprint每张需要8,847,360，第一张越入第二张的存储范围 **552,960 bytes**。这是分配/解码范围不一致的证据，尚不等同黑屏的唯一根因。
- [x] 实现C公共footprint：按format/block、target、mip、layer、packaged/minimal与linear stride计算StorageSize/Alignment；builder和texture均从可复制guest state读取。同步JS的MSAA物理宽度（原来只计物理高度）。未知format与未实现sparse tile padding有界日志，不借尺寸回退掩盖。保留MIT/zlib来源说明，未提交游戏数据。
- [x] 跨语言回归 **233组descriptor一致**，包含实际1920×1080 / 1280×720占用8,847,360 / 3,932,160字节、全format编号、1D/3D/cube/array/mip、BC/ASTC、linear/packaged/minimal和2/4/8x采样；C用ASan/UBSan。与既有view测试合计 **2 tests passed (4.2s)**，日志 `/tmp/nxweb-20261129-layout-native.log`。不声称sparse tile与CPU多采样解码已实现。
- [x] 默认三模块增量构建 exit=0（沿用revision432362f493b79c72、无需relift），官方/17项GPU回归 **17 passed (8.3s)**；日志 `/tmp/nxweb-20261129-layout-{build,gates}.log`。snapshot新增首8次Initialize记录，避免把加载/UI目标误当交换链。
- [x] 默认150 s实测通过（`-layout`）：**1904 draws,3808 support,1904 bound,unreflected/upload/GPU错误0,reasons={}**，stage4/task3。两张实际window RGBA8 Initialize均1920×1080、offset0与8,847,360，pool总长**17,694,720**，与新footprint一致且不再重叠；`bad=[]`。证据 `/tmp/nxweb-20261129-c3-default-layout.{log,json,png}`。截图黑，未到标题。
- [~] `-layout600` 后段轮中断，未产出完成证据（见上节）。另由本轮`[pres]`确认新的独立身份错误：同一window tex首次present解析0x111cd000/1920×1080，后来无纹理重建却被RGB10A2启发式改指0xa136ae00/1280×720；这是加载/UI源，不能视为交换链。下一节点移除按format/size猜测present，记录窗口创建时的实际纹理快照并加decoy回归。

## 继续执行 — 2026-11-29（零尺寸根因：标量FP转换）

- [x] 最新默认150 s（`-dims`）严格检查通过：**1787 draws,3574 support,1787 bound,unreflected=0,uploadFailed=0,gpuErrors=0**；stage4/task3，无标题。尺寸日志确认零值已由guest传入：SetSize2D lr=`0x22593c0`，SetWidth/Height lr=`0x2289e2c/0x2289e40`，RGB10A2窗口初始化lr=`0x2296e48/0x2289b9c`。证据 `/tmp/nxweb-20261129-c3-default-dims.{log,json,png}`。
- [x] 静态闭环找到CPU翻译根因：`0x1e56444..0x1e5645c` 写入1280×720整数位；`0x1e550e8`以S寄存器载入，`0x1e55100/104`执行`scvtf s8,s1 / s9,s0`。旧生成C却为`(float)((int64_t)c->v[1].fs[0])`，把整数位解释为极小float后转成0。`ucvtf`同类路径及SIMD目的FCVT也混淆数值/位表示；不能靠display尺寸回退修复。
- [x] 修正scalar SCVTF/UCVTF读取S/D整数位与32/64位宽、固定小数位缩放；FCVT按各舍入模式输出整数位并饱和NaN/溢出，清除scalar结果上方位；GPR目的同用有界转换。新增汇编fixture与Unicorn寄存器结果差分 **1132/1132**；既有FP **20/20**、整数/内存 **19/19**。默认FPCR下验证结果位，尚不声称FPCR动态舍入或FPSR异常标志完整实现。日志 `/tmp/nxweb-20261129-{fp-convert,fp-existing,arith-existing}.log`。
- [x] 三模块完整relift、136个parts/extras编译与链接均已完成，exit=0，日志 `/tmp/nxweb-20261129-scalar-build.log`。构建脚本按lifter/probes内容hash使用 `build/lift/revisions/<hash>/<module>` 和对应独立objects；旧共享生成目录全部保留，避免人工删目录及误用旧C。本轮revision `432362f493b79c72`，`bash -n`通过，开发规范的旧删目录要求已同步为独立revision缓存；native fixtures补齐单线程host/probe链接支持，不改变production语义。
- [x] 完整128位SIMD差分1132/1132、既有FP20/20与整数19/19通过；新wasm官方六项+GPU回归 **17 passed (8.1s)**，日志 `/tmp/nxweb-20261129-scalar-gates.log`。默认150 s带非零尺寸断言 **通过**：1771 draws、3542 support、1771 bound、unreflected/upload/GPU错误均0，`initHistory.bad=[]`。追踪目标seq494/495从0×0恢复1920×1080/854×480，后续seq513/514为1280×720/854×480，所有初始化有效。证据 `/tmp/nxweb-20261129-c3-default-scalar.{log,json,png}`；默认仍stage4/task3，截图仍不是标题，不勾G3。
- [x] **身份边界修正**：历史`tgt`地址0x9efe118/150是加载/UI路径追踪目标，当前出现不同尺寸与重建，不能把它们直接等同交换链两张纹理；即使非零尺寸已经动态验证，同pool/offset也不能据此认定二者需要独立存储。真实present身份继续单独核对。
- [~] 后续32³ R8读写冲突取证已加：最多8组`[tex-feedback]`记录真实texture绑定、同guest存储附件、mip/layer及shader变量引用次数，经snapshot导出；默认轮未触发，不改变资源/绘制。下一步在修复后的后段packet上判断实际反馈与未使用binding，不盲目复制/替换资源。
- [ ] 下一C3布局缺口：零尺寸修复后，仍需统一C GetStorageSize/Alignment与JS texLayout的分块/mip/format footprint；当前C一律w*h*d*4、alignment4096，不能支撑真实分配/别名边界。先核对首帧分配，再按布局公式修复并加跨语言回归。
- [ ] 最新GPU后段轮 `-support600` 在297.6 s、stage7/task2失败：5706 draws、11412 support、6285 bound、unreflected=0、upload/pipeline失败0；cube类错误未出现，新增32³ R8同pass读写使用冲突（2条含级联）。须在CPU修复后的真实packet上核对subresource/同步需求；BC4附件跳过仍待核对。证据 `/tmp/nxweb-20261129-c3-exp23-support600.{log,json,png}`。

## 继续执行 — 2026-11-29（真实纹理绑定与附件视图）

- [x] 实现 NVNtextureView 的16字节 setters/getters/Compare，按本地参考 `view_t` 修正 pool view 解码的字段偏移；原 SetLevels/SetLayers 等此前落入空桩。SetRenderTargets 把 a3/a5 真实 view 合入24-word快照，不改 draw packet ABI；默认三模块增量构建 exit=0，日志 `/tmp/nxweb-20261129-views-complete-build.log`。
- [x] 反射保留 texture handle/cbuf_slot/type，从 handle 低14位 word offset 解码 NVN c2 的 combined/separate table 槽号，优先使用真实槽而非资源 binding 排名；本地缓存 **7628/10047** 项更新。旧 manifest 保留兼容路径；未知 handle 未臆造槽号。新增最多8个完整维度不匹配 draw 证据，经 worker snapshot 导出。
- [x] 采样 view 按每次绑定的 target/level/layer/swizzle 单独缓存，与附件 view 共享同一 GPUTexture；保留 render-target mip 数，viewport 使用所选 mip 尺寸。原生 ASan/UBSan view快照测试 **1 passed**，shader反射 **3 passed**；官方六项加新增/既有 GPU 回归共 **14 passed (8.4s)**，日志 `/tmp/nxweb-20261129-view-gates.log`。真实像素验证稀疏槽5不误取槽0，以及同一 cube 存储不同面/mip 写入后分别采样红/绿；C快照验证6个面不互相覆盖。
- [x] exp23 300 s 完整轮（`-slots`）严格检查通过：**draws=4782,bound=4782,unbound=0,uploadFailed=0,gpuErrors=0,reasons={},pipelineErrors=[]**；采样阶段0→4→5、task3。证据 `/tmp/nxweb-20261129-c3-exp23-slots.{log,json,png}`。本轮只覆盖加载早段，尚不能证明后段 MRT/标题路径已修复，exp23 不算默认启动验收。
- [x] `e37cde2` 提交本轮已验证的 view/反射修复；原有未提交诊断内容保留。600 s上限轮（`-views600`）约5.2分钟在stage7/task2遇错结束，**6516 draws,7890 bound,301 GPU errors**，无upload/pipeline失败。完整证据确定 PS反射 `type=261,handle=8,cbuf_slot=-1,texture_slot=0` 对应cube-array指令，实际槽0为64² RG11B10 cube6层；`tex_queried=[]`，这一处不是缺少离线QuerySamplerType答案导致。另有同cube绑定2D的错误。证据 `/tmp/nxweb-20261129-c3-exp23-views600.{log,json,png}`；本轮未通过，不计600秒稳定性。
- [~] 按本地参考 `nvn_mtl.m::tex_fit`，实现兼容2D存储的采样指令view：单cube→单元素cube-array，非array2D指令→首选层；保留真实mip/layer/swizzle，仍共用原GPUTexture。3D/2D不兼容不转换，不改shader/不代入占位图。新增同cube的2D/cube-array双指令实际像素读回 **[255,0,0,255,0,255,0,255]**，同时断言3D仍不被变成2D。官方六项+既有回归14项通过；新fixture补齐getModule接口后单项通过（source未再修改），合计15项。日志 `/tmp/nxweb-20261129-fit-{gates,test}.log`。`-fit600` 后段轮正在串行运行。
- [x] 兼容view提交 `e470350`，文档、reference PIN与真实失败边界同步保留；构建/浏览器未与长轮并行。
- [x] `-fit600` 约5.0分钟再次在stage7/task2遇错：**6894 draws,8653 bound,textureViewFits=2,39 GPU errors**。此前cube-array根因不再出现；唯一根因是cube view用于2D binding，`bindingDiagnostics=[]`说明不是guest draw绑定。静态定位最后目标fallback blit直接取canonical cube view；已改为该附件实际面/mip的2D view，不改绘制/guest状态。`renderTarget` 跳过63次，根因`fmt49`（BC4）另记待核对，不能忽略。
- [~] 新增 `support_buffer` 专用host数据：本地203个WGSL读取support字段，部分除以render scale；原unreflected路径全零导致除零。严格识别生成WGSL的8字段schema，按紧凑scalar数组布局（scale offset84、stride4、73项）填1，其余保持默认0；不套用MSL的192/16偏移，不借用guest UBO，未知schema继续显式计为unreflected。VS/PS读取首/中/末scale真实像素 **[64,128,255,255]** 回归通过；独立cube-array测试同过（2 passed,1.3s），本次尺寸诊断三模块增量构建 exit=0；官方六项+GPU回归16项通过，新fallback-present fixture补齐模块heap接口后单项通过（runtime未修改），合计17项。fallback真实像素同为 **[64,128,255,255]**，且单一GPU存储/一个blit/无replay错误；日志 `/tmp/nxweb-20261129-{dims-build,support-gates,present-test}.log`。

- [~] 尺寸取证已构建，默认路径150 s轮（`-dims`）已完成：`[nvn-size]` 最多16次零值SetSize2D/SetWidth/SetHeight及12次零尺寸Initialize，记录builder/texture VA、尺寸、pool/offset与lr/tid，不改guest值。现有300 s日志仅61个首次override，未见`0x4321c80`，不能断言默认分辨率空桩是本轮根因；另查到vi的GetDisplay(Logical)Resolution为`0x43aaf90/0x43aaf10`，尚无实际调用证据。
- [ ] 通过完整门禁后运行带尺寸日志的600 s严格轮，继续核对GPU与状态机证据；标题、大高原、A17 writer及默认路径验收仍未完成。view格式重解释和depth/stencil采样aspect尚未实现，按真实错误推进。

## 本轮执行 — 2026-11-28（C3 uniform 绑定与 A17 证据）

- [x] 阅读开发规范、ROADMAP、执行计划与最新迭代；核对当前分支 `wip/a17-diagnostics`。保留会话开始前的全部未提交诊断改动与配置删除，不将其混入本轮提交。
- [x] 构建/门禁基线：默认三模块增量构建 exit=0；官方 r0/r1/r2/gpu/r3/r4 **6 passed (6.0s)**。构建与门禁日志 `/tmp/nxweb-20261128-build.log`、`/tmp/nxweb-20261128-gates-baseline.log`。未删除或 relift 生成目录。
- [x] C3 绑定修复：本地参考 `totk_xlate/Service.cs::Reflect` 确认 cbuf 槽 3–16 → NVN 索引 0–13；`translate_wgsl.py` 将 `.res.json` 槽信息合并为资源表 `cbuf_slot`，支持 `--refresh-reflection` 更新旧缓存，续跑也会升级缓存；本地 **9744/10047** 项获得映射。不再用 SPIR-V binding 查 UBO。manifest schema 1 增加可选字段，不改 C/JS draw packet ABI；旧 manifest 需执行上述刷新命令。
- [x] 合成数据验证：Python 2 项通过（稀疏槽/绑定重编号、无需 inventory/translator 的幂等迁移）；Chrome 2 项通过（VS 槽5→索引2、PS 槽3→索引0、stage 隔离、PS binding shift、保留槽/缺失反射不误用 UBO）。真实 WebGPU 像素读回 **[51,153,255,255]**。日志 `/tmp/nxweb-20261128-uniforms.log`。保留槽、未反射槽、未绑定和上传失败均单独计数，日志最多 32 条。
- [x] 默认启动 150 s：`bound=2536,unbound=0,uploadFailed=0,draws=2536,skipped=0`；明确日志 `stage=0 binding=1 cbuf=3 index=0 guest=0xa066e000`。阶段停在 `st=4,d40=3`，与已记录的默认门一致。截图顶部出现彩色条纹，内部阈值>8像素 **7.885%**（旧黑屏截图 0.00046%，差异不是边框造成）；仍不是标题。证据 `/tmp/nxweb-20261128-c3-default.{log,json,png}` 与 `.png.metrics.json`。
- [x] exp23 300 s 第一轮取证完成：`draws=32247,bound=53995,unbound=0,uploadFailed=0`；stage `11→12→0`、d40 `2→6` 再次出现，`[d8x]` 仍 0 命中，不能据此确定 writer/根因。截图仍为条纹（8.141% 非黑），不是标题。日志 `/tmp/nxweb-20261128-c3-exp23.{log,json,png}`。
- [x] **GPU 验证盲区确认，修正旧的“无 GPU 错误”结论**：新增 `uncapturederror` 总计数及最多 8 条不同完整消息，通过 replay snapshot 导出；上述 exp23 实际记录 **54440** 次验证错误，首类为 `Color target has no corresponding fragment stage output but writeMask ... is not zero`。原定向测试虽 2 passed，但只说明原有 JS/上传断言通过，不能作为 GPU 绘制健康证据。默认 150 s 轮开始于观测器加入前，亦不声称 GPU 无错误。
- [x] C3 管线修复与合成验证：按 WGSL fragment 返回值/返回结构体的 `@location` 设置各颜色 attachment 的 writeMask，未输出的槽置 0，保留深度绘制；使用 `createRenderPipelineAsync`，验证拒绝在缓存/提交前变为显式错误，避免缓存 invalid pipeline。Chrome 深度-only、稀疏 MRT 真实像素读回及非法格式必须 reject 的回归 **1 passed (1.3s)**；其余官方六项+uniform 两项同构建 **8 passed**。日志 `/tmp/nxweb-20261128-fragment.log`、`/tmp/nxweb-20261128-pipeline-gates.log`。
- [x] exp23 第二轮严格断言按预期暴露失败，证据 `*-exp23-pipeline.*` 保留：提前验证拒绝旧的“默认顶点布局占位管线”，旧 readiness gate 因依赖它导致 `draws=0`；另有 **10** 条 GPU 错误（32³ 的 CPU texel write 被创建成 2D、fragment 18/19 张纹理超过未申请的默认16限制）。阶段仍达 `12→0,d40=6`，说明此轮状态推进不证明渲染正确。
- [x] 上述问题已实现并通过合成/官方验证：shader 配对只登记 keys，真实 GPU 管线在 draw packet 带上实际顶点/附件状态时创建；修正顶点参数解析提前停在 `@location(...)` 右括号的问题；支持 vertex_index-only 绘制；CPU texel write 按 target/depth 创建 3D/array/cube 资源；requestDevice 申请 adapter 实际支持的纹理/采样器数量。新增 3D 第4层 GPU 像素读回，uniform 测试改为直接验证“无占位管线的 shader 配对→真实 draw 管线→像素”。最终 **10 passed (6.1s)**，日志 `/tmp/nxweb-20261128-final-gates.log`。
- [x] exp23 第三轮严格检查仍失败（后缀 `-validated`）：真实 `draws=8782,bound=9391,uploadFailed=0` 已恢复；但 `gpuErrors=3822,pipelineError=25108`，明确为未启用 texture component swizzle、RG11B10 renderable 可选特性，以及 3D 附件缺少 depthSlice。不能以异常下降或绘制恢复判通过。shader snapshot 的历史 `pipelines` 计数兼容保留为已就绪的 shader 配对数；真实 GPU 管线/错误使用 replay cached/reasons/gpuErrors 判断。
- [x] 可选特性与 3D 附件修复：提取 `requestGameDevice` 申请 adapter 实际支持的 BC/filterable HDR/RG11B10 renderable/component swizzle 与纹理/采样器数量；3D 附件按 view.minLayer 指定 depthSlice。新增 RG11B10 清屏→bgra swizzle→RGBA8 像素读回 **[64,128,255,255]**，以及 3D CPU 写入→指定切片清屏→读回验证。官方六项与新增五项 Chrome 回归共 **11 passed (6.3s)**，日志 `/tmp/nxweb-20261128-feature-gates.log`。
- [x] exp23 第四轮仍未过严格检查（后缀 `-features`）：`draws=32103,bound=53457,uploadFailed=0`；stage `12→0,d40=6`。恢复的绘制继续暴露 BC4 纹理被赋予非法 `RENDER_ATTACHMENT` usage（`gpuErrors=21916,pipelineError=457`），截图仍不能验收。此次错误数量不能与第三轮的不同绘制覆盖范围直接比较。
- [x] 压缩纹理修复：BC/RGB9E5 上传及 CPU texel write 资源保留采样/复制用途，移除不可支持的附件用途；保留总 GPU 错误数，另存最多8个非级联根因与管线验证错误，防止重复 Invalid Texture/mip 错误挤掉根因。BC4 上传及官方/新增 Chrome 测试 **11 passed (6.2s)**，日志 `/tmp/nxweb-20261128-bc-gates.log`。
- [x] 第五轮提前失败留证（后缀 `-bc`）：`draws=6422,bound=7707,uploadFailed=0`，采样最后 `st=7,d40=2`，因 `gpuErrors=1198,pipelineError=25` 提前结束，不算完整300 s。明确发现附件 view 包含6个 mip、BC 小 mip 拷贝未按4×4块对齐、6路 RG11B10 MRT 超过未申请的默认32字节/样本预算，以及 cube/cube-array 绑定误复用2D view。
- [x] 附件/小 mip/MRT 修复：采样 view 保留多 mip；附件独立创建单 mip/单 layer view，3D 通过 depthSlice 选层；BC1–7 上传使用4×4物理拷贝范围（保留1×1/2×2逻辑 mip），申请 adapter 支持的 maxColorAttachmentBytesPerSample。合成回归覆盖3级 BC4 mip、6路 RG11B10 MRT、多 mip 3D采样资源的附件切片。r4 偶发在 NVN 标志先到而线程消息尚未送达时过早取样，改为同时等待原有 devInt1/pthread/mapMemory 三标志，原超时不变；最终官方六项+新增五项 **11 passed (6.2s)**，日志 `/tmp/nxweb-20261128-checkpoint-final.log`。
- [x] 第六轮（后缀 `-views`）再次提前失败：`draws=6260,gpuErrors=1038,pipelineErrors=[]`。主要剩余为 cube/cube-array 误用2D view、MRT 附件互相覆盖同一 subresource，以及 uniform 绑定256字节小于 shader 声明的65536字节。此前小 mip/附件 mip/MRT预算错误未再出现在本轮根因列表，尚不外推到全部场景。
- [x] cube 层数与 uniform 大小修复验证：`targetTexture` 原来固定 `[width,height,1]` 和默认2D view，忽略 NVN target/depth；改用 `textureExtent` 创建6/12层 cube/cube-array，附件使用独立2D单面 view。GPU 回归验证“清屏 cube 第3面/cube-array第9层→同一存储采样→像素 [64,128,255,255]”，没有复制或替换底层存储。短 UBO 只复制原绑定范围，GPU 分配补足64KiB，其余清零；保留 reserved/unreflected 计数，未实现驱动常量的数据来源仍是待办。uniform 回归改为4096 vec4声明/16字节实际绑定，并读取最后一项证明补零且无越界读 guest。官方六项+新增六项 **12 passed (6.1s)**，日志 `/tmp/nxweb-20261128-milestone-gates.log`。
- [x] 第七轮当前源码验证已留证，严格断言**未通过**（后缀 `-cube`）：`draws=5159,bound=5190,unbound=0,uploadFailed=0,pipelineErrors=[]`；首次错误为 R8 32³ 资源的3D view 绑定到声明2D的PS binding1，随后2条级联错误，总计3条，脚本提前结束于采样 `st=5,d40=3`。不能把不同终止点的错误数量下降视为修复全部场景。截图仍黑；证据 `/tmp/nxweb-20261128-c3-exp23-cube.{log,json,png}`，断言日志 `/tmp/nxweb-20261128-scene-cube.log`。
- [ ] 下一采样根因（优先）：同时记录目标 draw 的 program/shader key、PS binding1、全部 NVN stage/index/handle/serial 与描述符 target/depth/view，核对 `.res.json` 的 texture handle/cbuf_slot 与 `textureOrdinal` 当前按 old binding 排序的推导，并核验离线翻译 tex 查询答案（当前 `ANSWERS.tex` 为空）。运行时需要的3D资源与预编译shader的2D声明不匹配；究竟是槽映射、view 选择还是翻译查询类型尚未定案，不强制改维度/代入占位资源。
- [ ] 下一运行时根因（静态已确认，动态影响待验证）：`nvnCommandBufferSetRenderTargets` 只保存 a2 中的 texture 指针，忽略 a3 颜色 views 与 a5 depth view，`tex_snap_intern_ptr` 因而不能区分同一 cube 的各面/各 mip；对应第六轮 MRT subresource 冲突。下一步在不改变现有 draw packet ABI 的前提下，将真实 view 的 level/layer/format/target 合并到纹理快照，并验证6路同存储分层附件及采样视图；禁止按 attachment 序号臆造层号。
- [ ] C3 下一处缺口（有证据的假设，待验证）：窗口纹理 Initialize 历史 seq494/495 的 `format=0x3d,width=height=0,pool/off` 完全相同；导出端用 1280×720 回退，两个 handle 都解析到 `0xa064c000`。该范围将包含后续 `0xa066e000` uniform 和 `0xa0684040` 顶点数据，疑似将其它缓冲解码成像素，不能把彩色条纹当作正确场景。核对 builder 尺寸来源/副本、`GetStorageSize`（当前仍从 host mirror 计算 w*h*d*4）、pool 的真实大小与 offset，然后统一 C/JS 纹理 footprint；禁止继续扩大尺寸回退。
  - 静态候选（未证实因果）：SDK `0x4321c80` 的 `GetDefaultDisplayResolution(int*,int*)` 当前映射为 `ret0`，不写宽高输出；本地 NX2Apple `dm/host/hle_oe.c` 实现会按 operation mode 写 1920×1080 或1280×720。须先用有界入口/返回探针确认实际调用、输出指针及其到 builder SetWidth/Height 的数据流，不能仅凭零尺寸就判定它是根因。
- [x] A17 本轮取证已执行：默认 build 已包含 `[d8x]`，多轮 exp23 记录 stage12→0/d40=6，`[d8x]` 仍0命中，实际完成 writer 未定位。继续按普通 store watcher 缓存/委托返回链追查；实验结果不等同默认路径通过或稳定根因修复。
- [x] 第一里程碑 `ac98d7e`：反射 uniform 映射 + 缓存升级 + 合成回归 + 文档；构建/官方门禁通过，只提交本轮改动，保留原有诊断工作树。
- [x] 第二里程碑范围已完成：提交通过12项门禁/合成GPU回归的管线、设备特性、上传/附件/层数/UBO大小修复，以及严格诊断与负面证据文档；**不宣称完整场景测试通过，不勾选 C3/R6/G3**。原有未提交 C/探针/配置改动保留，当前真实游戏验证基于该保留工作树。

## 阶段 A — 资源系统 / 接口对象初始化（当前）
- [x] A1. 反汇编 `main 0x282d1f0`（含 `0x282d314` 调用点），整理其构造的描述符布局与每个字段来源。
- [x] A2. 对 `0x282d1f0` 做运行时跟踪：入口参数、关键调用后的描述符字段（尤其 `+0x10`、`+0x38`）。
- [x] A3. 确认空接口的 provider：它不是 HLE 服务，而是游戏自身注册到 `sm+0x9c06f0` 的资源接口包装对象；包装对象的 `+0x10` 是最终由 `0x2c81820` 移交给服务管理器的实现对象。
- [x] A4. 实现缺失的 TLS 槽 provider（`AllocateTlsSlot`/`GetTlsValue`/`SetTlsValue`）并修正 NVN `DeviceGetInteger`，使图形/arena 初始化真正执行：`[0x3cbf6e0]` 非零、slot 总数 `0x812c`。
- [x] A5. 重跑 r4，确认空 vtable 调用链不再由资源表零容量引起；记录下一个阻塞点（资源归档接口实现被 detach 后仍被缓存路径解引用）。
- [x] A6. 处理资源表的零控制字（`obj+0x180/0x188`）与探测活锁：根因是 TLS 槽为空 + arena 未创建，已在 A4 修复；map 现在按 `cap≈0x4000` 分配桶。
- [x] A7. `nnMain` 的资源注册不再崩溃：空页语义（VA<0x1000 的读为 0、写丢弃）把旧的毒值间接调用变成安全的空调用，启动越过该点并进入游戏主循环；接口本身仍有 provider 缺口，后续再补真实对象。
- [ ] A8. 资源归档接口生命周期：`0x282d1f0` → `0x2c81da0` 对 Agl/GSys/KSys 三个归档都返回 0。追踪显示归档装载使用状态对象 `0x9ef4bf8`（栈）及其缓冲对象 `0x97821c88`（vtable `0x3c0f970`）；缓冲对象的 `+0x20`（由 `0x2c6b2b0` 初始化、来自 `0x225cd50(size=0x3affee0)` 的分配结果）为 0，于是 `0x2c6b8a0` 在 `[x0+0x20]==0` 处返回 null，`0x2c8915c` 把 status 置 9，`0x2c88130` 返回 0。`0x225cd50` 是游戏对 `StandardAllocator`（vtable `0x3bb3cf8`）的大块分配封装；同批请求还有 `0x9ffee0`、`0x2e00000`、`0x17700000`、`0x2b600000`。下一步：确认这些大块分配中哪一笔返回 0（堆耗尽/尺寸异常），以及归档缓冲为何未挂上分配结果。
- [ ] A9. 资源注册成功后继续推进：`0x2c87250` 状态机（`[obj+0x10]` 状态 8/0xa/0xb/0xe）与 `0x2c4d5c0` 的注册表，确认新建接口而非复用已卸载缓存；调用方在 `0x2514d90` 将返回值存为全局，若为 0 会在低地址 `0x30` 读到毒值 `0xbeef2929…` 并在 `0x2514e6c` 间接调用崩溃。
- [x] A10. 修复大函数提升空洞：`main` 的 `0xfb62f0..0x104bd00` 是真实的 600 KiB 巨型函数（153k 条指令、1 个 ret、3718 个 bl），原 `_emit_range` 对 >256 KiB 的区间直接发空壳，导致 `[nx] unsupported instruction at 0x1fb62f0: oversized function`。把数据启发阈值提高到 4 MiB，让既有 192 指令分块器处理；全模块仅此一个超限区间，其余 part 内容不变。重 lift 后该桩不再被命中，已并入下方主循环推进。
- [x] A10b. 巨型真实函数补齐：`emit.py::_emit_range` 阈值放宽到 4 MiB 并按基本块切分后重新 lift main；运行时不再出现 `oversized function`，启动越过原崩溃点。
- [x] A14. 主线程 `sead::Task` 消息队列死循环（`0x225efe0`）：lifter 提升 `neg` 时忽略源操作数移位。`neg x10, x23, lsl #32; add x0, x9, x10, asr #32` 被提升为 `-(x23) >> 32 == -1`，于是链表前进变成 `link-1`（实测 `0xb6021110 → 0xb6024a7f`）而不是 `link-0x10`，走到 `0xffffffffffffffff` 后空转。修正 `tools/lifter/emit.py` 的 `neg/negs` 分支改走 `shifted()`；同时在生成的 `part_0049.c` 中验证了三处同型代码。修复后主线程返回，启动进入资源加载（`[res]`、`[svc]`、63+ 个 worker 并发，503M 步）。队列模型：queue=0xb6021020，哨兵节点 `q+0x68`，哨兵链接 `q+0x78`(prev)/`q+0x80`(next)，消息链接在 `node+0x10`(prev)/`node+0x18`(next)，记录大小 0xf0；`run` 从 `[q+0x80]` 向前走 `node+0x18` 直到哨兵。
  - 注意：`emit.py` 变更不会让 `build/lift/*/manifest.json` 失效，最终需删除 `build/lift` 整体重 lift（或仅在本地保留已验证的修补）。
- [x] A15. 内核线程资源模型：SDK 的 Thread 对象在 join 后仍保留句柄（首轮 65 次 CreateThread、0 次 CloseHandle），耗尽固定 64 槽后 `CreateThread` 返回 `0xd01`，`nn::os::detail::ThreadManagerImplByHorizon::CreateThread`（sdk `0x432e098`）只把内核 `0xE000CE01` 当作可重试错误，于是 `nn::diag` 断言退出。已把句柄表扩到 `MAX_GT=512`，新增 `MAX_LIVE_GT=128`（按存活线程而非句柄计数），耗尽时返回 `0xE000CE01`；`StartThread` 的 pthread 失败会释放槽位。
  - **实测（第 3/5 轮）**：扩容后仍会耗尽——`[tc] EXHAUSTED entry=0x432e240 used=512 live=34`，SDK 连续重试后走 `svcBreak`，`[svc] Break reason=0 result=0xd01 (module 0x101, desc 0x6)`，即 OutOfResource。主因是游戏每帧创建并 join 一个短生命周期线程（`[sync] WM tid=1 h=0x10b1…`），join 后线程已结束但句柄从不 CloseHandle。
  - **修复方案（已实现并验证）**：句柄改为世代编码 `0x10000000 | (gen<<10) | idx`（bit31:30 必须为 0——nnSdk 把 bit30 当临界区“contended”标志，早期 `0x40000400` 编码导致主线程永远认不出自己持有锁而自旋死锁）；`thread_wait` join 完成后回收槽位，旧句柄因世代不匹配按“已 signal”处理；`svcArbitrateLock` 在 `(word & 0xbfffffff) == tag` 时立即返回（Horizon 递归锁语义）。
  - **验证（run11，152 s 浏览器整轮）**：`phase: running loaded entry=0x4296c50 cross=7953 unresolved=22 frames=193659 waits=193658`，无 `svcBreak`、无 `AllocateSpace exhausted`。另修正了 `AllocateSpace` HLE：`UnmapMemory` 通过 `nx_free_space` 把区间还给 per-window free list，分配器优先复用（日志 ` (reuse)`），不再单调 bump 耗尽 63 MiB 栈窗口。
  - **断言归属**：`svcBreak` 的处理改为记录到 `g_status`（`BREAK tid= reason= res= pc= lr=`，由 worker 每 2s 状态行带出）后 `pthread_exit`，只结束断言线程而不拖死整个 wasm worker；若断言发生在 boot 线程，状态行仍可见。
  - **诊断通道修复**：`botw.html` 原先每条日志都 `logs.join('\n')` 重排 DOM（O(n²)），100k 行时页面严重滞后、最终 `__botw` 取不到；改为 500ms 节流渲染。`botw-worker.js` 日志上限 40k→400k，并转发 nested worker 的 `error`。
  - **测试等待修复（nxweb-2a，2026-11-21）**：游戏现在长跑不返回，原来 `r3/r4` 等 `window.__botwDone`（worker 150 s 才 post）会在 110 s 超时。`botw.html` 现在保持 `window.__nxLogs` 实时日志数组，并在收到里程碑日志行时置 `window.__nxm.{entering,smInit,connect,nnMain,nvnInit,pthread,mapMemory,devInt0,devInt1}`；`r3/r4` 改为等待各自里程碑再断言。官方套件 `r0,r1,r2,gpu,r3,r4` 实测 **6 passed in 4.9 s**（此前要等 110 s 超时）。
- [x] A16. `nn::os::LightEvent` 的地址仲裁：`svc 0x34/0x35`（WaitForAddress/SignalToAddress）原来是直接返回 0 的空桩，所有 LightEvent 等待都变成“立即成功”，任务层因此空转/丢失唤醒。已按 Switchbrew 仲裁类型实现（1=DecrementAndWaitIfLessThan / IncrementAndSignalIfEqual，2=WaitIfEqual / ModifyByWaitingCountAndSignalIfEqual），带 per-address waiter/token 队列、信号先于等待的再检查窗口、10 s stall 日志和 200 ms 分片（infinite 等待不永久楔死）。
  - **150 s 整轮观测（/tmp/botw.log）**：boot 线程（及 guest 线程 4）周期性停在 `svc 0x34 addr=0xa06e35d8 type=2 val=1 timeout=-1`（sdk `0x4324d60`，调用点 main `0x23a0908` = `nn::os::WaitLightEvent`），栈为 main `0x23a0904 → 0x23a0404 → 0x2507e7c → 0x2251718×3 → 0x224ee48 → 0x2614c60 → 0x2614950 → 0x2250b2c → nnMain`；该地址上的信号在日志里从未出现（`[sa]` 无该地址），而任务队列 `0x1ae077a0` 的等待/信号各 98 次，任务层本身在运转。线程侧：1478 次 create、1444 次 return，约每 100 ms 创建并 join 一个短命线程；`[arb] wait-for-address stalled 10s` 曾出现在 `0x32535de0`/`0x32536248`（type=2 val=1，tid 34/35）。
  - **待定**：`0xa06e35d8` 的 LightEvent 由哪个对象持有、应由哪个任务/回调 signal；若是短命线程的入口被提前返回而没有执行作业，则需检查该线程的真实入口函数（`entry=0x432e240` 只是 sdk trampoline）。已给 `[ent]` 任务入口探针加上 x3 指向的任务名字符串（最多 71 字符），并把 `[reg]` 布局注册上限 16→200，下一轮构建可见 Title/Scene 相关布局与任务名。
- [ ] A17. 标题场景入口（B1 的下一道门）：启动流程已不再卡在就绪门，但**仍未创建 Title_00 布局、也未解压 Title.sblarc**，标题场景还没被请求。
  - **2026-11-21 晚（nxweb-2a）关键修正**：`[sc]` 里的 id 不是场景 id，而是**布局 id**——`[sc]` 的 lr=`0x236c6fc` 与 `[ent]` 布局创建是同一调用点，id 等于 `[ent]` 的 x4。`0x2a35860` 是布局创建函数。整轮创建顺序：GamePadBG_00(0)、ChangeController_00(0x57)、ChangeControllerDRC_00(0x58)、HomeMenuCapture_00(0x5e)、HomeMenuCaptureDRC_00(0x5f)、FadeDemo_00(0x45)、BoxCursorTV(0x44)、LoadingWeapon_00(0x52)、Skip_00(0x56)、MainHardMode_00(0x53)、LoadSaveIcon_00(0x54)、HomeNixSign_00(0x60)、ErrorViewer_00(0x61)、ChangeControllerNN_00(0x5c)、Fade(0x4e)。“当前场景 id=0x5b / Title 从未请求”这一结论失去依据，需要重新用场景管理器本身取证。
  - **闩锁调用实测（`[fe]`）**：`0x2c8b190` 全 .text 仅两个 `bl` 调用点（`0x1df343c` 闩锁、`0x282fe50` 另一路径）。整轮只有一次闩锁调用：`x0=0xb3b1e760(=sc+0x720 步骤名对象地址) x1=1 x2=0x1df2bb0 lr=0x1df3440`；不存在步骤名二次匹配导致的重复调用。`[fr]`：`0x1e54e60` 向 `0x100015c8` 写 vtable `0x3b7e2f8`（构造），`0x1df3428` 把 `0x3ca5498` 清 0（门复位）。闩锁对象最终 `+0x28=1,+0x29=0,+0x2a=1,+0x2b=0`（smhex qword `0x00010001`；早期样本为 `0x00000100` 即 +0x28=0,+0x29=1）——latch2 确实在 latch1 之后执行且最终值不被复位。
  - **`0x2c8b190` 静态语义**：忽略 x0/x1，取单例 `[0x3d2df8]`，遍历任务树（`[+0x190]→[+0x198]` 节点，调 vtbl+0x20/+0x28，走 `+0x78/+0x80` 子数组），再用栈上两个 delegate（vtable 型 `0x3a6e6c0`）经 `0x2c4d5c0` 提交，字符串为 `ClearAllCaches`(0x3648269) 与 `Texture::ClearAllCache`(0x3681897)。即闩锁调用是**缓存清理任务派发**，不是“启动序列/标题请求”。
  - **步骤名来源（新线索，可能是真正瓶颈）**：`0x1df20b0..0x1df26d0` 是场景 calc（虚函数，间接调用）。它在 `0x1df20c8` 读取子任务 `[obj+0x6f0]`，把子任务的步骤名 `[child+0x4f8]` 同步到父对象 `[obj+0x728]`；随后在 `0x1df2378` 无条件调用步骤分派器 `0x1df2f00`。而 latch2 路径 `0x1df3834..0x1df3854` 会 `x0=[x19+0x6f0]; vt+0x18; [x19+0x6f0]=0`——**销毁持有步骤名的子任务**，这解释了 `seqcnt` 停在 101。若场景 calc 仍在每帧运行，它仍会以陈旧步骤名“初回シーケンス”进入分派器并再次调用 `0x1df343c`；实测没有，因此**场景任务本身在闩锁后不再被调度**，冻结点在该子任务销毁/父任务摘除处，而不是在步骤分派器内部。
  - **下一步**：静态追踪 `0x1df26b0`（`0x1df20b0` 的收尾分支）、latch2 之后 `0x1df39xx` 对 `[x19+0x6f0]`/任务树的影响，以及 `0x1f96770([0x3ca3e48])` 的语义（决定 `0x1df3778→0x1df3788` 是否触发）；确认父场景任务是被显式 suspend/remove 还是被根任务机 `0x1e3a2f0` 状态 3 跳过。
  - **分派器调用链实测（`[df]`/`[wv]`/`[scx]`，nxweb-2a 23:12 构建）**：`0x1df2f00` 是**间接调用**，整轮恰好 11 次，全部 `x0=0xb3b1e040`（场景对象）、`x1=1`、`lr=0x1def1a0`、tid=1。lr 属于包装器 `0x1def180`（`ldp x1,x0,[x0,#8]; blr vt+0x28`）。同时 `0x1def180` 整轮被调用约 5000 次（≈34 Hz，真实场景循环帧率；日志里的 1450/s 是 audren），但采样的 `w=0xb3b1e1f0` 的 `[w+0x10]` 是静态委托对象 `0x3c9f148`（后变 `0x3c9f088`），其 vtable `0x3b6b550` 的 `+0x28=0x1ded550` 是 **sead::Delegate 尾调用 thunk**（读 `[obj+0x28]/[obj+0x30]` 后 `br x2`）。即：11 步扫完后，每帧被调用的是委托回调而不是场景 calc，场景任务不再被调度。`0x1df20b0`（GameScene::calc 候选）整轮 **0 次**被分派，不要再依赖它。
  - **`0x1df2bb0` 序列 tick 的门控（静态）**：每 tick 先 `[0x3c9f32c]++`；当计数 ≤0x59（89）时只做 `[0x3c9f328]=0` 与委托维护后 **直接返回**；计数 >0x59 才进入结尾 `mov x0,x19; mov w1,#1; b 0x1df2f00`（0x1df2e44）。因此 `seqcnt=101`、`[df]=11` 正好是 101-90。状态 10（`0x1df2d64`）会构造委托（vtable 型 `0x3a6e6c0`，字符串 `0x36c1041 "Demo102_0"`）→ `0x1e200d0` → `0x1e0b330(-99,1)`，并置 `[0x3c9f348]=1`、`[0x3be6330]=&"Demo102_0"`。另一处 `0x1e51500..0x1e51b04` 发出同样的请求。
  - **请求消费路径（静态）**：`0x1e4ca30`（调用者 `0x1e2c570/0x1e2ef50/0x1e33e2c`）读取 `[0x3be6330]`，在 `x24=[[0x3d1fd78]+0x1f0]+0xe0` 的 4 槽表里查找：计数 `x24+0x2adb0`、条目 `x24+0x2acf0`（stride 0x30，条目 +0 对象、+0x10 内联名字）；命中则置对象字节 `[entry+0x1d]` 并写 `[x24+0x2adb8]`；循环后**无条件清空** `[0x3be6330]`。此处还读取闩锁对象 `[0x3ca49b8]+0x28`（0x1e4ca8c）。注意：4 槽表的写入函数 `0x2554290` 位于 `0x25526b0`（字符串是 LocationPosX/LocationPosZ/CDungeon），语义更像事件/演示管理器，而非 sead::SceneMgr；“Demo102_0”很可能是 EventFlow 演示名而非场景类名。
  - **完整冻结机制（2026-11-22 凌晨实测）**：
    - 序列共 101 tick：前 90 tick 只把 `[0x3c9f328]` 清 0 并早退；第 91 tick 起每 tick 推进一个状态（0→0xb）。第 100 tick（seq 0x63）以 state=0xa 进入，**发出 Demo102_0 请求**；第 101 tick（seq 0x64）以 state=0xb 进入，随后分派器 0x1df311c 路径执行 `state=0`、`[0x3c9f348]=0`、`[scene+0x8c9]=1`、`[scene+0x1d8]=0x3c9f088`（把场景挂到基类空 calc）。之后 tick 不再被调用；`[0x3be6330]="Demo102_0"` 一直悬挂到运行结束。
    - 三个静态委托对象（运行时由 RELA 填充）：`0x3c9f028`→槽 +0x88（= `0x1df20b0`，真正的场景 calc）、`0x3c9f088`→槽 +0xa8（= `0x1df2700` 空 ret，当前停放点）、`0x3c9f148`→槽 +0xe8（= `0x1df2bb0` 序列 tick）。场景 vtable `0x3b6b5b0` 由 loader 的 RELATIVE 重定位静态填充。`0x1e178d0`（每帧 ~34 Hz）把当前场景委托的 `vt+0x10` 与全局 `0x3c9f028` 比较，即判断“场景是否运行正常 calc”；当前停放态走另一分支。
    - 消费链三层全死：`0x1e4ca30` 从未被调用；其唯三调用者 `0x1e2b400/0x1e2d9f0/0x1e31840`（三个 viewer 类）也从未被调用（其静态 vtable `0x3b6c190/0x3b6c2e8/0x3b6c4e8` 由 REL 填充，但**全模块没有任何 adrp+add 引用这些 vtable 地址**，说明实例从未构造）；消费函数解引用的 `[0x3d1fd78]` 从第一帧到结束恒为 0；applet-session 框架入口 `0x1e011b0`（含关停清理 `0x1e0200c` 清 `0x3d1fd70/78`）从未运行。
    - 排除项：整轮**没有任何 nn::applet 库小程序 SDK 调用**（在 `0x407b5f0..0x407d500` 全程仅 1 次：`0x407ce20`，来自 nn::init::Start）；TaskMgr 单例 `[0x3d20df8]=0x32509690` 非空且稳定（此前 0x3d2df8 的读数少了 0x100000）。
    - 穷举结论：main/sdk/subsdk0 中**不存在**任何写 `0x3d1fd78` 的指令（STR/STUR/STR-idx/STP 直接或经 adrp+add 计算基址全部扫描），runtime-tables 中也没有 where/addend 指向 `0x2d1fd78` 的重定位；只有 423 处读取与关停清理。即该指针要么由模块外的机制建立，要么消费函数的空判是正常路径、真正的先决条件是 viewer 实例化。
    - **下一步**：扫描 `.data` 中是否存在内容为 `0x3b6c190/0x3b6c2e8/0x3b6c4e8` 的 qword（类注册表），找出理应实例化 viewer 的工厂；并追 `0x1e51320`（引用 `0x3c9f028`，疑似“激活场景 calc”路径，无直接调用者、为虚函数）由谁调用，以及除 `0x1df22a0/0x1df3148` 外还有谁写 `[scene+0x1d8]`。
  - **app 状态机与卡点（2026-11-22 凌晨，`[st8]` 存储监视 + `[tb]` 周期快照）**：
    - 0x1e07b90 的状态变量 `[0x3c9f420]` 的迁移全部是**显式写值**（pc `0x1e0af5c`），实测序列 1→2→3→4（lr 分别 0x1e07c80 / 0x1e09b60 / 0x1e07d84 / 0x1e0a380），此后整轮**再无写入**：机器是“显式等待”，不是漏掉自增。
    - 卡在 state=4（“タイトルバックグラウンド処理” 标题背景处理）。稳定观测量：`[0x3c9f42c]=0`、`[0x3c9f42d]=1`、`[0x3c9f424]=0`、`[0x3c9f438]=0`。
    - **直接阻塞点**：state-4 标题背景分支 `0x1e09a78..0x1e09a88` 要求 `obj=[scene+0x8d0]` 非空且 `[obj+0x40]==6`，否则 `b.ne 0x1e0a13c` 跳过状态写。运行时 `[scene+0x8d0]` 已非空（如 0xb3b603f0），但 **`[obj+0x40]==3`**，150 s 内从未到 6。该对象形如 SafeString/描述符：`[obj]=0xb3b603b0`、`[obj+8]=0x2638d90`、`[obj+0x10..]` 是 “タイトルバックグラウンド処理” 的 UTF-8 字节。即标题背景的 stage/演示对象就绪状态停在 3。
    - 只有 state 4 退出后才会执行：state 10 的 `0x1e08ab4`（`[scene+0x1d8]=0x3c9f028` 标准场景 calc 委托）、`0x1e011b0` applet 框架路径、`0x1e09cc0` 的 "Title" 资源加载与 state 11 的 `[scene+0x8c9]` 清理。
    - 已确认标题包**正在被读取**：`[fs] open content:/Pack/Title.pack`（0x4a0541）、`TitleBG.pack`（0x8c611fa）、`TitleBG_USen.pack`，各打开两次（tid 12/10），不是 fs 层缺文件。
    - **下一步**：定位驱动 `[scene+0x8d0]+0x40` 从 3→6 的代码/线程（标题背景 stage 或 Demo102_0 演示的构造与推进）；这是当前唯一真正的阻塞点。
    - **根因（`[tg]` 存储监视，2026-11-22 01:2x）**：标题背景其实是一个 **sead 作业（Job）**，永远停在“已入队”状态：
      - `[scene+0x8d0]` 全场只被写一次：`pc=0x1e0bf5c`（函数 `0x1e0be20..0x1e0bf90`），值为 `[scene+0x8e0]`（持久 Job 对象）。
      - 该函数构造栈上参数并调用 `0x2c4c930(job=[scene+0x8e0], arg=&stack)` —— 即 **JobQueue::addJob**。内联执行路径会调用 `0x2c4cda0`（Job::run），它把 `[job+0x40]` 置 2（运行中）→ 虚调用 `vt+0x30` → 置 5（完成）。我们的 Job 走的是“入队给 worker”路径，`[job+0x40]` 恒为 **3**，此后**没有任何写入**。
      - worker 轮询循环 `0x2c7cb40..0x2c7cdxx` 活着（同事探针显示 tid=11 在 `lr=0x2c7cf38`，pc `0x2c7ccb8/0x2c7ccc8` 有写），它从 TaskMgr 环形队列（base x26+`0x9aed18` 数组、`0x9aed20` 计数、`0x9aed24` 索引）取 Job 并调用 `0x2c4cda0`。标题 Job 的队列要么不在被轮询的环里，要么其 worker 从未被唤醒。
      - Job 布局：`+0x10` 依赖根 Job、`+0x18` next、`+0x20` queue、`+0x28` worker、`+8/+9` 标志（addJob 置 0x4/0x8）、`+0x40` 状态（2=运行、3=已入队、5=完成）。
      - 后果：app 状态机 state 4 永远等不到 `[scene+0x8d0]+0x40==6`，因此 state 10 的标准场景委托安装（`0x1e08ab4`）、`0x1e011b0`、`"Title"` 资源加载、`[scene+0x8c9]` 清理全部不会发生。
      - **下一步**：查清标题 Job 的 queue/worker（`[job+0x20]`/`[job+0x28]`/`[job+0x10]`）与 TaskMgr 轮询环的关系；若 queue 未注册进环，找出场景 Job 队列的注册者；若已注册，检查 addJob 队列路径发出的 nn::os 事件/LightEvent 是否丢失（与 A16 同类）。
      - **`[jt]` 实测（2026-11-22 01:3x）**：`job=0xb3b603f0`（`[scene+0x8e0]`）、`j10=0xb3b603b0`（`[scene+0x8e8]`，恰好在 job 前 0x40，静态 vtable `0x3b6ce10`）、`tsk=0xb3b1fb90`、`q=[tsk+0x198]=0xb3b60200`；`j40=3` 恒定，`jf9=0x2`（addJob 入队位）；q 的 job 计数 `+0x20=0`、worker 数 `+0x28=1`；TaskMgr 环 `[[0x32509690]+0x9aed18]=0x32eb83c0`、计数 0x2328、索引持续前进（0xa0→0x2e5）——worker 环活着，但该 job 从不变为可运行。vtable `0x3b6ce10` 的 RELA 解析：+0x00→0x1e47a10（成员函数指针 thunk）、+0x08→0x1e47a50、+0x10→0x1dcd720、+0x30→0x1dcd730、+0x50→0x1e47b00、+0x58→0x1e47b80、+0x60→0x1e47be0、+0x68→0x1e47bf0，均属 0x1e4xxxx（与 demo 消费器 `0x1e4ca30` 同区），说明这是 sead DelegateJob/游戏演示委托。
      - **下一步（用户/同组会话）**：确认 q=0xb3b60200 是否出现在环数组中、q 的 worker 线程 ID（q+0x30 表）、`tsk=0xb3b1fb90` 的 TaskMgr 是否被 calc、以及 addJob 的唤醒路径（`0x2a55720` 查找当前 worker 线程上下文）是否发出 nn::os 事件/LightEvent。
      - **worker 过滤条件（静态，2026-11-22 01:4x；01:5x 已修正）**：`0x2c7cbc8` 的 `ldrb w8,[job+8]; cmp w8,#5; b.lo skip` 属于 **`0x2c7cb40` 的 TaskMgr 遍历循环（另一条 runner 路径）**，不是本 job 的派发路径。`job+8` 是 **优先级**（addJob 在 `0x2c4cc2c` 写 `min(queue+0x28-1, arg+0xa)`，本 job=0），不是“可运行”标志，因此不能据此说 job 被过滤。**本 job 实际由 worker 派发器 `0x2c4aa70` 取走并执行**（见下条运行时证据），先前“永远停在已入队”的结论作废。
      - **运行时实证（`[tb]`，2026-11-22 01:3x）**：`[tb] done n=1 x0=0xb3b1e040 x19=0xb3b603f0 8d0=0xb3b603f0 d40=0x3 8e0=0xb3b603f0 e40=0x3 evt=0x3c0ef00 lr=0x1e479fc tid=35`。`lr=0x1e479fc` 证明 `0x1e12210` 确实被 `0x1e479e0 → [scene+0x58]->vt+0x10 → 0x1e17110` 链**进入过一次**；`[scene+0x8d0]==[scene+0x8e0]==job`，进入时 `+0x40==3`。
      - **job 状态 3 的唯一写者**：全 image 扫描 `+0x40` 常量库，`str w8,[job+0x40]` 的写点里 **3 只出现在 `0x2c4ae78`**（worker 派发器 `0x2c4aa70` 内，`mov w8,#3`）；Job::run `0x2c4cda0` 只写 2/5，另一路径写 4/6。状态恒为 3 = 派发器已把 job 标成“运行中”且**函数体尚未返回**，不是“未被调度”。
      - **函数体入口与线程实证（`[tv]`，2026-11-22 01:5x）**：`[tv] start n=1 sc=0xb3b1e040 8d0=0 8d8=0xb3b1fb90 8e0=0xb3b603f0 e40=0 e8=0xb3b603b0 e9f=0x2 lr=0x1e09668`（在 `0x1e0be20` 入口，42c 尚未置位）；`[tv] body n=1 sc=0xb3b1e040 8d0=0xb3b603f0 d40=0x3 8d8=0xb3b1fb90 8e0=0xb3b603f0 e40=0x3 e8=0xb3b603b0 e9f=0x2 42c=0x1 42d=0 428=0 lr=0x1e479fc tid=35`。即 job 只进入一次，`42c` 已为 1，`42d` 仍 0；线程槽 30 随后长期停在 `pc=0x437ea6c lr=0x1e13cfc sp=0x69fffb0 x0=0x989680`（10 ms SleepThread 轮询），**body 活着、只是永远不满足轮询条件**。
      - **LightEvent 语义已核对（sdk，2026-11-22 01:5x）**：`nn::os::WaitLightEvent`=`0x4324c50`，impl=`0x4324c60`；state（`[e+0]`）0=未信号、1=有等待者、2=已信号；等待路径在 `0x4324cd4` 调 svc 0x34 **type=2 value=1 timeout=-1**（即“word==1 时阻塞”，与我们 runtime 的 type-2 语义一致）；`SignalLightEventImpl`=`0x4324ad0` 在 state==1 时调 svc 0x35 type=2 value=1 count=1。因此 `[arb] wait-for-address stalled ... val=0x1 type=2` 是**正常的空闲等待**（worker 事件未被 signal），不是唤醒丢失/内核语义错误；不能把它当作 body 卡住的证据。`[tw]` 以 lr 过滤无效（svc 的 lr 属于 sdk wrapper，不是 body 调用点）。
      - **`[tp]` 首轮教训（2026-11-22 01:5x）**：若误把 `[0x3d20c38]` 当作 M，会读出 `M=0x3a6e6c0, n1=0x2c139c0, a1=0x2c13a60` 这类“计数 4600 万”的垃圾值（把 main image 字节当表项）；正确 global 为 `[0x3ca4c38]`（见上条）。`[tp]` 已改为读取 `[0x3ca4c38]` 并同时打印 `M+0`、`M+0x28`、A/B 前 4 项的句柄/对象/首字。
      - **待重跑（已注入）**：`[tp]` 在 `0x1e13c7c`（每次轮询）、`0x1e13d70`（两表通过）、`0x1e13dfc`（后续阶段）打印，直接回答“哪一项不是状态 2 / stage 是否空闲”。
      - 委托目标 `0x1e479e0` 的内容：`x0=[x0+0x58]; if (x0) x0->vt+0x10(); return 1`，即该 job 的作业是“更新 scene+0x58 的子对象”——正是标题背景的引导逻辑。
      - **标题体线程（thread 30）轮询门（静态 + 同组会话观测）**：线程入口 `0x1e12210..0x1e170b0`，在 `0x1e13cfc` 读**全局 `[0x3ca4c38]`**（x21 在 `0x1e13a64` 被 `adrp x21,#0x3ca4000` 重新指向；不是 TaskMgr 的 `[0x3d20df8]`，也不是 `[0x3d20c38]`）。它要求两组注册表全部就绪：
        - A：计数 `[x8+0x558]`、数组 `[x8+0x560]`；B：计数 `[x8+0x178]`、数组 `[x8+0x180]`；
        - 每个表项是“句柄”（指针的指针）：`h=array[i]; obj=*h;` 若 `obj==NULL` → **重试**；若 `*(u32*)obj != 2` → **重试**；
        - 两组都满足（或计数 <1）才落到 `0x1e13d70` 继续；重试路径 `0x1e13c7c..0x1e13cf4` 重新加锁并调用导入的 `0x3128220/0x3128230`，约 10 ms 后再查。
      - 因此 thread 30 卡住 = A/B 里至少一项为 NULL 或其首字不等于 2。这是当前最具体的待验证点：需要 dump A/B 每项的句柄、对象指针与首字（以及对象若首字=2 时的真正状态字段）。
      - **流水线闭环**：`[0x3ca4c38]+0x28` 是“stage 忙”标志，`0x1e085bc..0x1e085d0` 只在它为 0 时调用 `0x1e0be20` 创建标题背景 delegate job。于是整条链为：stage 管理器装载/流式 unit（A/B 两表项对象首字须为 2 且非空）→ 全部就绪且 stage 空闲 → 创建并入队标题背景 job → delegate `0x1e479e0` 更新 `scene+0x58` → applet state 4 的 `[scene+0x8d0]+0x40` 应到 6。
      - **下一步数据点**：`[tp]` 同时 dump A/B 每项（句柄、对象、首字）与 `[0x3ca4c38]+0x28`；若某 unit 卡在非 2 状态，追其生产者（很可能是 tile/tera/NavMesh 流式装载，这也解释了标题背景为何一直不出现）。
      - **`[tp]` 实测（2026-11-22 02:03）**：`[0x3ca4c38]=0xb5482170`，vtable `0x3b815a0`，`[+0x28]=0`（stage 空闲）；A 表 30 项，首 4 项对象状态 `1/1/1/1`；B 表 18 项，`1/2/1/1`；对象地址 `0x3cf2528`、`0x3cf2818`、`0x3cef048`、`0x3cef338` 均在 main 静态 BSS。静态结构：记录数组基址 **`0x3cef048`，stride `0x2f0`，最多 `0x100` 项**（`0x2bffd38` `w24=0x2f0`、`0x2bffd50` `smaddl`、`0x2bffd48` `cmp #0x100`）；记录字段含首字状态、`+0x40` 指针、`+0x58` 相位（调试转储 `0x2bffd20` 比较 `+0x58==5`）。A/B 均首项卡在状态 1，说明是同一个生产者未推进。
      - **下一步**：对固定地址记录首字（`0x3cef048`、`0x3cef338`、`0x3cf2528`、`0x3cf2818`，均为 `base+k*0x2f0`）加存储监视，找出把状态 1→2 的代码是否运行；很可能是同一个未被调度的 loader/worker。
      - **记录注册路径（静态）**：注册函数 `0x2bffc20..0x2bffe80`（由 `0x2c27600`/`0x2c27a30` 两处以 `[0x3d1ed8]+0x150` 管理器为 x0 调用）。其尾部 `0x2bffe00` 递增计数 `[0x3d1e048]`、`0x2bffe0c` 把记录指针写入句柄槽、`0x2bffe10` 写入 `w8=1` 到记录首字——即状态 1 = “已注册、等待装载”。计数全局是 `[0x3d1e048]`（数组末尾 `0x3cef048+0x2f000`），数组初始化/清零在 `0x1032340+`。状态 1→2 的写入者尚需运行时 `[rw]` 监视（nxweb-fd 正在跑）确认。
      - **`[rw]` 实测（nxweb-fd，152 s）**：48 条记录全部被 `0x2bffc20` 注册为状态 1；状态 2 只在 **0x2bf867c**（函数 `0x2bf8560`，异步资源装载 run）写入，且只有 17/48 条（idx 1,4,32..46）到过 2，其余 31 条整轮停在 1。装载器的暂停谓词 `0x2bf8780` 在以下任一成立时阻塞：`[ld+0x110]`、`[ld+0x108]`、`[ld+0x68]+0x50<1`、`[0x3d1e0d8]+0x167`、applet 状态 `[0x3ccfc18] ∉ {0,7}`、`[[0x3ccfc08]+0x13d09]`。
      - **类与字段（静态）**：`0x2bf8560` 是 vtable `0x3c0cd80` 的 +0x68 槽；ctor 在 `0x2be5564`（函数 `0x2be5170..0x2be6670`），字符串为 GameResident/EffectResource/EffectSystem/ELink2/ELink2DB.belnk → 属于**常驻（resident）异步资源装载器**类。`[0x3ccfc18]` 在 main/sdk/subsdk0 中**没有任何写入点**（直接/计算基址/STP 全查）→ 恒为 0，{0,7} 判据永远通过。`[0x3d1e0d8]+0x167` 是**过渡引用计数**（0xff 封顶、减时判 0）：inc `0x1e1a7e8`/dec `0x1e1a50c` 位于**每帧都会运行的 `0x1e178d0`**；inc `0x1e01724`/dec `0x1e053f8` 位于**从不运行的 `0x1e011b0`**。
      - **疑似完整死锁环**：场景被停泊在 `0x3c9f088` → applet 泵在 `0x1dfde34` 比较当前委托 `vt+0x10` 与全局 `0x3c9f028` 失败 → `0x1e011b0` 永不调用 → `+0x167` 计数没有减回 0 → 装载谓词阻塞 → unit 停在 1 → app 状态 4 等不到 `+0x40==6` → state 10 的 `0x3c9f028` 重装永不发生 → 场景继续停泊。待 nxweb-fd 的 `[ld]` 输出 `g167` 确认；若 g167≠0，可先做“每帧把 `[0x3d1e0d8]+0x167` 清 0”的诊断实验验证环路。
      - **`[ld]` 实测否定引用计数环**：`g167=0`（谓词 `0x2bf8780` 甚至从未被调度），`p110=0 p108=0 q50=0 app18=0`，`[0x3ccfc08]=0`；`l64=0x200` 位 2/3 清零，不触发 `[ld+0x64]==3` 门。48 条记录中恰好 17 条（idx 1,2,32..46）到 2 后停止发请求。
      - **新线索：issuer `0x2bf8be0` 的 TLS bank 检查**：`slot=[[0x3cbf648]+0x88]` → `GetTlsValue`（PLT `0x3127fb0`）；若为 0 → `w24=0`；非 0 时取 `[obj+0xd0]`（bank id）并 `blr vt+0x60`，要求返回 `0x10`，再与 `[0x3d1e0d8]+0x16c/0x170/0x174` 三个 bank id 比较，命中才 `w24=1`；无论命中与否都会把请求挂到队列 `[ld2+0xa0]`。bank 对象由 `0x1e543a4..0x1e543b0`（槽 `[x23+0x88]`，`SetTlsValue`，lr=0x1e543b4）安装，随后 `0x1e543c8` 再把 `GetThreadId()+1` 写入槽 `[0x3cbfc34]`（owner tag）。
      - **HLE TLS 隐患**：`runtime/src/overrides.c::nx_tls_slot` 以 `tpidrro_el0` 为键，且**任何 `tpidrro_el0==0` 的线程都会共享 0 号条目**（循环首个 `base==0` 直接命中）。若 issuer 线程与安装线程的 `tpidrro_el0` 不同/为 0，`GetTlsValue` 会返回 0 或别的线程的 bank → `w24=0` → 请求排队但不被调度。这可以解释“恰好 17 条后停发”。待 nxweb-fd 的 `[is]` 打印 `GetTlsValue` 结果、`tpidrro_el0`（setter 与 issuer 两侧）、`[ptr+0xd0]`、`vt+0x60` 确认；若命中，修复点在宿主 TLS 模型（按 guest 线程身份而不是 tpidrro_el0，或把 base 0 视为每线程独立/无 TLS）。
      - **TLS 表耗尽（强证据 + 修复方案）**：`nx_tls_slot` 的表只有 `NX_TLS_THREADS=24` 项且**线程退出不释放**；而整轮日志里 guest TLS 基址有 **1285 个不同值**（`tls=0xe000000` 起每线程一页）。因此第 24 个不同的 TLS 基址之后，所有新线程的 `GetTlsValue` 都返回 0——这正好会让 issuer 的 bank 检查失败、请求排队但不调度，与“17 条后停发”一致（早期 loader 线程 34/37 拿到了槽，后来的 tid 35/30 拿不到）。修复：把 `NX_TLS_THREADS` 提到 4096、`NX_TLS_SLOTS` 降到 64（约 2 MB 静态内存），并把 `base==0` 的线程按 host 线程区分（如 `base ? base : (1ull<<63)|nx_host_tid()`），另在 `GetTlsValue` 查空时打印前 8 次 `slot/tpidrro/tid` 作为验证。**已由 nxweb-fd 实现**：`NX_TLS_THREADS 4096` 的开放寻址表（键 = tpidrro_el0，线性探测）+ `[tls] FULL/get/set` 追踪。注意两个细节：(a) issuer 的槽号是 `[[0x3cbf648]+0x88]` 的值（AllocateTlsSlot 分配的 0..15），不是字面 0x88，追踪条件应改为“任意 v==0 的 GetTlsValue”；(b) 新表对 `base==0` 的线程永不认领条目（`!g_tls[j].base && base`），若追踪里出现 base=0x0，需要按 host tid 区分。等其 220 s 整轮结果确认 48 条记录是否全部到 2、app 状态 4 是否推进。**TLS 修复已验证（nxweb-fd，同 220 s zz_tg）**：表扩到 16384、`base==0` 按 host tid 区分后，状态 2 完成数 **17→53/56**；完成顺序 1..38、40..46、48..55，恰好漏掉 **idx 0、39、47**。A 表前四项已全为 2，但 A 仍缺 39/47、B 缺 0，故 thread 30 轮询门仍未放行，app 状态 4、`[scene+0x8d0]+0x40=3` 不变。`[tls]` 显示主线程在 lr=0x1e543b4 把 bank 写入 **slot 4**（非字面 0x88），无 FULL、无 null。完成函数 `0x2bf8560` 的语义：`d[0]==1` 且 `[rec]` 状态==1 且 `[rec+8]!=0x3d1e050` 才写状态 2；`d[0]!=1`/哨兵/无 rec 走尾部分支（`0x2bf8be0` 等），而 0x2bf8be0 整轮 0 次进入，说明 0/39/47 很可能**根本没有收到完成回调**，或回调写到堆上的非静态 rec（已有 `[ld] rec=0x3cf1f48` 非 0x2f0 对齐的先例）。下一步：`[ld]` 打印 idx/成员判定、d[0]/d[4]、原始 rec 与写入前后状态，区分“未回调”与“回调对象不同”。**ld2 复跑结果**：状态 2 写 54 次（idx 1..55，含 39），仅 **idx 0 与 47** 缺失；`[tp]` 显示 A 前四项全 2、B 为 1/2/2/2，门只被这两条挡住。`[ld]` 中 idx 0/47 **连回调都没有**（39 有回调且正常写 2），另见 5 次 `idx=-1 rec=0 d4=0x1`（非静态 rec）。stage 管理器 `[0x3ca4c38]` 还有第三个装载列表 **`[M+0x28]` 计数 / `[M+0x30]` 数组**（A=[+0x558]/[+0x560]、B=[+0x178]/[+0x180] 只是标题线程的就绪/清理列表）；`0x1e02a68` 与 `0x1e0cfd0` 遍历该列表并对每项 `bl 0x2bf8a50(entry, w1=0)` 发起装载。**下一步**：在 `0x1e02a80`/`0x1e0cfd0` 记录 M 计数、entry 与 entry→rec idx，确认 0/47 是否在该列表/是否被边界跳过；同时在 addJob `0x2c4c930` 提前返回路径记录 job 的 rec idx，区分“未发起”与“被 JobQueue 丢弃”。**结构修正（nxweb-fd [sq]/[aj]）**：56 条记录**全部提交**（`[sq] sub idx=0..55 tid=35`，job=`rec+0x18`，无跳过路径）；但 addJob `0x2c4c930` 的 x0 是 **`rec+0x18`（内嵌在静态记录里的 job/task 对象，vptr `0x3c0ef00`）**，x1 是 delegate 描述符（vtable `0x3c0d168`），不是 JobQueue。因此：
  - `[x19+0x40]` = **`rec+0x58`（phase）**，addJob 只接受 phase ∈ {0,1,6}（5 需 TLS 匹配），其余丢弃；
  - `[x19+0x28]` = `rec+0x40`（owner）；
  - `[x1+0x10]/[x1+0x18]` 是描述符字段（都为 0 时丢弃）。
  下一步数据：若 0/47 被丢弃，`[aj]` 会显示提交时 phase 为 2/3/4/7（瞬态非零）；若 `[aj] ok`，则已入队，问题在 worker/delegate/资源装载下游。**`[aj]` 实测**：idx 0 与 47 都返回 **ok**（ph=0、ow=0x2，56 条全部入队）——addJob 丢弃假设排除，丢失在 worker 弹出/delegate 执行/资源完成下游。
      - **jt-fix 后（nso.py 修正 ldrsw 基址）**：最新一轮 **56/56 条记录全部到达状态 2**（`[rw]` v=0x2 共 56 次，idx 0 在约 10 s 完成）；但 app 状态 4 仍不变、`[scene+0x8d0]+0x40=3`、`[tp]` 输出停在 n=1700（恰好是 idx0 完成前的采样）。扩展后的 `[tg]` 显示场景 job 创建时：`job=0xb3b603f0 vt=0x3c0ef00 j20=0xb3b60200(队列) j28=0(worker 未分配) j40=0x2 j44=0 j58=0x3c00a40`——phase 从 2（running）后来变为 3，app 门要求 6，且没有任何监视捕获到 +0x40 的后续写入（2→3 来自未探测的 phase 机路径）。
      - **重要工程注意**：手工改 `build/lift/main/part_0040.c` 注入的探针（`[hot]/[tx]/[tj]`）即使在同一 pc 上（`[tp]`/`[tg]` 有输出）也**从不触发**——执行的副本不是手工补丁所在副本。探针请一律走 `tools/lifter/probes.json`（emit_probes 注入所有副本），否则重新 relift。
      - **运行方差**：同一探针构建三轮 `[ld]` 分别为 182 / 0 / 2，`[tp]` 24 / 0 / 0——loader 链存在竞态或对线程调度敏感；加上同组会话在改 `nvn_hle.c`/新增 `sha256.c`，需要稳定树后再复跑基线确认。
      - **Phase 写入的别名假设**：**HEAPU8 导出 + relift 后复跑（06:2x）**：构建脚本已加 `EXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8,HEAPU32,HEAPF32`；`zz_tg` 通过（2.5 m），`[ld]=182`、`[tp]=20`、`[rw]=370`（56 次 v=0x2 全部完成）。`[tx]/[tx2]/[tj]` 仍为 0，但关键在 `[tp]` 的**调度计数在 n≈1700 后不再增长**——最后一次正好在 idx 0 完成（log 行 5233）之后：title 线程**再也没有回到轮询头**，说明它卡在**某一次迭代内部**（`0x1e13c84..0x1e13c90` 的 guest 自旋锁 CAS，或 `0x3128220/0x3128230` 的 10 ms 睡眠），而不是从 `0x1e13d70` 放行。下一步：对动态锁字 `[x28+0x948]`/`[x19]` 加存储监视（捕获 x19 于 `0x1e13cfc`），并统计 tid 35 的 svc 0x0b/0x11 调用；若锁值被某线程置位后其持有者阻塞/退出，即为 guest 自旋锁死锁（与 A16 同类）。**PLT 解析**：`0x3128220=nn::os::ConvertToTimeSpan`、`0x3128230=nn::os::SleepThread`、`0x3128290=nn::os::WaitLightEvent`、`0x3128040/50=Lock/UnlockMutex`、`0x3128110=ClearLightEvent`、`0x3127fb0=GetTlsValue`。`SleepThread` HLE 已把单次睡眠封顶 10 ms（`main_wasm.c:960`），因此 title 线程不可能卡在睡眠；结合 `[tp]` 停止增长，最可能是卡在 `0x1e13c84..0x1e13c90` 的 guest 自旋锁 CAS（锁字 `scene+0x948`，x28=scene=0xb3b1e040 非空页），即**锁持有者阻塞/退出导致的死锁**（与 A16 同类）。需对动态锁字加存储监视（在 `0x1e13cfc` 捕获 x19）并统计 tid 35 的 svc 0x0b/0x11。**更精确的挂起点**：轮询体内 `0x1e13c84` 置位 `scene+0x948` 的 bit1（guest 自旋锁），`0x1e13cb4` 在**持锁状态**调用 `nn::os::WaitLightEvent(scene+0x980)`（PLT `0x3128290`），之后才 `ClearLightEvent`（0x1e13cd0）并清 bit1（0x1e13ce0）。若该 LightEvent 永不 signal，线程阻塞且持锁——与 `[tp]` 停在约 1700 次（10 ms×1700≈17 s）完全吻合。
**仲裁器地址别名丢唤醒（强假设）**：`svc_wait_address`/`svc_signal_address` 的“字”经 `nx_g2p` 解析（别名感知），但 `NxArbSlot` 以**原始 guest VA** 为键（`arb_get(addr)`/`arb_find(addr)`）；若 loader 通过虚拟池别名 signal 同一个 LightEvent，signaller 找不到 slot（`nw==0`）走 type-2 的无等待者分支（word:=value+1），而等待循环只看 `s->tokens`/deadline、**从不复查字** → 唤醒丢失、无限等待。修复候选：(a) 等待/信号都用物理地址 `nx_g2p()` 作键；(b) 等待循环每个 slice 复查字，条件不再成立即返回 InvalidState。
**探针修正**：现有 `[tw]` 按 svc 的 lr∈`0x1e12210..0x1e17100` 过滤，但 svc 0x34 由 **SDK 包装层**发出（lr≈0x432xxxxx），因此永远不会命中——应按等待地址范围（`scene+0x900..0xa00` 及其别名）过滤，并打印 raw/phys/type/val/waiters/tokens/result/tid。
**已实现（nxweb-2a，待构建验证，`main_wasm.c`）**：
  - 仲裁槽改为**物理地址键**：等待侧 `arb_get(phys)`、信号侧 `arb_find(phys)`（`phys = (uint8_t*)w - nx_mem`，w 已由 `guest_u32` 经 `nx_g2p` 解析）；
  - 等待循环每个 slice 前**复查字**：`ready = (type==2 ? v!=val : v>=val)`，成立即返回 `INVALID_STATE` 并跳出——即使 signaller 找不到槽（别名/先信号后等待）也不会丢唤醒；
  - 新增 `[aw]`（等待）与 `[ag]`（信号）探针：当物理地址落在 `nx_app_scene+0x900..0xa00` 时打印 raw/phys/type/val/count/word/tid/lr，用于确认标题 LightEvent 的等待/信号是否落在同一物理地址、是否发生丢唤醒。
  - **首次构建验证（08:57 构建，含同组会话 g2p/draw-packet 改动）**：`zz_tg` 三轮框架未进入（`frames=0`），12 个 guest 线程全部停在 `svc 0x1c` 条件变量等待（`[wk] stalled`），主线程 pc 在 SDK PLT `0x452ce3c` 附近；`[aw]/[ag]/[ld]/[tp]` 均为 0。与 08:5x 基线（`frames=164k`、`[ld]=182`、`[tp]=20`）明显不同，需要区分：a) 同组会话的 g2p/worker 改动；b) 本次新增的“等待循环复查字”造成**伪唤醒**（word 被非事件写入改变 → 提前返回 InvalidState，破坏启动同步）；c) worker 在 09:00 的并发编辑。下一步：等同组会话同构建复跑结果；若同样 `frames=0`，先回退“复查字”保留物理键重建（可加 `NX_ARB_RECHECK` 编译开关）。
`[tg]` 的 `tbg+0x40` 存储监视从未触发，但 `[tb]` 读到 +0x40 已从 2 变为 3——说明写入走的是**虚拟内存池别名**（`nvnMemoryPoolMapVirtual`，`nx_g2p` 的 `NX_ALIAS_BASE=0xF0000000` 映射），身份地址比较捕获不到。下一步把 `[tg]` 的监视改为**物理地址比较**（对 alias 地址查 `nx_alias_map` 得到 phys，与 `tbg+0x40` 的 phys 比较），即可捕获 2→3 的写入者 pc。两者恰好是 **B 表首项（0..17）与 A 表末项（18..47）**，即列表边界，指向队列/链表的头尾处理，而不是单个资源特性。worker 列表遍历 `0x2c7cba4..0x2c7cbfc` 在 `ldrb w8,[job+8]; cmp #5; b.lo 0x2c7cc00` 处**遇到第一个 flags<5 的项就退出**（不是跳过），若 0/47 的 flags<5 且位于链头/链尾，就会导致后续项不被处理。下一步：对 `jo=0x3cef060/0x3cf7a70` 记录 worker 是否遍历到、链表头尾指针、job+8 flags 与 delegate 调用返回；并打印 0/47 描述符的资源名（desc+0x18/0x30）。**新线索（nxweb-fd [k1]/[k2] 进行中）**：idx 0/47 的“job kick”工厂调用 `0x2bfa150` 疑似不返回。静态：该函数内有 **5 个 ldxr/stxr CAS 自旋环**（`0x2bfa218/0x2bfa2f4/0x2bfa31c/0x2bfa380/0x2bfa3c4`），lifter 将 ldxr/stxr 映射为 `nx_excl_load/nx_excl_store`（`runtime/include/nx_ops.h:174-205`，C11 compare-exchange + 状态寄存器）；若挂起 pc 落在这些环内，则是 CAS 活锁（另一 guest 线程持续改同一字，或嵌套 ldxr 覆盖 `c->excl_addr`）。若挂起在 `0x2bfa24c`（`[x19+0x188]` vt[0]）或 `0x2bfa2b4`（vt+0x90），则是 loader bank 工厂内部的阻塞等待而非原子操作。下一步：按挂起 pc 区分，并记录自旋字地址/值与并发写者线程。`[st8]`（cpu.h，0x3c9f420..0x3c9f437 写监视）与 `[tb]`（d8d0/d8d0_40/rs/rf8/rf24/s420/s42c/s42d/s424）已在树中。
      - **`[rw]` 存储监视（2026-11-22 02:1x，注入 cpu.h `nx_watch_store`）**：命中 `0x3cef048 + k*0x2f0`（k<0x100）的记录首字写，打印 `rec/v/sz/pc/tid/lr`，上限 300 条。目的：抓出把记录状态 1→2 的生产者。B 表首项已实测到 2，说明至少有一个生产者在跑；若 A 表 30 项从未被写，则其生产路径（或生产者的唤醒）缺失。跑完 `zz_tg` 后据此定位生产者线程及其入口。
      - **记录归属**：`0x3cef048 + k*0x2f0` 的 48 个句柄被 stage 管理器分到两张表——B 表（`M+0x180`，18 项）对应记录 0..17，A 表（`M+0x560`，30 项）对应记录 18..47（`0x3cf2528 = base+0x12*0x2f0`）；即一张静态数组按 18/30 切成两段。记录 `+0x40` 指针与 `+0x58` 相位（调试转储 `0x2bffd20` 比较 `+0x58==5`），首字是标题体轮询的“就绪/状态”字。
      - **`[rw]` 实测（2026-11-22 02:19 轮，323 行）**：记录首字的写者已定位：
        - 构造器 `0x1032340` 先 `memset(0x3cef048,0,0x2f000)`（256 条记录），随后逐条 `str wzr,[rec]`（pc `0x103239c`，tid=1）。
        - **注册写 1**：48 条全部命中 `pc=0x2bffe10`、`tid=35`、`lr=0x2bffc74`，`cnt(=0x3d1e048)` 从 1 递增到 48。即 `0x3d1e048` 是“下一个空槽索引+1”，不是已注册计数；注册函数 `0x2bffc20` 是异步资源请求登记，登记后记录状态=1（pending）。
        - **状态 2 写者**：`pc=0x2bf867c`（函数 `0x2bf8560` 内），线程 tid=37（16 条）与 tid=34（1 条），`lr=0x2bf85c8`。仅 **17/48** 条记录到 2：idx **1、4、32..46**（A 表尾部 15 条 + B 表 2 条），其余 31 条整轮停在 1。此数据也解释了 `[tp]` 的 `s1=1/1/1/1`（A 前 4 条）与 `s2=1/2/1/1`。
        - **生产者函数 `0x2bf8560` 语义**：`x0`=异步 loader 对象，`x1`=请求描述符；`[x0+0x64]==3` 直接返回；`[x1]==1` 时取 `rec=[x0+0x170]`，加锁 `rec+0x2d0`，清 `rec+0x10`、检查 `rec+8`（链表哨兵 `0x3d1e050`），最后 `[rec+0x10]=x0`、`str 2,[rec]`（pc `0x2bf867c`），解锁；随后走 `0x2bf8a50`/`0x2bf8be0` 推进下一条。即 **2 = 单条资源装载完成**。
        - **推进门 `0x2bf8780`（谓词）**：返回 1 表示暂停，条件包括 `[ld+0x110]!=0`、`[ld+0x108]!=0`、`[ld+0x68]+0x50<1`、`[0x3d1e0d8]+0x167!=0`、applet 状态 `[0x3ccfc18]∉{0,7}`、或 `[[0x3ccfc08]+0x13d09]!=0`；全部通过才继续装载。两条 loader 线程（tid 34/37）当前都空闲在 LightEvent 上，说明它们不是忙等，而是 **队列被谓词/唤醒停住**。
        - **下一步（已注入 `[ld]`，重编译中）**：在 `0x2bf8560`（run）、`0x2bf8780`（pred）、`0x2bf8a50`（adv）入口打印 `ld/rec/[x1]/l64/p110/p108/q50/g167/app18/appb/lr/tid`，直接读出 17/48 之后到底哪个门为真，以及剩余记录是否还有 pending 请求、loader 是否曾再次被调度。
  - **地址修正（2026-11-21）**：早期探针把 file offset 当成了 guest VA（差 0x1000000）。正确地址：启动步骤机 `0x1df2f00` 的状态/计数/字节为 `0x3c9f328`/`0x3c9f32c`/`0x3c9f330`/`0x3c9f348`/`0x3c9f370`，对象 `0x3ccfb50`（+0x280 位）、`0x3ca3e48`；流程机全局为 `0x3c9f400`（计数）、`0x3cc6bb0`（g）、`0x3ca5490`（s）、`0x3ca4c38`、`0x3ce0e78`、`0x3ce0b58`、`0x3c99fb0`（阶段数组）。已同步修正 mem.c / overrides.c / cpu.h 的探针。
  - **150 s 整轮时间线（/tmp/botw.log，22:13 轮）**：流程状态 0→1→2→3 在前 2 s 内完成；状态 3 的装载门 `[0x3ce0b58]+0x30` 经 `0x2c72da0` 检查，约 52 s 后通过；~54 s `GameScene` 构造 `0x1df4eb0`（调用点 `0x1e41664`）、创建 BootUp 布局任务；~58 s 启动步骤机 `0x1df2f00` 执行一次并调用 `oe::FinishStartupLogo`（`0x31282b0`，lr `0x1df2f84`）。
  - **状态 8 就绪链已通过**：新增 `nx_tick` 失败记录器（pc∈[0x1e3bb00,0x1e3c500) 且 x0 低位为 0 时记录 fail pc/w0/x8/x19 与计数）与 `[fl]` 入口探针（`0x1e3a2f0`，1/s 打印 st200/cnt/g 字段/s+0x23d8 起 48 个 0x50 步长标志）。结果：`cnt=1, fail=0, nfail=0`，第一组 9 个阶段标志（s+0x23d8+0x50k，k=0..8）全部 bit1 置位，链未在任何 tbz 退出，状态推进到 9。即：就绪门不是当前瓶颈。
  - **状态 9 处理器 `0x1e3a3dc`（running/update）**：每帧处理 `[this+0x208]` 任务列表（`0x1dfd8b0([+0x208]+0x10)`），遍历 `[0x3cbf648]+0x188/+0x190` 的场景任务数组（每个任务 `vt[0]`/`vt+0x28`）；调用 `0x205f300([0x3ca51d0])`、`0x1e178d0([x25+0x10])`；检查 applet 状态 `[0x3ccfc18]`（==7 分支）与 `[0x3ccfc14]`（==4 分支），置 `[0x3ccfc29]=1`，再调 `0x2539c50`、`0x2a46910`；随后是一段带格式串（`0x3a7a300`/`0x3672174`）的 `0x2261620` 日志块与 `[0x3cc1440]` 显示对象初始化。整轮 st200 恒为 9、cnt 恒为 1 → 流程机停在 running 状态，Title 切换没有发生。
  - **资源位置**：`Title_00` 字符串在 RomFS 的 `Layout/BootUp.sblarc` 内（Yaz0 1,166,082 → SARC 2,732,152，字符串偏移 4,202）；`Pack/Title.pack` 的唯一成员 `Layout/Title.sblarc`（Yaz0 4,850,933 → 0xd643c8）在所有轮次中**从未被解压**（`Title.sblarc`/`Title_00` 在最新日志中 0 次）。不是资源缺失，而是场景创建没有发生。
  - **已试**：合成手柄从 8 s 起持续脉冲全部按键（0xFFFF/0，250 ms）——无变化，排除按键门。
  - **下一步**：在状态 9 的任务数组/任务更新处下探针，确认 BootUp 场景任务是否在推进、由谁负责发出“下一个场景”请求（`0x2a4ed50("RootTask")` 之后的场景切换点）；同时验证新加入的 `nvnDeviceGetTimestampInNanoseconds` 单调时间是否解除依赖 GPU 时间戳的定时逻辑（下一轮观测绘制数/标志变化）。
  - **首回序列与标题请求（nxweb-2a，静态+运行时解码）**：boot 步骤名 `[obj+0x728]` = **"初回シーケンス"**（UTF-8），状态机识别的标题相关步骤还有 `0x267f304 "TitleMenu モニタ用"` 与字节比较的 `"TitleMenu"`。共享处理器 `0x1df3420` 的第一道门是 **`x8=[0x3ca49b8]; if (*(u8*)(x8+0x2b)==0) goto 0x1df3694`**——为 0 时只做步骤名检查，跳过 `0x1df343c` 的标题请求路径（`bl 0x2c8b190`、`[x8+0x29]=1`、`[0x3ce0a98]+0x28|=0x20000`、`[0x3cc56d8+0x1d1b0]&=~1`、`[0x3ca3a70]+0x44c0|=0x20000`）。已请 nxweb-fd 在 1/s 采样中 dump `[0x3ca49b8]` 及其 +0x2b/+0x29/vtable；若 +0x2b 恒为 0，则该“首回/标题就绪”标志就是场景切换门；若为 1 则下探 `0x2c8b190`（遍历 `[0x3d20df8]+0x190→+0x198` 的 UI/输入节点，处理 +0xfc bit3）。
  - **同上，分支修正 + 运行时实测（2026-11-21 晚）**：`+0x2b==0` 并**不**跳过标题路径。完整走向（步骤名 = "初回シーケンス"）：`0x1df3438 cbz` → `0x1df3694` 比较 "TitleMenu" 失败 → `0x1df3704` 经两次 `vt+0x18` 刷新名字后与 `0x368a5a6 "初回シーケンス"` 逐字节比较 → 命中 → **`0x1df343c`**（与 +0x2b==1 走同一段闩锁）。状态 0 处理器 `0x1df2f00` 还会按名字分派：`"1st"/"2nd"/"Presentation"`、`"TitleMenu"`、`"初回シーケンス"`、`0x363a65c "StartupSaveCheckStage"` 均导向 `0x1df3420`。另注：`0x367f304` 才是 "TitleMenu モニタ用" 的实际地址（上文 0x267f304 为笔误）。
  - **闩锁对象运行时取值**：`[0x3ca49b8]` = `0x100015c8`（main.img 静态 .data，vtable `0x3b7e2f8`），`smhex@+0x28` = `00 00 01 00` → +0x28=0、+0x2a=1、+0x2b=0，`sm29=0`。另一路径 `0x1df3788` 会 `strh #1,[sm+0x28]`（得到 +0x28=1、+0x29=0），由 `0x1f96770([0x3cae348])` 非零触发——与观测一致，说明“已初始化”路径可能覆盖了 +0x29。新嫌疑点：闩锁第一步 `0x1df343c bl 0x2c8b190` 是否返回/阻塞。已加 `[tm]` 闩锁写监视（`sm+0x29/+0x2b`、`0x3ca5498`、`[0x3ca3a70]+0x44b0/+0x44c0`、`[0x3ce0a98]+0x28`、`[0x3cc56d8+0x1d1b0]`）与 `pc=0x1df3434` 门命中计数（`[ap]` 的 gate/b0/b1 字段）。
  - **`[sq]`/`[ap]` 实测（zz_st 190 s）**：`[0x3c9f328]` 完成一次 sweep（1→0xb，每步由 `0x1df4028` 写入），在 `0x1df3140` 复位：state=0、`[0x3c9f348]=0`、`[sc+0x1d8]=0x3c9f088`；此前 `seq(0x3c9f32c)` 从 0 涨到 0x65。之后 state 与 seq 长期为 0（驱动 `0x1df2bb0` 每 tick 自增并复位 state），步骤名仍为 `0xb3b1e774 "初回シーケンス"`。`[sc+0x2a8]=0xb3b1eca0`（`0x1e205dc` 写入）非空，`[sc+0x2a0]=0`，`[sc+0x1e0]=0xb3b1e1f0`。即首回序列走完 11 步后机器停在状态 0，未切到 Title。
  - **冻结点前移到包装任务（2026-11-21 23:15，与 nxweb-2a 合并证据）**：`[df]` 实测 `0x1df2f00` 为**间接 vtable 调用**，整轮仅进入 11 次，全部 `x0=0xb3b1e040 x1=1 lr=0x1def1a0`；返回地址证明调用链是 flow 状态 9 的包装任务 `0x1def180`（对象 `0xb3b1e1f0`，vtable `0x3b6b7d8`）→ `ldp x1,x0,[w+8]` 取 `x1=[w+8] x0=[w+0x10]` → `blr [x0]+0x28`。`[wv]` 实测包装任务**持续被调用**（150 s 约 5100 次，约 34 Hz），即任务仍在 flow 任务数组里、没有被摘除；但 `[w+0x10]` 的 `vt+0x28` 在 11 步 sweep 之后不再是 `0x1df2f00`——**真正的冻结是 callee 的 vtable 槽被换/对象被换**，`0x1df20b0` 因此从未被调度（`[gc]` 两轮均为 0），此前“场景 calc 停调”的结论应改为“BootUp 分派器停调”。
  - **latch2 静态收尾（2026-11-21 23:10）**：`0x1df3840` `x0=[x19+0x6f0]` → `0x1df3848 blr vt+0x18` → `0x1df3854 [x19+0x6f0]=0`，销毁持有步骤名的子任务；随后按步骤名逐字节比较 `"E3_2016/Presentation"`（0x1df3858..0x1df3948）与 `"Presentation"`（0x1df3950..0x1df39d8），本机步骤名为“初回シーケンス”，两者都不命中 → `0x1df39ec`：读 `[scene+0x93c]`、写 `[scene+0x940]=(==1)`，随后依赖 `[0x3cc2490]`，为 0 时走 `0x1df3cac`（用 `[scene+0x1e0]/[scene+0x1d8]` 的 `vt+0x10` 与 `0x3c9f028` 比较）。整段 latch2 尾部没有任何 `[0x3c9f680]+0x2a8` 场景请求写入；`0x1df2f00..0x1df5600` 内对 `0x3c9f680` 的唯一写入是 `0x1df517c`（GameScene 初始化，0x1df50c8 内）。
  - **calc 无操作路径（静态）**：若 `0x1df20b0` 在 `[scene+0x6f0]==0` 下被进入，`0x1df2210` 刷新名字后与“初回シーケンス”比较命中 → `0x1df2294`：`[scene+0x1d8]=0x3c9f148`、字符串池维护，然后 `[scene+0x6f0]==0` → `0x1df26b0` 直接返回，**不会**到 `0x1df2378` 调分派器。故即使 calc 恢复调度，只要步骤名仍是“初回シーケンス”也只会空转；下一步必须找到 sweep 后 `[w+0x10]` 的新 vtable+0x28 目标（[wv] 修复版正在测）与其返回值是否置位 `0x1e3c1f0` 场景切换分支。
  - **2026-11-22 静态续查（nxweb-fd）——场景切换处理点与“自我阻塞”**：
    - **停放是设计**：manager 尾部 `0x1e1d0b8` → `[x28+0x1e0]->vt[0x20]` = `0x1def180`（对象 `0xb3b1e1f0`，vtable `0x3b6b7d8`）→ `ldp x1,x0,[w+8]` 取 scene/delegate → delegate thunk `0x1ded550` → `[scene_vt + 0xa8]`。三个静态 delegate：`0x3c9f028`(+0x28=0x88, adj=1) → scene vtable `0x3b6b5b0[0x88]=0x1df20b0`（真正 calc）；`0x3c9f088`(+0x28=0xa8) → `[0xa8]=0x1df2700`（base `ret`，停放）；`0x3c9f148`(+0x28=0xe8) → `[0xe8]=0x1df2bb0`（序列 tick）。第 101 tick 后 `[scene+0x1d8]` 被写成 `0x3c9f088`，即场景主动停放。
    - **请求真的没人消费（对象层）**：consumer `0x1e4ca30` 的三个调用者是 viewer 类的 FDE 片段 `0x1e2b400/0x1e2d9f0/0x1e31840`，分别位于 vtable `0x3b6c168+0x28`、`0x3b6c2a8+0x40`、`0x3b6c400+0xe8`。viewer 工厂函数 `0x1e10550`（真正的 prologue；内部 `0x1e108a8/0x1e108d4` 走 `operator new(0x278)` 并写 vptr `0x3b6c168/0x3b6c210/0x3b6c238`）在 main.img 中**零 BL、零 reloc 指针、零分支引用**，完全不可达；vtable `0x3b6c400` 的静态对象由 init_array 项 `0x1018090`（表项 `0x3c88010`）构造，但其 update 只由 applet session `0x1e011b0` 调用（`[af]=0`，从未进入）。→ “Demo102_0 请求永不消费”由对象构造层决定，不是查表失败。
    - **真正的切换处理点**：状态 9 每帧调用的 `0x1e178d0` 尾部只重放旧场景 delegate；另有大型场景管理器更新函数 **`0x1e0bcd0`**（vtable `0x3b6ba60`）在 `0x1e0ca00` 读 `[this+0x6e5]`，为 0 时进入 `0x1e0cb14`：清 `+0x6e6/+0x6e5`、清 `[0x3cceaf0]+0x1241`，随后
      `ldrb w8,[0x3c9f40b]; cmp #1; b.ne skip; ldrb w8,[this+0x8c9]; cbnz skip; bl 0x1e10470`。
      即：**仅当 `[scene+0x8c9]==0` 才调用切换处理器 `0x1e10470`**。`0x1e10470` 另有前置条件：`[0x3ca51d0]!=0`、**runtime VA `0x3c9fd98` bit0==0**、且 `[0x3ca51d0]+0x3c ∈ {0xa,0xb,0xc,0xd}`，否则立即返回。此前此处写成 `0x3c9ed98` 是地址错误，见本节 2026-11-28 更正；`0x3c9ed98` 是请求 SafeString 缓冲区指针槽，不能充当该 gate 的证据。
    - **自我阻塞链**：第 101 tick 的 state>=0xb 路径（`0x1df312c..0x1df3148`）恰好把 `[scene+0x8c9]` 置为 `(w1&1)=1`（同时清 `[0x3c9f348]`、写 delegate `0x3c9f088`）；而清除 `+0x8c9` 的唯一（热路径）写点在 `0x1e081ac`，属于 `0x1e0bcd0` 的另一分支。若该分支不执行，`[scene+0x8c9]` 永远为 1，`0x1e10470` 永远不被调用——与“请求已发出、整轮不消费”的观测完全吻合。
    - **待运行时确认（探针计划）**：`[tm]` 入口 `0x1e0bcd0`；`[tm2]` 片段 `0x1e0cb14` 与 `0x1e081ac`（lifter 对跨 FDE 条件分支会 `nx_next=target; nx_dispatch()`，emit.py:231，故片段入口探针有效）；`[tf]` 入口 `0x1e10470`；`[tx]` `0x1e50e40`；`[ty]` `0x1e51320`；一次数据快照打印 `0x3c9f40b/0x3c9f40c`、`[0x3ce1e30]+0x5c0/+0x5c8`、`[scene+0x8c9]`、`[scene+0x6e5]`、**`0x3c9fd98` gate byte**、`[0x3c9ed98]` 请求缓冲区指针/首字节（单独列出，不作 gate）、`[0x3ca51d0]+0x3c`、`0x3c9f404`、`[0x3ca49e8]+0x40`。若 `0x1e0bcd0` 根本不运行，则下一步是找“应由谁提交 vtable `0x3b6ba60` 的栈 delegate”（构造点 `0x1dfee78`，同函数在 `0x1dfee24` 调 `0x1e011b0`）。
  - **2026-11-22 凌晨运行时定位（nxweb-fd，[tg]/[as] 探针）——真正的当前停顿点：舞台装载 applet 状态 4**：
    - 先纠正上一段的函数边界：`0x1e0bcd0` 是独立小函数（FDE `0x1e0bcd0..0x1e0bd50`，vtable `0x3b6ba60` 槽 0，由 RELATIVE 重定位填充）；包含 0x1e0cb2c 门的是另一个大函数 **`0x1e0c130..0x1e10470`**（chunked），其唯一调用点是 `0x1e07f3c`，位于 **`0x1e07b90`（舞台装载/“タイルバックグラウンド処理終了待ち”状态机）** 的 state=11 分支。
    - `0x1e07b90` 的状态取自 `[0x3c9f420]`，入口 `0x1e07bd0 ldr w8,[x24,#0x420]; cmp #0xc; b.hi → 0x1e081ac; br [跳转表 0x36112c4]`。跳转表 13 项：0→0x1e07bf0、1→0x1e0873c、2→0x1e07d74、3→0x1e07dcc、4→0x1e07e0c、5→0x1e0877c、6→0x1e087f8、7→0x1e07e4c、8→0x1e08840、9→0x1e07ec4、10→0x1e088ac、**11→0x1e07f2c（进入 0x1e0c130 的唯一入口）**、12→0x1e08148（清 `+0x8c9`）。
    - `0x1e07b90` 由 applet pump **`0x1dfd8b0`** 在 `0x1dff0e0` 调用（x0=0xb3b1e040 场景，x1=1）；pump 本身由 boot 流程机状态 9 在 **`0x1e3a3e4`** 调用——正是 `[pm]`/`[pe]` 已证实每帧运行的路径。
    - **实测状态序列（[as]，zz_tg 220 s）**：state=0 连续 23 次 →1→2→3→**4**，随后 state=4 一直持续到运行结束（>3600 次 pump 调用，采样点 n=200/400/…/3600 均为 4）。state=4 走 0x1e07e0c 分支，最终在 `0x1e0a13c` 处因 `[0x3cc4b28]==0` 直接返回（epi lr 恒为 `0x1e09a20`，即 0x1e09a1c 的 `bl 0x3128070` 之后未再发生任何调用）。
    - 结论：`0x1e0c130` 的状态机、以及其内部 0x1e0cb2c→`0x1e10470` 场景切换门，**本轮从未被执行**（`[tg]` 对 0x1e0bcd0/0x1e0ca00/0x1e0cb14/0x1e0cb3c/0x1e0cb44/0x1e08148/0x1e081ac/0x1e10470/0x1e10550 全部 0 命中；`[sm2]` 0 命中）。因此“0x8c9 自我阻塞”不是当前的第一道门，第一道门是**舞台装载 applet 停在状态 4（等待瓦片后台处理结束）**。
    - **[s4] 实测（zz_tg 220 s，已确认）**：进入 state=4 后 `42c=1`、`42d=0`、`424=0`、`428=0x3e4ccccd`(0.2f)、`[0x3cc4b28]=0`、`[scene+0x8d0]=0xb3b603f0` 且 `+0x40=3`；n=200/400/…/3600 采样完全不变。与静态推断一致：0x1e09a68 处 `42d!=1` → `b.ne 0x1e0a13c` → `[0x3cc4b28]==0` → `cbz → 0x1e0af60`（返回，不增状态）。
    - **静态锁定的因果链（2026-11-22 01:00，全 image 扫描）**：
      - `0x3c9f42c` 的唯一写入点是 **`0x1e0be8c`**（函数 `0x1e0be20..0x1e0bf90`，置 1；同处 `0x1e0be94` 清 `42d`、`0x1e0be9c` 清 `428`）。运行时 `42c==1` 证明该函数**确实执行过**。
      - `0x3c9f42d` 的唯一写入点是 **`0x1e16c68`**（置 1 并把 `428` 写成 `1.0f`），位于大函数 **`0x1e12210..0x1e170b0`**。该函数正是 `0x1e0be20` 通过 std::function delegate 注册到 **`[scene+0x8f0]`** 的 **invoke**（delegate 布局 `{vptr=0x3b6baf0, self=scene, fn=0x1e12210, 0}`；`0x1e17130` 只做拷贝构造，`0x1e17110` 是 invoke thunk：`ldp x8,x1,[x0,#8] … br x1`）。即：**“瓦片后台处理完成”回调 `0x1e12210` 从未被调用**。
      - `0x1e0be20` 的调用点仅两处：`0x1e085d0`（前置：`[0x3ca4c38]+0x28 == 0`）与 `0x1e09664`（applet 名字逐字节比较命中后）；两者都在 `0x1e07b90` 函数体内。启动后它把 `[scene+0x8d0] = [scene+0x8e0]`（瓦片后台控制器对象）并调用 `0x2c4c930` 启动；`[scene+0x8e0]+0x40` 状态机停在 **3**（完成值是 6，见 0x2c4c978 对 5/6 的比较）。
      - `[0x3cc4b28]`：没有任何直接 store（对 `disp=0xb28` 的全 image `str/strb/stp/…` 扫描命中 195 处、`disp=0xb20` 139 处，无一处基址为 `0x3cc4000` 的 `+0xb28`），也没有任何 `adrp/add → 0x3cc4b28` 的地址物化。相邻的 `0x3cc4b20` 由 `0x1df6830` 写入（`str x23,[x9,#0xb20]`，同时构造 0x3b8 对象）。因此该管理器大概率**在本阶段允许为 0**（0x1e0a13c 的 null 分支只是跳过注册动作，不阻塞状态递增）；其创建者另案追查，不是当前第一断点。
      - 结论：**当前唯一的第一断点是瓦片后台完成回调 `0x1e12210` 未被派发/执行**。谁应调用 `[scene+0x930] → &scene+0x8f0`（`0x1e0be20` 把该地址写入 `[scene+0x930]`）尚未定位，正在扫描全 image 对 `[x+0x930]` 的读取点与本路径上的任务队列。
    - 下一步（探针 `[tb]`/`[tb2]`/`[tb3]`）：在 `0x1e12210`、`0x1e0bf90`（另一处注册的 invoke）、`0x1e121d0`/`0x1e17110`（std::function invoke thunk）、`0x2c4c930`（启动）以及 `0x1e0be20` 打印命中次数、`[scene+0x8e0]`、其 `+0x40/+0x28/+0x50` 与 `[scene+0x930]`。目标：确认 delegate 是否被任何派发器读取，还是整个“瓦片后台”任务队列（线程/job）在我们 runtime 中根本不存在。

- [x] A13. SLink2DB（Yaz0 流式解压）竞争：主线程在 `0x233f320` 解析 XLNK 时读到工作线程（pc `0x291f9a0`）尚未写完的缓冲区。已在 `main_wasm.c` 让 `svcWaitSynchronizationN` 对 guest 线程句柄做 `pthread_join`（每线程只 join 一次、不 join 自身），并把 boot 线程身份提前声明。
  - **验证（run11）**：`[xl] first mismatch at 0x438068 of 4423784`——mismatch 等于全长，缓冲区已完整，竞争消除。此前“解压到别的目的地”的多轮漂移是堆地址随轮次变化导致的观测混淆，不是目标指针错误。
  - 追加证据（nxweb-2a）：把 `svc 0x0b` 也记入同步环、环扩到 4096 后，`nx_dump_boot_ring()` 显示 boot 线程在解析前**没有任何等待**，只有 7 次 `svc 0x1d` 广播 `cond=0x4bf120c`（全局 .data），随后就 `ldr [x27+0x60]+0x15e0; cbz; bl 0x233f320`。因此“解析前缺等待”不是解析处的 HLE 提前返回，而是更早的“装载完成”等待提前放行（或装载本身被当成同步执行）。`[dv]` 监视显示 buffer+0x100 每轮只有解压线程（tls=0xe008000）写一次，但解析时有效前缀在 0x1..0x12b 间随机变化，说明解析与解压确实并发。下一步：定位 `0x232efc0`/`0x2a52160`（SLinkUserCreate*）提交的任务，在“提交→发布资源指针→解析”之间找到应等待的完成标志；若它由 sead DelegateThread 在调用线程内联执行，则需实现该内联路径，而不是改内核 wait。
  - **最新决定性观测（nxweb-2a，2026-11-21）**：在 boot 线程广播后加 2ms yield 无效。更关键的是某一轮解析时 SLink2DB 缓冲 `0xa93b17a0` **完全为空**（first mismatch 0）：整轮 `[dz]`（该缓冲任何写入）、`[sy]`（解压符号追踪）、`[dv]`（覆盖 +0x100 的写）均为 0 条记录；而 guest 线程 8 在 2s 时确实在解压器内（pc `0x291fa0c`，lr `0x226db78`），4s 时停在其 TLS 队列上。说明解压器在跑，但**写往另一个目的地**；其他轮次则写入 0xa93b17a0 的前缀（写到哪里随轮次变化）。资源对象位于缓冲前 0x40（`0xa93b1760`，vtable `0x3c0fb30`，`+8=buf`、`+0x10=cap=size+0x18`、`+0x14=size=0x438068`、`+0x18=1`、`+0x20=vtable 0x3c0fbb0`）。下一步优先验证“解压任务的目标指针与资源 `res+8` 不一致/旧分配”：在解压器入口记录驱动对象的目的基址，与 `[ctx+0x60]+0x15e0` 的 `res+8` 对比。
  - **并行会话 nxweb-fd 的同轮数据**：`[yz2]` 显示流式 Yaz0 状态对象 `st=0x1ae07630`，`st+0x100`(out)=`0x4a5cb000`、`st+0x180`(in base)=`0x1b209640`，与解析侧其他轮记录的 `resbuf=0xa93b17a0` 不同。需在**同一轮**日志里同时打印解析用的 `res/res+8` 与解压器的 `st+0x100` 才能定论（堆地址随轮次漂移，`0x4a5cb000` 也可能是当轮 SLink2DB 的缓冲）。同轮相等 → 就绪门闩/驱动提前退出问题；不等 → 解压目标分配错误。
  - **驱动循环线索**：main `0x226db10` 的读取/解压驱动循环 `cmp x1,[x19+0xc8]; beq done; blr [vt+0x88]; ldr w8,[x19+0xc0]; cbnz ...`。工作线程若在流中途停住，优先检查 `[x19+0xc8]`（期望结束指针）、`[x19+0xc0]`（停止/错误标志）与 vt+0x88 的返回值；并检查 `0x432f1a0`（InternalConditionVariable::Wait）调用前的临界区 owner 断言是否误触发（我们的 `svcArbitrateLock` 从不设置 0x40000000 contended 位）。
- [ ] A11. 修正 CMIF 控制命令编号（已定位）：IHipcManager 顺序为 0 ConvertCurrentObjectToDomain、1 CopyFromCurrentDomain、2 CloneCurrentObject、3 QueryPointerBufferSize、4 CloneCurrentObjectEx；此前 2/3 错位导致 `DuplicateSession` 拿到无 move handle 的 QPBS 回复并返回 0 句柄，最终 `SendSyncRequest(0)` 触发 nfp assert。改动在 `runtime/src/ipc.c::control()`，待重建验证。
- [ ] A12. nfp 初始化：`nn::nfp::Initialize`（SDK `0x300370`）已加 `ret0` 覆盖；若后续 `GetUserInterface` 返回空仍被解引用，则在 `runtime/src/overrides.c` 追加 `GetUserInterface`/`CreateUserInterface`/`AttachAvailabilityChangeEvent` 等桩。

## 阶段 B — NVN 设备/窗口/队列与首帧路径
- [x] B1. 帧事件/节奏：早期观察（`0x2cfd490` 反复 `0x2cfb700(obj,100ms)` 等 SystemEvent，cnt 每次 +100）已被后续运行覆盖——NVN 侧实际已走得很远（512 个 proc 取到，命令缓冲在录制，出现 `nvnQueueFenceSync`、`nvnCommandBufferCallCommands`、`nvnWindowSetCrop`，`nvnQueueSubmitCommands`/`nvnQueuePresentTexture`/`nvnWindowAcquireTexture` 均在调用）。
  - **帧路径已完整跑通（run24，present 20000 处的环形转储）**：主命令缓冲 `0x111cf3e0` 每帧 `BeginRecording → SetRenderTargets(1,0x9efebb8,0x9efeb70) → SetScissor/SetViewport/SetDepthRange → Barrier → 全套 Blend/ChannelMask/DepthStencil/Polygon 状态 → BindVertexAttribState/BindVertexStreamState/BindVertexBuffer(0,0xa0684040,0x80) → DrawElements(mode=4,type=1,count=6,indices=0xa06840c0) → EndRecording`，随后 `nvnQueueSubmitCommands(0x111ca020,1,0x100017f0) → nvnQueueFenceSync → nvnQueueFlush → nvnQueuePresentTexture → nvnWindowAcquireTexture`；同帧还有 3 个辅助 cb 做 `ClearColor`。即**每帧仅 1 个 6 索引 UI 四边形**（参考实现 nvn_obj.h 指出 BOTW 的 6 索引 draw 都是 UI 布局四边形）。
  - **整个进程只创建过 1 个 shader program** 一句作废：`[nvnp]`/`[nvns]` 显示共有 66 次 `nvnProgramInitialize`、67 次 `nvnProgramSetShadersExt`，绘制时绑定的是 program `0x9892a128`（stages=0x3f）。真实场景（Title/Field）的 program 尚未创建——游戏仍处于**启动/加载画面**状态。
  - 已插入诊断：`_nx_guest_bt`（boot 线程帧指针回溯）、`_nx_guest_threads`（全部 guest 线程 pc 普查）、`[nvnp]` BindProgram、`[nvnd2]` 绘制内容、`_nx_svc_hist_dump`（boot 线程 svc 调用点直方图）。
- [x] B1b. **N5 已实现并验证（run27）**：`nvnBufferMap`/`nvnMemoryPoolMap` 返回 pool CPU 基址 + 偏移，`nvnMemoryPoolMapVirtual` 把虚拟池别名为物理池存储（单块连续映射），`nvnCommandBufferUpdateUniformBuffer` 按 `(cb, address, size, offset, align, data)` 真正 memmove。结果：该帧的 6 索引四边形从全 0 变为真实数据——索引 `0 2 1 1 2 3`，顶点缓冲 8×16B（位置 -0.5/0.5、UV 0/1），uniform 块 `0xa066e010` 有内容。**证明此前黑屏的四边形是退化几何**。
  - 仍未进入 Title 场景：加载/标题循环以 ~1350 帧/s 空转（每帧仅 ~10k 指令，即大部分时间在等 svc），202k 帧/150s 中 present 仅 24k；全部 pack（Bootup/Title/TitleBG 各 ~20–147 MB）已整包 bigread 完成，ActorInfo.product.sbyml 的 Yaz0 流式解压仍在后台驱动。
  - 线程普查（120s/150s）：main 与 thread 4 阻塞在 cond `0xa06e35d8`；thread 29 在 `0x226db10` 的 250us 自旋锁重试循环（lr=0x226db78）；thread 17/30 分别 100ms/10ms 定时等待；thread 31/32/34 与 14 为 audren 渲染线程持续运行。下一步用 `[sh]` 直方图确定主循环每帧等待的具体 svc 调用点。
- [~] B2. `nvnWindowAcquireTexture` → `nvnQueueSubmitCommands` → `nvnQueuePresentTexture` 帧循环骨架：**已在跑**。22:13 轮日志显示 presents 累计到 20000、draws=3795、clears=11160、callcmds=7518；首次 draw（`nvnCommandBufferDrawElementsInstanced`）发生在 present 12550，随后 7450 帧里持续有绘制；命令流包含 BeginRecording/AddCommandMemory/UpdateUniformBuffer/BindVertex*/DrawElements/ReportCounter/EndRecording/Submit/FenceSync/Flush/Present/WindowAcquire。
  - 已修（22:19 构建）：`nvnQueueFenceSync` 原来是未实现（返回 0、未填 sync）；`nvnSyncWait` 原恒返回 0（NVN_FALSE）；`nvnWindowAcquireTexture` 原来把 sync 对象清零并恒返回 0、纹理索引恒 0。现在：队列同步执行 ⇒ fence 返回时已完成（sync 值递增、返回 TRUE）；`nvnSyncWait` 返回 TRUE 并首次打印 8 次；`nvnWindowBuilderSetTextures` 记录交换链长度；Acquire 轮转槽位并返回 TRUE；新增 `nvnSyncGetValue`。
  - 新增 `nvnDeviceGetTimestampInNanoseconds`：用宿主 19.2 MHz 计数器换算为单调纳秒（原来 K_GET_VALUE 恒 0，每帧两次；可能冻结依赖 GPU 时间的定时/动画）。
  - 新增渲染器导出（供 worker 的 WebGPU 心跳/清屏使用）：`nx_nvn_presents()`、`nx_nvn_draws()`、`nx_nvn_clears()`、`nx_nvn_last_clear(float*)`、`nx_nvn_last_clear_mask()`；`nvnCommandBufferClearColor` 现在同时记录 `Colori`/`Colorui` 变体的最后清屏色。**注意**：`frames`/`waits` 计数是 audren RequestUpdate 次数（约 1350/s），不是显卡帧率；帧率看 presents。
  - TEMP DEBUG：`[nvnfps]` 每 2 s 打印 presents/draws/clears/最后清屏色，供下一轮验证。
- [ ] B3. 保证主循环稳定运行（≥30 秒无 abort/活锁），Playwright 断言新里程碑。

## 阶段 C — WebGPU 后端 MVP

- [x] C1. 画布 + WebGPU 设备/交换链 + clear/present（MVP 已完成，2026-11-21）：`botw.html` 增加 1280×720 `<canvas>` 并 `transferControlToOffscreen()` 交给 worker；`botw-worker.js` 在 worker 内 `requestAdapter/requestDevice`、配置 `webgpu` 上下文、每 16 ms 一次全屏 `draw(3)` + clear/present（测试着色器：渐变+网格+按帧计数移动的相位），并在画布下新增 HUD 实时显示 `frames/waits/pc`。浏览器日志 `webgpu: adapter ready (bgra8unorm)`；合成截图 `/tmp/nxweb-canvas.png` 证明 present 链路端到端可用。
  - 已接线（2026-11-21，nxweb-2a）：nxweb-fd 在 `nvn_hle.c` 导出了无指针 ABI `nx_nvn_presents/nx_nvn_draws/nx_nvn_clears/nx_nvn_last_clear_rgba/nx_nvn_last_clear_mask/nx_nvn_window_w/h`；worker 用 `last_clear_rgba`（0xAABBGGRR）作为 render pass clearValue、用 `presents` 驱动扫光相位，HUD 显示 `presents/draws/audren/waits/pc`，全部 `typeof m._nx_* === 'function'` 特性检测，旧构建仍可用。实测同一轮：15 s presents=10207/draws=0、60 s presents=10703/draws=309/audren=87781、120 s presents=17485/draws=3709/audren=156634；clear 恒为黑色。截图 `/tmp/nxweb-canvas-{a,b,c,d}.png`（黑底 + 极淡扫光/网格，证明 present 管线但游戏内容仍为纯黑）。
- [x] C2. 一个已知 shader 走 Maxwell→SPIR-V→WGSL；reflection 驱动 bind group。
  - **首帧几何已抓到（可直接用于近似绘制）**：`nvnCommandBufferDrawElements(cb=0x111cf3e0, mode=4, type=1, count=6, idx=0xa06840c0)`，索引 `0 2 1 1 2 3`；顶点缓冲 `vb=0xa0684040+0x80`，4 顶点 × 32B：`(-0.5,0.5,0,0 | 0,1,0,0)`、`(0.5,0.5,0,0 | 0,1,1,0)`、`(-0.5,-0.5,0,0 | 0,1,0,1)`、`(0.5,-0.5,0,0 | 0,1,1,1)`（末两个 float 是 UV，中间 `(0,1)` 常量），程序 `0x9892a128`，uniform 块 `0xa066e010`（含 -1/1/0.5/-0.5 的视口矩阵样式）。`BindVertexAttribState/StreamState` 的格式数组在绘制时读到全 0（指针/时点问题），需要修正捕获才能做精确布局；当前可按“4 顶点 quad + 采样纹理”近似。
  - 渲染侧结论（2026-11-21）：presents/draws/clears 持续增长（150 s 时 20466/5224/15465），clear 颜色恒为黑色；即帧循环健康，缺的是 BootUp→Title 的场景切换（游戏侧逻辑）。在场景切换前，画布只能显示 clear 颜色。
  - **C2 进展（2026-11-22 06:00）——离线 SPIR-V→WGSL 通路打通**：`tools/shader/translate_wgsl.py` 从 inventory 取 (control, code)，按与 seed 相同的 `job_for` 构造 totk_xlate 批次任务，得到 `<key>.spv` + `<key>.res.json`（reflection），再经 `tools/shader/transform_spirv.py` 修正后用 naga 30.0.2 转成 `<key>.wgsl`，并写出 `manifest.json`（每个 shader 的 stage、res、sampler 绑定映射、资源表）。shader key 与运行时 `nvnProgramSetShadersExt` 处算出的 SHA-256 相同。
  - **naga 的失败是能力缺口，不是非法 SPIR-V**（用本地注入 `LOOKUP MISS` 的 naga 构建逐步定位；该构建仅在 /tmp，不入库）。`transform_spirv.py` 做以下最小改写：
    - **combined image**（主因）：Ryujinx 的 OpenGL 风格纹理会发 `OpTypeSampledImage` 全局变量并把它直接作为 `OpImageSample*` 的操作数；naga IR/WGSL 只接受 image 与 sampler 分离的绑定，报 `invalid id %N`（`LookupSampledImage`）。改写：原变量改类型为 image 变量，新增 sampler 变量，每次 `OpLoad` 展开为 `OpLoad image + OpLoad sampler + OpSampledImage`。
    - **gl_PointSize**：`gl_PerVertex` 结构成员 1（BuiltIn 1）常被无条件写入，naga 的 WGSL 后端无法命名该 builtin。删除指向该成员的 access chain 与 store，未被访问的成员会被 naga 裁掉（BOTW 全部按三角形绘制，点大小无语义）。
    - **gl_PointCoord**：三角形图元下未定义、WGSL 无对应内建。所有读取替换为 0 常量，并移除该输入变量/接口项。
    - **OpImageQueryLod**（naga 未实现）：替换为 `vec2(0,0)`（base level）。
    - **OpIsNan**：naga 的 WGSL 后端不支持 IsNan/IsInf relational，改写为 `x != x`（`OpFUnordNotEqual`），NaN 语义等价。
    - **绑定归一**：WebGPU 只有 4 个 bind group；翻译器已把所有资源放 set 0（`binding` = NVN 绑定号），transform 仍统一为 group 0 的连续 binding，并在 manifest 记录 `old_binding → new binding` 以及每个 combined 纹理新增的 sampler binding，供回放时建 bind group。
    - 注意：SPIR-V 装饰号是 `DescriptorSet=34`、`Binding=33`（早期按相反解析曾把 set/binding 弄反）。
  - 验证：此前 40 个抽样 shader 的 WGSL 成功数为 0；加入 transform 后 `build/shader-cache` 中全部 50 个 shader 均成功产出 WGSL。`--startup --limit 120` 批次正在验证更大范围；随后按 startup → 全量 19,727 预构建，并把 shader key 查表接进运行时的 `nvnProgramSetShadersExt`。
- [ ] C3. 纹理/采样器/deswizzle/BC 解码；标题画面截图证据。

## 阶段 D — 进入游戏与收尾
- [ ] D1. New Game → 大高原；缺失服务/补丁/堆调优。
- [ ] D2. 音频/输入/存档（R8）。
- [ ] D3. 性能（≥10 fps）与稳定性 soak。

## 新插入待办

- [ ] N1. `nvnDeviceGetInteger` 的 pname 40/41/42/50/59/66–75 目前统一返回 0；图形初始化后续可能据此选择特性，按需给出合理默认值。
- [ ] N2. 补齐首帧路径上已观察到的 NVN 调用：`nvnMemoryPoolMap/MapVirtual`、`nvnBufferMap`、`nvnCommandBufferSetMemoryCallback(Data)`、`nvnCommandBufferSetShaderScratchMemory`、`nvnCommandBufferReportCounter`、`nvnTextureWriteTexels`、`nvnSamplerPoolRegisterSampler`/`nvnTexturePoolRegisterTexture`、`nvnSamplerCompare`/`nvnTextureCompare`、`nvnDeviceSetWindowOriginMode`。
- [ ] N3. 跟踪 sm 的高区字段（`+0x9c06e0…+0x9c0700`）与接口注册/清理函数族（`0x1e08074`、`0x1e08944`、`0x1e09bbc`、`0x1e0a238`、`0x1e12488`、`0x1e3dd90`），确认 `+0x9c06f0` 的正确生命周期。
- [ ] N4. 识别 `0x2c87250` 的状态机返回码（`[obj+0x10]` 状态 8/0xa/0xb/0xe）及其调用的 IPC/sf 步骤，确定为何创建流程停在失败态。
- [x] N5. `nvnMemoryPoolMap` / `nvnBufferMap` / `nvnCommandBufferUpdateUniformBuffer` 返回 0 的问题已修复（返回 pool CPU 基址 + 偏移 / 写入 uniform 目标），run27 验证索引与顶点数据恢复为真实内容。`nvnMemoryPoolMapVirtual` 采用“单块连续映射别名”模型（虚拟池存储 = 物理池存储 + poff - voff），真稀疏映射（多段）暂不支持。
- [ ] N6. Maxwell shader 二进制已可在 `nvnProgramSetShadersExt` 处按 `[nvns]` 十六进制转储（Phase C2 输入）；下一步离线用参考仓库 `vendor/ryujinx/src/Ryujinx.Graphics.Shader`（C#）或等价工具预编译为 WGSL/SPIR-V，建立 shader 键 → 管线缓存。
- [ ] N7. audren 节奏：`RequestUpdate`（cmd 4）每次调用都 signal 系统事件，实际约 1350/s；480 samples @48 kHz 应为约 100/s。按音频周期节流信号，避免音频线程空转影响帧率测量。
- [ ] N8. 标题场景切换：定位状态 9（`0x1e3a3dc`）里决定“BootUp 结束→创建 Title 场景”的任务/回调；确认 BootUp 场景任务是否在更新、请求由谁发出。这是 A17 的主线。
- [ ] N9. 验证 `nvnDeviceGetTimestampInNanoseconds` 单调化后是否改变启动定时逻辑（绘制数、布局名、Title.sblarc 解压是否出现）；若无变化，继续找启动计时器用的时钟源（`svcGetSystemTick`/`os::Tick`/`nvnDeviceGetTimestampInNanoseconds`）。
- **A17 进展（2026-11-22 02:40）——完成链其实是“突发后停摆”，issuer 不在完成路径上**：
  - `[rw]` 记录的 17 次状态 2 全部集中在日志行 25760–29350（约 38–40 s，帧刚开始时），之后 180 s 内**零新增**；顺序是 idx 46,45,…,32 的**递减连续段**（LIFO 栈弹出），另有 idx 1、2。
  - 更正静态路径：`0x2bf8560` 的 `[d]==1` 分支（状态 2 写入 0x2bf867c）在 `bl 0x2bf8a50` 之后直接 `ret`（0x2bf8684→0x2bf8580），**不会**尾调用 `0x2bf8be0`；issuer 0x2bf8be0 仅在 `[d]!=1`（w1=1/2）或 `[rec+8]==0x3d1e050` 哨兵路径被尾调用。因此挂在 0x2bf8be0/内部标签的 `[is]` 探针整轮 0 命中是**路径未走**，不是探针丢失（wasm 内已确认包含 6 条 `[is]` 字符串；`[ld] adv` 实为 a==0x2bf8a50，lr=0x2bf85b4）。
  - 因此“17 条后停发”发生在**异步作业队列/文件加载侧**，而不是 loader 的 TLS bank 分类：注册时 256 条记录全部写 1（pending）并逐条 submit（0x2c4d5c0→JobQueue::addJob 0x2c4c930），只有 17 个作业真正跑完并回调完成函数。
  - `JobQueue::addJob` 内部 0x2c4c974 也读同一个 TLS 槽（`[[0x3cbf648]+0x88]`）与队列 owner `[jobq+0x28]` 比较，`[jobq+0x40]>6` 或状态位不在 0x43 时 owner 不匹配会直接返回（0x2c4ca30→0x2c4cbf8）而不入队——这是 TLS HLE 缺陷可能在**入队侧**丢作业的路径。
  - 已实施修复（待验证）：`nx_tls_slot` 改为 16384 项开放寻址表（键=tpidrro_el0，`base==0` 时用 `0x8000000000000000|host_tid`），并加 `[tls] get/set/FULL` 追踪（get 命中条件：空指针或 lr∈0x2bf8xxx/0x2c4c9xx）。运行 zz_tg 后应看到：`[tls] get` 的 v 非 0；48 条记录全部到 2；app 状态 4 推进/presents 出现非黑清屏。
  - **验证结果（TLS 修复有效）**：同一 220 s zz_tg 轮次中，静态记录状态 2 的完成数从 17 增至 **53/56**（注册集合本身只有 idx 0..55 写 1；idx 48..55 也属本批）。缺失的三条恰为 **idx 0、39、47**（0 属 list B、39/47 属 list A），因此 `[tp]` 仍显示 `s2=0x1/0x2/0x2/0x2`、list A 前四项已全 2，标题体 10 ms 轮询仍未通过。完成顺序为 1..38、40..46、48..55，即按索引升序推进、跳过了 39/47（0 最早被跳过），随后整批结束。下一探针：把 `[ld]` 改为打印前 400 次回调的 `idx`（由 `[ld+0x170]` 是否落在静态记录数组判定）、`d[0]`、`d[4]`，确认 0/39/47 是否到达完成回调、走的是哪条返回分支（`[d]!=1` 的 w1=1/2 路径、哨兵路径，或从未回调）。

- **A17 进展（2026-11-22 02:55）——[ld] 逐记录结果：只有 idx 0 与 47 从未回调**：
  - `[ld]` 按静态记录索引统计到 108 行（每个 idx 各一条 run + 一条 adv），覆盖 1..46、48..55；**idx 0 与 idx 47 完全没有出现**（连 `[d]!=1` 的回调都没有），说明它们的作业从未走到完成函数 0x2bf8560，而不是走了别的返回分支。
  - `[rw]` 显示 56 条记录都在 tid=35 上按 0..55 顺序写了状态 1（cnt=1..56），即**注册全部发生**；`[tp]` 最终 `s2=0x1/0x2/0x2/0x2`，`o2=0x3cef048`（idx 0）→ 只有 rec0 停在 1；A 列表前四项已 2/2/2/2，而 idx 47 正是 A 的另一端（rec 47），两道门各被一条卡住。
  - 因此排除“TLS HLE 丢作业”作为剩余原因：+39 已被修好，仅 0/47 边界记录缺失，且二者分别是 B 列表首元素与 A 列表末元素 → 指向**发起/提交侧的列表边界 off-by-one**或这两条作业在 addJob 状态门上被丢。
  - 已验证注册链：`0x2bffc20` 选空闲静态槽（`[rec+0x40]==0`、phase∈0x43 且 `[rec+0x10]==0`、CAS `[rec+8]`），写 `[handle]=rec`、`[rec]=1`，随后构造 job `{job+0=rec+0x18, job+0x08=&desc, job+0x18=0x3c0d168}` 并调用 `0x2c4d5c0`（submit）→ `0x2c4d690` `bl 0x2c4c930`（addJob）。
  - `addJob` 状态门：`[queue+0x40]` 必须 ∈{0,1,6}（state 5 还需 TLS 匹配），否则 `0x2c4ca30→0x2c4cbf8` 返回 0 丢弃；另 `[job+0x10]==0 && [job+0x18]==0` 或 `[queue+0x48]/[queue+0x50]!=0` 也丢弃。
  - **本轮探针（已构建并运行）**：`[sq]` 在注册提交点 `0x2bffe40` 打印 idx/rec/job/x9；`[sq] skip` 打在早退分支 `0x2bffd14`；`[aj] in/ok/drop` 在 `0x2c4c930/0x2c4cbac/0x2c4cbf8`，用 `job[0]−0x18` 落在静态记录数组（步长 0x2f0）精确过滤并还原 idx，同时打印队列状态 `[q+0x40]`、`q+0x28/0x48/0x50`、`job+0x08/0x10/0x18`、`rec+0x40` 和 tid。以此判定 0/47 是“未提交/提交早退/入队被丢/入队成功但未执行”。
  - **首轮 [sq]/[aj] 结果（2026-11-22 02:52）**：56 条记录**全部**经过 `0x2bffe40` 提交（`[sq] sub idx=0..55`，tid=35，无一条走 skip 早退），job 字段为 `rec+0x18`，请求对象 x8 索引 0..17 连续、18+ 在另一数组。`[aj]` 0 命中说明**我的 addJob 过滤条件错了**：submit 0x2c4d688 实际以 `x0=[job+0]=rec+0x18`（静态记录内嵌的 job 对象）、`x1=[job+8]=sp+0x20`（descriptor，vtable 0x3c0d168）调用 addJob；因此 addJob 的门限读的是 **`[rec+0x58]` 阶段**（须 ∈{0,1,6}）与 **`[rec+0x40]` owner**，而不是独立队列状态。已把 `[aj]` 改为用 x0 判定 idx、x1 打 descriptor 字段；`[sq]` 增打提交时的 `rec+0x58/rec+0x40/rec+0x60/rec+0x68`。下一轮即可看到 0/47 是否被 addJob 丢弃、丢弃时的阶段值。

- **A17 进展（2026-11-22 02:58）——addJob 全数接受，问题在作业执行/完成下游**：
  - 修正 `[aj]` 字段偏移（phase=`rec+0x58`=jo+0x40，owner=`rec+0x40`=jo+0x28）后重跑：`[aj] in` 56 条、`[aj] ok` 56 条、`[aj] drop` 0 条 → **idx 0 与 47 均通过 addJob 的 owner/phase 门，返回 1（已入队并已进入 runner）**；入队前 phase=0、owner=0，返回时 phase=2。
  - 56 条 descriptor 内容除每记录请求对象外一致（d30/d38/d10/d18 相同），差异只在请求对象（`[sq]` 的 x8）。
  - 因此失步点位于 `addJob` 之后的 runner/worker/异步加载完成链，而非提交或入队门。0=B 列表首元素、47=A 列表末元素，仍指向列表边界。
  - 已加 `[jb]` 探针：在 runner `0x2c4cda0` 入口及其 8 个虚调用点（0x2c4cdcc、0x2c4cdec、0x2c4cdfc、0x2c4ce18、0x2c4ce28、0x2c4ce3c、0x2c4ce90、0x2c4cea4）打印 `idx/pc/tgt/tid`（按 rec+0x18 还原 idx，仅 0..55，上限 700 行）。用于比较 0/47 与邻接记录（1/46）实际执行的虚方法目标是否相同、runner 是否被调用过。

- **A17 进展（2026-11-22 03:04）——作业执行器不是完成路径；loader kick 恰好漏掉 0/47**：
  - `[jb]` 探针覆盖 runner `0x2c4cda0` 入口 + 8 个虚调用点，整轮 **0 命中**。回读反汇编解释了原因：addJob 在 0x2c4cb04 读 `desc[9]`，若为 0 走 0x2c4cbb4 的“仅入队”路径（插入优先级链表、置 `job+0x40=2`、notify）并在 0x2c4cd7c 直接返回 1，**不调用 runner**。实测全部 56 条 `desc[9]==0`，因此 JobQueue runner 与资源完成无关；异步加载由 loader 管理器独立驱动。
  - `[lk]` 探针打在 loader kick 函数 `0x2bfa000` 的 `[slot+0x190]→[loader+0x170]` 赋值处：整轮 54 条，idx 覆盖 1..46、48..55，**idx 0 与 47 一次也没有**。这确认缺失发生在“把请求交给 loader”这一步之前（请求从未被 kick），而非 IO 完成回调丢失。
  - loader 侧结构：`0x2bfa000(slot, request)` 从 `[request+0x170]` 取出 slot，slot+0x188 是 loader 工厂（虚调用返回 loader 对象），slot+0x190 是目标 rec；kick 后写 `loader+0x170=rec` 并清 `request+0x170`。pump 由 `0x2bfc...` 的链表迭代驱动（list 头 `mgr+0xa0`，链接偏移 `mgr+0xb4`），对每个 request 检查 `request+0x74`/`+0x78` 标志与 `+0x170` 后调用 kick。
  - 下一探针：`[pl]` 在 pump 迭代头 `0x2bfcf50` 打印 request 指针、`+0x74/+0x78` 标志、slot 与由 slot→rec 还原的 idx；`[dt]` 在 addJob 调用 job vtable+0x28（0x2c4cb00）前打印 idx、虚目标、job vtable 与 desc。用于回答：(a) 0/47 的请求对象是否进入 pump 链表；(b) 它们的标志位是否与其余 54 条不同；(c) 三条路径的 doIt 虚目标是否一致。

- **A17 进展（2026-11-22 03:08）——pump 链表只含 54 个 loader；doIt 虚目标一致**：
  - `[pl]`（loader 管理器的链表迭代头 `0x2bfcf50`）整轮只看到 54 个 loader 对象（req=loader），其 `+0x170` 精确还原为 rec：覆盖 1..46、48..55，**缺 0/47**，且与 `[lk]`/`[ld]` 完全一致。说明 0/47 的 loader 对象从未被创建/挂接，而不是被迭代器跳过。
  - `[dt]`：56 条 addJob 都以相同参数调用 job 虚方法 `vt(0x3c0cf58)+0x28 = 0x2c4be60`（`arg=0x69ffe10`、`vt` 一致），`0x2c4be60` 是 `br [vt+0x68]` 的二跳分发。下一轮 `[dt]` 增打二跳目标 `eff`；`[k0]` 在真正的 loader kick 函数 `0x2bfa150` 入口打印 `idx/arg/x1/lr/tid`，用 LR 反查间接调用点。
  - 结论链：注册 56 → addJob 56 → doIt 56（一致）→ 仅 54 个 loader 被 kick → 仅 54 个完成。丢失发生在 doIt 内部“创建/挂接 loader 对象”与 kick 之间；0/47 是 48 条资源批次的物理首尾。

- **A17 进展（2026-11-22 03:10）——0/47 确实进入 loader kick，但工厂返回空**：
  - `[k0]` 打在 kick 函数 `0x2bfa150` 入口：整轮 56 条，idx 0..55 各一次，**包含 0 与 47**；`arg` 是内嵌 job（rec+0x18），`x1=0`，`lr=0x2c4be98`。
  - `lr` 定位调用点：`0x2c4be60`（job vtable+0x28 目标）是二跳分发 `br [vt+0x68]`；`[dt]` 显示 `eff=0x2bfa790`，`0x2bfa790` 调用 `0x2c4be70` thunk：`x0=[job+0x10]`、`x1=[job+0x18]`、`x8=[[job+0x10]]`、`blr x8` → 目标正是 `0x2bfa150`。
  - kick 内部在 `0x2bfa250` 调用工厂 `[job+0x188]` 的 vtable[0]，`x1=sp`（由 job+0xc0/d0/128/1d4/178/198 等字段拼出的请求描述）；返回 loader 存 x0，`cbz` 后若不空才写 `loader+0x170=rec`（即 `[lk]`）。0/47 没有 `[lk]`，故工厂返回 0 走了 `0x2bfa30c` 清理路径。
  - 已加 `[kf]`（0x2bfa254）打印 `idx/res/f/fvt/job+0xc0/d0/128/1d4/178/198/job+0x10`，用于比较 0/47 与其余记录的请求描述差异（预期差异在 job+0x1d4 的 source id 长度、job+0x178 的源指针或 job+0x198 的 owner 指针）。

- **A17 进展（2026-11-22 03:35）——根因找到：8 字节 LDXR + 4 字节 STXR 的自旋 CAS，被 `nx_excl_store` 的“宽度必须相同”检查判为永远失败**：
  - 修正上一轮误判：`[kf]` 探针位于工厂调用 `0x2bfa250` **之后**，0/47 没有 `[kf]` 不是“工厂返回 0 走清理路径”，而是**调用根本没有返回**。同样，`[lk]` 缺失是调用未返回的下游结果，不是 loader 未挂接。
  - 新探针：`nx_dump_threads` 增打 `tid/wait/cond/mutex/tag/wms`；`svc_wait_key` 记录每线程当前阻塞点；长等待 2 s 时打印 `[wk] stalled` 与 `[stk]` 帧链（fp 链）。220 s 轮次结果：0/47 两条线程 **`wait=0`**，不是条件变量死锁，而是在 main 模块内**纯 CPU 自旋**，pc 稳定在 `0x2ef8d28`/`0x2ef8d30`（另有采样落在其调用者 `0x229b338`，lr=0x2ef8cb0）。
  - 反汇编 `main.img` 0x2ef8d28 证实：`ldxr x9,[x8]; add w10,w9,#1; stxr w11,w10,[x8]; cbnz w11,-8`——**8 字节独占读 + 4 字节独占写**（32 位 atomic fetch_add 的编译器惯用法，只用低 32 位）。`nx_excl_store` 原实现 `if (c->excl_addr != a || c->excl_size != size) return 1;` 因宽度不等**无条件返回失败**，循环永不退出；54 条成功记录只是没走到这个 refcount 自增点。
  - 全量扫描 lifted 代码：main 模块共 **18 处** 8→4 的独占读写配对（sdk/subsdk0 为 0），均在 `fetch_add` 类循环中。
  - 已实施修复：`runtime/include/nx_ops.h` `nx_excl_store` 只比较地址，按**存储实际宽度**比较低字节后做 CAS（与 A57 的地址粒度独占监视器一致）。注：`nx_ops.h` 变更会使全部 part 失效，需全量重编译（约 10+ 分钟）。
  - 待验证：重建后 `[kf]`/`[lk]` 应达 56，`[tp]` 的 `s2[0]` 与 list A 的 rec47 应变 2，BootUp→Title 切换应继续推进。

- **A17 验证（2026-11-22 03:52）——独占监视器修复生效：56/56 记录全部完成，BootUp 门已通过**：
  - 220 s 轮次（`tests/browser/zz_tg.spec.mjs`，`/tmp/pwtg.log`）：`[kf]`=56、`[lk]`=56；idx 47 在 `0x2bf867c` 写状态 2（tid=32，cnt=48），idx 0 在 `0x2bf867c` 写状态 2（tid=34，cnt=56）。8 字节 LDXR + 4 字节 STXR 的 fetch_add 自旋已彻底解决（`[ld] run/adv` 对 0/47 都出现）。
  - `[tp]` 最后一次采样 n=900 时 `s2=0x1/0x2/0x2/0x2`，仅是采样发生在 rec0 完成**之前**（rec0 写 2 在日志 52295 行，n=900 在 50946 行）；标题体在 n≈945 退出，随后进入新阶段。
  - 此后的进展标记证明门已通过：`[ap]` 末次 `appcnt=11 seqcnt=101 gate=1 l1=1 l2=1 evt=1 nsc=1`，`[wv] n=7500`，`[as] epi n=7400 state=0x4`，`[s4] n=7200 state=0x4`，`[nvnfps] presents≈25442 draws≈7761`，`[jm] id=0x2 ev170=0x2`。应用/场景状态机已离开 BootUp 并持续运行到 150 s 采样窗口结束（`phase: running ... frames=289414 pc=0x437ec34`）。
  - 注意：画布仍是 `botw-worker.js` 的占位 WGSL 网格；`[nvnfps] clear=0,0,0,0` 说明真正游戏画面仍待 C1（命令缓冲录制）+C2（着色器翻译），截图暂不作为标题画面证据。

- **新问题与修复（2026-11-22 03:50）——跳转表中间目标 `0x291bd80` 不可分发导致 ABORT**：
  - 记录全部完成后，guest 继续执行到 `0x291bd70` 的 `ldrsw x14,[x10,x14,lsl#2]; ldr w13,[x15,#0x10]; add x14,x14,x10; br x14`（表基址 raw 0x2616950，运行时 0x3616950），表项 `{0x291bd74,0x291bd7c,0x291bd80,0x291be34}`。lifted switch 含 bd74/bd7c/be34 却漏了 bd80，default 走 `nx_dispatch` → `guest memory fault: unlifted target addr=0x291bd80` → abort。
  - 根因在 `tools/lifter/nso.py::jump_table_targets`：旧实现只在 `br` 前回放 **16 条**指令，且遇到任意非常量基址的 `ldr` 就把 `table` 清空。该函数里 adrp/add 表基址在 br 前 49 条指令，且 `ldr w13,[x15,#0x10]` 紧跟 `ldrsw`，两处都会让表基址丢失（bd74/bd7c/be34 只是普通分支边界，所以碰巧有 case）。
  - 修复：改为**全镜像流式寄存器溯源**——`const` 记录已知常量地址，`derived` 记录“当前持有跳转表基址”的寄存器；`adrp/add imm/mov` 传播，`ldrsw/ldr [base,idx,lsl#2]`（base 为常量）登记表基址，`add d,s,r` 保留 derived，`bl/blr` 清 caller-saved x0..x18，函数起点清空，其余写目标寄存器的指令失效该项；`br` 命中 `derived` 就枚举表项（同一函数内、4 对齐、非函数起点）。
  - 结果：main 的跳转表目标由 **12991 → 18769**（+5778 个此前漏掉的中间 case）；`0x191bd80` 已被收录。单函数验证 `--function 0x191bc70` 生成 `case 0x291bd80ull: goto L_191bd80;` 且 `L_191bd7c` 自然落入 `L_191bd80`，语义正确。
  - 已用**手工补丁**（`build/lift/main/part_0061.c` 加 case/label，等价于修复后的生成结果）先做最小验证：重建 + 150 s 运行无 abort（上一轮 90 s 即 abort），故上面的 BootUp 门结论成立。
  - 待办：用修复后的 lifter 全量 relift 三个模块并重建，确认不再依赖手工补丁、且新增 case 不会引入回归；随后恢复必要探针。

- **lifter 第二处跳转表缺陷（2026-11-22 05:00）——`ldrsw` 目标寄存器与表基址寄存器相同时，先 `kill` 后读导致表基址丢失**：
  - 全量 relift 后 sdk 出现新的 `unlifted target 0x439de4c` 回归：该处 `ldrsw x8,[x8,x9,lsl#2]`（表基址与目的寄存器同为 x8）。旧代码先执行 `kill(dest)` 再解析 `base`，于是解析时 `base==dest` 已被清空，表基址永远取不到；main 的 `0x291bd80` 场景里 base 与 dest 恰好不同，所以只有 sdk 暴露。
  - 修复：在 `nso.py` 中**先 `resolve(base)` 再 `kill(dest)`**。全量 relift 结果：main 跳转表目标 **18769 → 18976**，sdk **5548 → 5574**，subsdk0 3157；sdk 0x439de4c 已可分发。
  - 最终验证（无需任何手工补丁）：relift 三模块 → 全量重建 `botw_main.wasm`（622 MB）→ Playwright zz_tg 150 s：**1 passed (2.6m)**，宾客时间推进到 152 s 仍持续运行，无 "unlifted target"/ABORT/guest fault；`[k0]`=56、`[ld]`=182，presents 继续增长。lifter 的跳转表恢复到此稳定。

- **探针持久化（2026-11-22 05:10）——`tools/lifter/probes.json`**：
  - 每次 relift 会重写 `build/lift/*`，手写的 `fprintf` 调试语句随之丢失。新增 `probes.json`：按模块列出 `{va, fmt, args, limit, if}`，`lift_nso.py::load_probes` 把运行时 VA 换算为镜像偏移，`emit.py::emit_probes` 在对应指令前注入带静态计数的 `fprintf`（上限默认 200，可按条件门控）。
  - 好处：诊断点成为可版本化、可累积的“日志规格”，relift/重建后自动恢复；输出有界，不会淹没浏览器控制台。当前保留 `[k0]`（loader kick）与 `[ld]`（完成回调）两条，供后续路径观测。

- **C2 着色器离线翻译（2026-11-22 07:10）——启动集 9975/9997（99.78%），余 44 条分两类且均不阻塞**：
  - 本轮新增 `sanitize_float_constants()`：SPIR-V `OpConstant` 的 f16/f32 字面量若指数域全 1，则 NaN→0、±Inf→±FLT_MAX（`0x7BFF`/`0x7F7FFFFF`）。naga 的 WGSL 后端无法拼写 NaN/Inf 字面量，此前 7 条 compute 因此失败；重跑后全部通过。
  - 余 42 条为 totk_xlate 自身崩溃（`IndexOutOfRangeException`），属上游翻译器边界；余 2 条（`47bc4f0d…`、`d399a871…`）使用 `OpImageTexelPointer` + `OpAtomicIAdd` 对 storage image texel 做原子操作，naga 的 SPIR-V 前端（30.0.2）无此指令分支、且 `map_storage_class` 不认 Image(11)，属已知不支持形态。
  - 处理策略：manifest 命中即建管线；未命中的 variant 按 PLAN.md §3 规则记录并跳过该 draw。上述 44 条在启动路径上未出现于已录制的 shader-key 集合之前，因此不阻塞下一里程碑。
  - 统计：manifest `shaders`=9975；`failed.json`=44（42 translator / 2 image-atomic）。

- **C2 键公式与浏览器侧校验（2026-11-22 07:55）**：
  - 用 inventory 的原始 control/code 字节重算 `sha256(control[:key_len] || code[:code_len])`（`key_len = size@+0x20 ∈ [0x7cc,0x880) ? size : 0x880`，`code_len = u32@+0x704`），与 inventory 的键逐一比对：**19727/19727 完全一致，0 个 slice 越界**。运行时 `nvn_record_shader_key` 与离线缓存使用同一公式，键命中不依赖猜测量。
  - 新增 `tests/browser/wgsl-check.html` + `zz_wgsl*.spec.mjs`：用 Chrome 自身的 WGSL 前端（Tint）编译缓存样本。naga 自带校验通过 ≠ WebGPU 接受；Tint 额外拒绝两类输出：
    1. **非一致控制流中的隐式导数采样**（`textureSample`/`textureSampleCompare`/`textureSampleBias`）——BOTW 阴影采样普遍触发；`textureSampleLevel` 允许非一致控制流，`textureSampleCompareLevel` **没有 level 参数**（恒为 level 0，只改名不加参）。
    2. **常量折叠溢出**：`log2(0f)`（→ -inf）、FLT_MAX 的最短十进制 `3.4028235e38f`（Tint 判定超出 f32 上限）。
  - 新增 `tools/shader/fix_wgsl.py`：仅对浏览器报告失败的键做最小修复——采样调用按纹理是否 `_array` 决定插入位置（数组纹理的 index 在 level 之前），`log2(0)`/`log(0)`/`inverseSqrt(0)` 与超上限字面量换成邻近有限值；修复记录写入 manifest 的 `tint_fixes`。幂等，可重复执行。
  - 同时把 SPIR-V 的 ±Inf 夹到 `0x7F7FFFFE`（比 FLT_MAX 低 1 ulp），使 naga 生成的十进制短形式可被 Tint 接受。
  - 样本回归：spread 40/40、complex（绑定最多的 20 个）20/20、stage 18/18 全部通过；正在跑 9975 全量 Tint 扫描，失败清单将喂给 `fix_wgsl.py` 再扫一轮，直到全绿或仅剩不可修类别。
  - **全量 Tint 扫描结果**：首轮 9975 中 8479 通过、1496 失败（1425 非一致采样、66 `log2` 常量溢出、2 vs 里 `storage read_write`、2 超限字面量、1 解析递归深度）；`fix_wgsl.py` 批量修复后二轮 **9974/9975 通过（99.99%）**，仅剩 `d455e2c9…`（ps，单行 7.9k 字符的嵌套 `fma/select`，Tint 解析递归深度上限）——登记为已知跳过。加上 42 条 translator 崩溃与 2 条 image-atomic，启动集 9997 条中 9974 条可直接在 WebGPU 建管线（99.77%）。
  - 修复工具对非一致采样按“纹理是否数组”决定 level 参数位置，且 `textureSampleCompareLevel` 只改名不加参；`vs` 的 `var<storage, read_write>` 降为 `read`（这些着色器只读）；记录写入 manifest `tint_fixes`。

- **C1/C2 合流（2026-11-22 12:30）——NVN draw 环形缓冲 → WebGPU 重放端到端跑通**：
  - 运行时侧：`NvnCbState` 现在记录每类状态（va/vs/vb/ub/tex/viewport/scissor/depth-range/render-target）；每次 `nvnCommandBufferDraw*` 生成 1784 B 的 `NvnDrawPacket` 写入 2048 槽环形缓冲（seq 发布）。新增导出 `nx_nvn_draw_count/draw_slots/draw_addr/draw_size` 与 `nx_nvn_g2p(lo,hi)`（guest→arena 偏移，含 PAC 折叠与 `NX_ALIAS_BASE` 重定向，避免 JS 端 BigInt）。
  - worker 侧：`botw-worker.js::scanDraws()` 每 200 ms 解码环形缓冲并统计（total/withProg/withVb/withUb/withTex/withColor/withDepth）；`runtime/web/nvn-replay.js` 按包重建顶点布局（NVN_FORMAT→WebGPU vertex format，stream/stride/divisor 来自 `BindVertexStreamState`），用 manifest 的 reflection 计划 bind group（uniform→guest 缓冲，texture→1×1 占位，sampler→共享 linear），预算内建 pipeline（每 tick ≤8 个新布局，超出的包延后重排），索引 u8 在 CPU 侧扩宽为 u16。
  - 实测（300 s，`tests/browser/zz_sk.spec.mjs`，draw-capture 构建）：shader key 1546（hit 1479 / miss 67），编译失败 0，pipeline 461 / 失败 0，program 1057；draw 包 5386（indexed 5386，withProg/withVb/withUb/withColor 各 5107，withTex 0，withDepth 0）；重放 **frames=4662 / draws=4662**，跳过 445（全部 `noProgram`：该 program 的 variant 尚未编译成 pipeline），无 pipeline/bindGroup/frame 错误。末帧 `prog=0x9892a128, count=6, indexed, 1 vertex buffer, 4 uniform binds`。
  - 首帧日志 `nvn-replay: first frame 1 draws, 1 layouts, clear 0.00,0.00,0.00,0.00`；整轮仅 1 个布局（同一 UI 四边形程序），说明启动/加载阶段每帧就是 1 个 6 索引四边形。截图 `/tmp/nvn-replay.png` 与 clear 色一致为黑——此阶段 `withTex=0`（没有任何纹理绑定），几何确实执行但输出为黑，纹理/deswizzle/BC 解码仍属 C3。
  - 另确认：guest 在本阶段**从不调用** `SetViewport/SetScissor/SetDepthRange`（所有包 `vp/sc/dr` 全 0），重放使用全画布 viewport；一旦后续阶段开始调用，setter 捕获已就绪。
  - 启动耗时：完整 draw-capture 构建进入帧循环约需 150–164 s（244 s 时 frames=157860，300 s 时 211980）；同组会话用 150 s 窗口观察到的 `frames=0` 属窗口过短，不是 arb 改动回归。

- **C3 纹理捕获与 WebGPU 上传（2026-11-22 14:30）——捕获链路完成，等待首个成功直传验证**：
  - 运行时捕获：`nvnTextureBuilderSetDefaults/SetFlags/SetStride/SetSwizzle/SetPackagedTextureLayout`、Format/Target/Samples 拆分、`nvnTextureInitialize` 复制 builder、`nvnTexturePoolRegisterTexture/RegisterImage`（注册时快照描述符 + 16 B view）、`nvnDeviceGetTextureHandle`（`id | sampler<<20`）、`nvnDeviceGetSeparateSamplerHandle`（`id<<20`）、采样器 builder/池（min/mag/wrap/compare/lod/aniso）。新增导出：`nx_nvn_tex_desc`/`tex_scratch`/`tex_snap`、`nx_nvn_smp_desc`/`smp_scratch`、纹理/采样器统计、注册历史环与 Initialize 历史环。
  - 关键结论（BOTW 对象语义）：NVNtexture/NVNtextureBuilder 以 **0x38 步长**打包并会被游戏按值拷贝，NVN 池 id 会被复用；因此**不能**把宿主状态写进 guest 对象（曾按 0x88 布局写坏相邻对象），也不能在重放时按 id 懒解析。最终采用：宿主对象表 + **注册时描述符快照** + **绑定点快照序列号**（`texsnap[6][16]` 追加在 draw 包尾部，旧偏移不变）。
  - 纹理管线：`runtime/web/nvn-texture.js` 实现 Tegra block-linear（GOB/tileH/tileD、level 累加、linear、层/深度）deswizzle，BC1/2/3/4/5/6H/7 压缩直传（请求 `texture-compression-bc`），其余格式软件转换后上传；`nvn-replay.js` 按序列号取描述符、按描述符身份缓存 GPUTexture（不能按 `id|sampler<<20` 句柄缓存，否则同一纹理按采样器复制上千份）、纹理槽位按“该 stage 内纹理绑定序号”匹配、采样器按句柄高位 sampler id 取池参数建 GPUSampler（含 comparison）。
  - 诊断：`Initialize` 历史环显示启动期仅少量纹理在 Initialize 时缺尺寸；其中 **id 512/513（fmt 0x3d、专用池 offset 0x7300000）是窗口交换链**，builder 只带 format/storage 而无宽高（引擎通过另一个未传入的 builder 设置尺寸）。已加回退：`fmt && target<=1 && 宽高为 0 → 1280x720`（guest 窗口尺寸）。
  - 待验证：300 s 运行中 `replay.textures > 0`、首个成功纹理日志、以及交换链尺寸回退后是否出现非黑帧；若仍为黑，说明本阶段主 draw 采样的是渲染目标（需 C5 离屏渲染目标重放）。

- **C3 直传验证 + C5 渲染目标重放（2026-11-22 14:50）**：
  - C3 验收：300 s 运行出现 `nvn-replay: first texture 1280x720 rgba8unorm`，`textures=1, textureSkips=0, textureCache=1`（缓存按描述符身份，而非 `id|sampler<<20` 句柄——后者会把同一纹理按采样器复制上千份）。id 512/513（fmt 0x3d、窗口交换链池）经 1280x720 尺寸回退后描述符有效。
  - C5 渲染目标：`SetRenderTargets` 为每个颜色/深度附件做描述符快照（`rtsnap[8]`/`depthsnap` 追加在 draw 包尾部）；重放侧新增**以 guest storage 为键的 GPUTexture 表**——渲染目标与之后被采样的同一存储是同一张纹理；按目标分组开 pass，pipeline 按目标格式缓存变体；帧末用全屏三角形 blit 最后一个目标到 canvas。实测 `rtCreated=2, rtFail=0, blits=13927/13927`，无 pipeline/frame 错误。
  - 纹理内容来源：捕获 `nvnTextureWriteTexels(Strided)` 与 `nvnCommandBufferCopyBufferToTexture` 到环形记录，重放时用 `writeTexture` 直接写入（源行是线性的）；RGB10A2 改为**原生 `rgb10a2unorm`**（可渲染、可直写，无需软件转换）。实测 `texWrites=37, applied=4`，首个写入 32x32 rgba8unorm。
  - 仍为黑屏的**已证实原因不是渲染缺失**：guest 每个 present 都 `ClearColor(0,0,0)`（`[nvnfps] presents=43408 draws=17141 clears=50275`），即该阶段硬件上也是黑帧。当前处于启动/加载段（每帧约 1 个全屏 quad），需要 guest 继续推进（资源加载/输入）才会出现标题画面。
  - 新增诊断：每 120 帧回读最后一个渲染目标统计非黑像素比例（`nvn-replay: target ... non-black %`），把“是否画出东西”与截图时刻解耦；纹理按 guest 存储指纹检测变化并重传（`texRefreshed`）。
  - 下一步：600 s 会话观察 guest 是否离开加载段（新 program/更多 draws）；按需补 depth attachment、每目标 clear 捕获、`CopyTextureToTexture`、MSAA 解析；随后进入标题画面/大地图的可见帧。

- **冻结确认与瓦片后台门（2026-11-22 15:45）**：
  - 30 分钟 soak（1800 s guest，`?limit=1800000`）证明**不是慢，是冻结**：`[fl]` 的 flow 机状态在整轮 1/s 采样中逐字节不变（`st200=9, g=0xb7f73a70, g38=2, g3c=7, g54=1, flags=111111111000000111000111000101000101000100001000`），presents 74629 / draws 33008 / clears 97843（全黑 clear），shader key 917→1023 后不再增长。
  - 新增 `[tb]` 探针（挂在已存在的 `0x1e3a2f0` flow 入口，无需 relift）：`[tb] obj=0x97821dd8 ver=0 tile=0`。即 `[0x3cc4a40]` 上的系统对象存在，但其 **+0xd0 = 0 < 0x200**；`0x1df4eb0`（瓦片后台处理器构造器，唯一调用点 `0x1e41664` 也在 flow 机内）在 `0x1df6798 cmp w8,#0x200; b.lo` 直接跳过，`[0x3cc4b28]` 永远为 0 —— 这正是计划里“舞台装载 applet 停在状态 4（等待瓦片后台处理结束）”那道门的来源。
  - 静态：`0x1df6790 ldr w8,[x8,#0xd0]` 读的对象字段由 `0x282fc2c str w20,[x8,#0xd0]` 写入，而 w20 在 `0x282fae0` 又是从同一字段读出的（自拷贝）；`0x282d3a0`（系统对象构造器，唯一调用点 `0x1e3ab08`，同样在 flow 机状态 2→3 路径）里其余 +0xd0 写入都是别的子对象。故该字段的“有意义值”应由另一处初始化写入，当前始终为 0。
  - 已加运行时动态写监视 `[dw]`（对象基址由 `[tb]` 首次观测时设置，监视 `+0xc0..+0xff` 共 200 次写），下一轮判定该字段是否在运行期被写过、由哪个 pc 写。

- **瓦片后台门实验（2026-11-22 16:00）——门是真的，但不是唯一条件**：
  - 运行时动态写监视 `[dw]` 确认 `0x1e4239c`（flow 机内）确实把 `[0x3cc4a40]+0xd0` 写 0；`[tb]` 显示对象 `+0xb0` 是有效指针（非空名），所以零化路径不是“名字为空”那么简单，`+0xd0` 的“有意义值”仍无来源。
  - 实验：在 `0x1df4eb0`（瓦片后台构造器）入口把 `+0xd0` 从 0 提到 0x400（`[hack] tb gate 0 -> 0x400`）。结果 **构造器被进入且对象创建成功**（`[tb] tile=0xb3ef8618`），证明该门就是构造器的直接原因；`[tb]` 同时打印 `s420`（舞台装载状态）在整轮保持 **4**，`b0=0x97821e94 b8=0x10`、`s42c=1`、`s42d=0`、`s8c9=0`。
  - 静态：状态 4 路径 `0x1e0a13c cbz → 0x1e0af60` 只是“跳过设置”；tile 非空后执行 `0x1e0a148..0x1e0a1a8`（通过 `[scene+0x2a8]` 的 vtable +0x40/+0x18/+0x48 取值，再调 `0x2261620(scene+0x188/0x2a0, ...)`），随后仍 `b 0x1e0af60`（**不**自增状态）。自增路径（0x1e0af54）在状态 4 只有 tile 非空后由**完成回调**驱动，因此还需找到“瓦片后台完成”的写入点。
  - 下一步探针：监视 `scene+0x180..0x2c0`（尤其 +0x188/+0x2a0）与 `[0x3c9f420]` 的写，确认 `0x2261620` 之后是谁应写入完成状态；若无人写，继续沿 `[scene+0x2a8]` 对象的 vtable 槽回溯其归属。

- **舞台状态 4 旁路实验（2026-11-22 16:10）**：
  - `[sw]` 写监视证明：`[0x3c9f420]`（舞台装载状态）只在启动阶段被 `0x1e0af5c` 依次写为 1→2→3→4，之后**再没有任何写**——状态机自身从不尝试离开 4；场景侧 `scene+0x180..0x2c0` 的写也只发生在启动阶段。结论：状态 4 的离开完全依赖外部“瓦片后台完成”事件，而该事件在本实现中从未产生。
  - 实验 `[hack2]`：在装载调度入口 `0x1e07b90` 检测到状态 4 连续 3000 次后强制写 5（`[hack2] force state 4->5 tile=0xb3ef8618`）。结果：**状态推进到 5**（`[tb] s420=5` 持续到本轮结束），无 abort/fault；状态 5 分支（`0x1e0877c`：`[0x3d20f28]`、`0x2c99670`、`0x2bfc290/0x2bfcc10`、互斥量）每帧执行但 90 s 内未自行推进。
  - 意义：确认“卡在状态 4”是纯等待外部完成信号，不是我们的渲染/调度缺失；状态 5 是下一个（资源装载）阶段，需要更长观察或继续定位其完成条件。两个实验补丁（`[hack]` 提升 `[0x3cc4a40]+0xd0`、`[hack2]` 强制 4→5）均为 TEMP DEBUG，提交前必须移除。

- **状态 5 的首个循环（2026-11-22 16:20）**：
  - `[s5]` 探针（在 `0x2bfd810` 调用入口，40 次）全部相同：`x0=0xb39dd330 x1=0xb39dd360 x2=0 x3=0xf`，即状态 5 每帧用**空队列**做一次资源查找（返回 0 → `0x1e088ec` 空路径）。空路径先检查 `[0x3c9f424]==1`（实测 0，不成立），随后走 `0x1e089f8`；该处的“自增”写的是另一个对象基址（`[x24+0x420]`），**不**影响全局舞台状态 `[0x3c9f420]`（`[sw]` 在强制写 5 之后无任何写入）。
  - 结论：状态 5 在等待一个资源/列表条目被生产者填入（异步装载），与状态 4 的“瓦片后台完成”同类；需要更长时间观察（已启动 600 s 运行）或定位生产者的完成路径。

- **装载器等待链的运行时证据与实验开关（2026-11-22 16:40）**：
  - `[qw2]`（状态 5 的队列容器 `0xb39dd330` 写监视，201 次）：写入者包括 `0x2bfd768`（该函数是**链表删除/回收**：调用析构 `[vt+0xd0]`、解链、计数 -1、世代字节 +1）、`0x2617e28`（tid 7）、`0x2616e7c`、`0x1dff190` 等；**没有**观察到向队列“压入新条目”的生产者。状态 5 每帧查询得到空队列（`x2=0`），因此一直停在 5。
  - `[sh]`（SVC 热点，按启动线程统计）：`svc 0x1d lr=0x4325edc` 114279 次、`svc 0x34`（WaitForAddress/LightEvent）30003 次、`svc 0x1c` 14333、`0x1a` 4222、`0x18` 2624、`0x1b` 2054 —— 装载等待期间 guest 大量使用地址仲裁原语；这些站点值得作为下一轮“谁该唤醒谁”的入口。
  - 实验补丁已用 `?exp=1` 开关隔离（`nx_set_experiments`）：`[hack]`（`[0x3cc4a40]+0xd0` 提升）与 `[hack2]`（状态 4→12 的阶梯推进，每状态 4000 次泵后 +1）。默认关闭，普通运行行为与之前一致；提交前仍应删除这两个实验分支。
  - 当前判断：启动链的真实卡点是**上层装载器没有生产者**（瓦片后台与资源队列均等待上游），与计划中“BootUp 分派器停放 / viewer 工厂不可达”的结论一致。渲染侧 C3/C5 已完成并可与该问题解耦推进（depth/clear/采样器状态已就绪，下一步补 blend/cull/深度比较的渲染状态捕获）。

- **状态阶梯实验结果（2026-11-22 16:45）——装载器可被推进到状态 7，且开始产生真实绘制**：
  - 阶梯（`?exp=1`，每状态 4000 泵）：`[hack2] force state 4 -> 5`、`[hack2] force state 5 -> 6`，随后状态 6 **自然**推进到 7，最终停在 `s420=7`；全程无 abort/fault。
  - 行为变化：presents=30183 时 draws=70132（此前 draws≈0.4×presents），说明状态 7 下 guest 开始大量提交绘制；重放侧 `skipped=28147（noProgram 21762 / renderTarget 6385）`，`frames=12120, draws=9720`。即：**装载器一旦越过 4/5 的外部完成等待，后面会立刻进入实质渲染阶段**——这两个等待就是当前体感“黑屏无进展”的直接原因。
  - 后续（下一轮）：把 `exp=1` 阶梯扩大到 7→8→… 并观察场景切换；同时清理 noProgram（补齐 manifest 变体）与 renderTarget 跳过（MSAA/多目标/格式），为可见帧做准备。实验仍由 `?exp=1` 隔离。

- **状态 7 语义与阶梯推进（2026-11-22 16:55）**：
  - 状态 7 分支 `0x1e07e4c`：先把步骤名写成 `0x363f77b`（"…データ読み込み待ち" = 数据读取等待），然后调用 `[scene+0x2a8]` 的 vtable +0x20 取 applet/加载状态；`w0-3 < 3`（即 3/4/5）则自增状态，否则若 `[scene+0x8d0]+0x40 == 6` 也自增，否则返回等待。状态 8（`0x1e08840`）同样按该状态的位掩码 0x3a 判定；状态 10 比较步骤名字符串。即 7/8 都是“数据读取/applet 状态”门，阶梯可越过它们观察后续状态（11→`0x1e0c130`、12→清 `+0x8c9`）。
  - 已启动 600 s 阶梯运行（`?limit=600000&exp=1`），`[tb]` 现在附带当前步骤名（`step=...`），用于直接观察是否切到标题/场景步骤。

- **状态 11 与场景切换门（2026-11-22 19:15）**：
  - 调优阶梯（4/5 各 2500 泵、6..10 各 800 泵、11 不再强制）在 600 s 内自然推进到 **状态 11**（4→5 强制、5→6 强制、6→7 自然、7→8 强制、8→11 自然）。
  - 状态 11 分支（`0x1e07f2c`）调用 `0x1e0c130(scene, [scene+0x8c9], x2)`；仅当它返回真、且 `[0x3c9f40b]==1`、`[scene+0x8c9]==0` 时才调用场景切换处理器 `0x1e10470`。实测 `[t11]`（0x1e10470 入口）**0 次**，即场景切换从未发生。
  - 静态：`[0x3c9f40b]` 由 `0x1e0b330` 设置，条件是**场景请求码 w0 == -0x63（-99）**（`cmn w0,#0x63; b.ne`）；其余写入点为 0x1e26810/0x1e26b64/0x1e2a244/0x1e7167c 与清零点 0x1e50ee8。也就是说：**场景切换需要 applet 层送来 -99 请求**，而这条请求管线正是计划中“viewer 工厂不可达 / Demo102_0 请求无人消费”的那一层。
  - 结论：装载器状态机（4/5/7 的等待）与其上层场景请求链是两个独立的上游缺口；渲染侧 C3/C5 已完备，可见帧的最后一公里取决于这两个 guest 侧生产者。

- **自我阻塞复核（2026-11-22 19:25）——`[scene+0x8c9]` 在状态 11 确实为 1**：
  - `[t11]` 探针实测：`0x1e0c130` 在状态 11 被调用 24 次，参数恒为 `x0=0xb3ea3040 x1=0x1 x2=0x1`——**w1 = [scene+0x8c9] = 1**。此处 scene 是调度器的 x0（`0xb3ea3040`），而 `[tb]` 之前读的 `s8c9=0` 来自 flow 入口的另一个对象（`0xb3b1e040`），故早前结论需更正：**真正的场景对象 0x8c9 是 1**，`0x1e0c130` 内部 `cbnz` 与 `0x1e07f68` 外层检查都会跳过 `0x1e10470`。
  - 新实验 `[hack3]`：在状态 11 进入调度器时把 `[scene+0x8c9]` 清 0（模拟状态 12 的清理），观察同一帧是否会调用场景切换处理器以及后续是否真的切场景。`b40b=1`（切换使能）已确认成立。

- **场景切换为何仍未发生（2026-11-22 19:40）——不是 0x8c9，而是“加载进度未完成”**：
  - `[hack3]` 清掉 `[scene+0x8c9]` 后，`0x1e0c130` 的入参变为 `x1=0`，切换使能 `b40b=1` 也成立；但 `0x1e10470` 仍未进入。新增子状态探针显示：该函数每次进入都在**子状态 `[0x3c9f438]=5`**（`0x1e0c6f8` 分支），`f43c=0x101`，`[scene+0x8d0]+0x40=3`（d40=0x3），`e5=0 e6=1`。
  - 子状态 5 是**淡入淡出/加载进度**：用 `[0x3d1fd78]` 的 done/total（+0x28c/+0x290）与 `[0x3c9f430]` 计算 0..1 的进度，写入 `[x19+0x24]`；`f43c bit0` 置位且 `[scene+0x8d0]+0x40 == 6` 时才置 `[scene+0x8c8]=1` 并离开；实测 d40=3 ≠ 6，故一直停在子状态 5，场景切换处理器不会调用。
  - 结论：**场景切换依赖真实的加载完成（d800+0x40 到 6 且加载进度 1.0）**。阶梯只跳过了 4/5/7 的等待状态，没有产生真实数据加载，所以进度停在 3；这与“上游生产者（瓦片后台/资源队列/applet 会话）未运行”的结论一致。要让标题画面出现，必须补齐这条 guest 侧数据/会话管线，而不是继续强行推进状态。

- **提交记录（2026-11-22 19:30）**：
  - `2841c80` web: NVN texture upload and draw replay on WebGPU（`nvn-texture.js`/`nvn-replay.js`/`gpu-shader.js` + 本计划文档 + `.gitignore`）。
  - `5a384e9` tools/lifter: streaming jump-table recovery, probe injection, pack overlay（`nso.py`/`emit.py`/`lift_nso.py`/`extract_pack_overlay.py`）。
  - 未提交：`runtime/src/nvn_hle.c` 等运行时捕获代码仍含多轮 TEMP DEBUG 探针，需剥离后再提交；`make_dispatch.py` 的 +1000 行同样是临时调度器探针，保持未提交；`probes.json`、`zz_*.spec.mjs`、`diag-pre.js` 等诊断文件不入库。

- **加载进度对象的答案（2026-11-22 19:35）——从未被创建**：
  - 运行时读数：状态 11 时 `[0x3d1fd78]`（加载进度对象指针）= **0**（110 次采样全部 `g2=0`）；`[0x3c9f0d78]` 是我早期读错地址，正确地址为 `0x3c9fd78`（修正后下一轮复核）。`[lp]` 的写入监视因此从未安装成功（对象不存在）。
  - 静态：`main.img` 中 `[0x3d1fd78]` 的静态值为 0；主模块/sdk/subsdk0 的升格代码中都没有对该地址的写入，重定位表也没有该地址的 RELATIVE 项 → **没有任何已链接代码创建或赋值这个进度对象**。
  - 因果链：子状态 5 的淡入读取该对象（cbz 跳过进度计算）→ `[scene+0x8d0]+0x40` 始终停在 3（要求 6）→ `[scene+0x8c8]` 永不置 1 → 不调用 `0x1e10470` → 不切场景。结论：**加载进度对象没有任何推进者**；它应由 SDK/装载器/会话层创建并更新，而该层在本实现中未初始化（与 applet 会话、viewer 工厂、瓦片后台生产者是同一缺口）。

- **进度对象复核与渲染目标格式缺口（2026-11-22 19:50）**：
  - `[g12]` 直接写监视（0x3d1fd78 / 0x3c9fd78）：整轮只有**一次**对 `0x3c9fd78` 的写入（pc `0x1df5a84`，值 `0xb3ef5c50`，启动期）；`0x3d1fd78`（加载进度对象）**零写入、恒为 0**。确认：加载进度对象没有任何创建者/推进者，淡入门 `d800+0x40==6` 无从满足。
  - `rtWhy` 统计（360 s）：`renderTarget` 跳过 2080 次，原因全部是**格式缺口**：`fmt3f`=R11G11B10F 1562 次、`fmt2e`=RGBA32F 518 次（不是 MSAA）。
  - 已补映射：0x2e RGBA32F、0x2f RGBA32UI、0x30 RGBA32I、0x3e RGB10A2UI、0x3f R11G11B10F、0x40 RGB9E5F（原生 WebGPU 格式 + 行拷贝），并在可用时请求 `float32-filterable`；同时实现 MSAA 渲染目标（NVN samples≥2 → WebGPU sampleCount 4，MSAA 纹理 + resolve 到存储键纹理，pipeline/depth 采样数一致，创建失败按因计数）。

- **noProgram 的根因：shader-key 环形缓冲过小（2026-11-22 19:55）**：
  - 复核实现在 `runtime/src/nvn_hle.c`：`NVN_SHADER_KEYS 256`（每槽 64 B）。worker 每 100 ms 轮询一次，但启动/加载期新键成批出现，256 槽在两次轮询之间会被覆盖，导致部分 program 永远拿不到 vs/ps 中某一阶段的键 → `pipelineFor` 无 pipeline → `noProgram`（实测 8252 次跳过，而 manifest 真正的 miss 只有 35 个键）。
  - 已把环形缓冲增大到 **8192**（512 KiB），worker 通过 `_nx_nvn_shader_set_cap()` 自适应；正在验证 `noProgram` 是否随之消失。另加 `lateNoProg`（frames>300 后仍 noProgram 的计数）区分“编译延迟”与“永久缺键”。

- **环形缓冲验证与编译吞吐（2026-11-22 20:05）**：
  - 256→8192 后同一 360 s 场景的 `keys` 从 **1152 涨到 2372**（programs 784→1634），证明旧环形缓冲确实在两次 100 ms 轮询之间丢键。
  - 新的瓶颈立刻暴露：`pumpShaderQueue` 每 60 ms 只编译 **1** 个键（≈16.7/s），2372 键需要 ~142 s 且持续有新键，导致大量 program 有 vs/ps 却拿不到 pipeline（`noProgram` 25572，frames 回落到 925）。
  - 已改为每个 tick 最多 **16 个并发**编译（`compileInFlight` 计数，异步 fetch+createShaderModule 并行），并新增 `stages` 统计（vsOnly/psOnly/both/bothNoPipe）用于区分“缺阶段”和“编译积压”。验证运行中。

- **noProgram 真正根因：按 shader key 去重时漏注册 program 阶段（2026-11-22 20:15）**：
  - 加大环形缓冲与并发编译后：`keys=2372, compiled=2290, queued=0, compileFailed=0`，`frames` 恢复到 6731、`draws=19575`；但 `noProgram` 仍有 6922（全部 late），`stages={"vsOnly":669,"psOnly":217,"both":734,"other":18,"bothNoPipe":30}`。
  - 根因：`noteShaderKey` 先按 **shader key** 全局去重（`shaderSeen`），命中就 `return`，而同一 key 会被许多 program 复用——于是只有第一个使用该 key 的 program 记录了阶段，其余 program 永远缺 vs 或 ps，`pipelineFor` 只能报 `noProgram`。
  - 修复：去重前先更新 `shaderPrograms.get(prog).stages[stage] = key` 并尝试建 pipeline；`shaderSeen` 只用于统计与编译去重。验证运行中。

- **共享 shader key 的 pipeline 重建 + 更多格式（2026-11-22 20:25）**：
  - 修复后同场景：`stages={"vsOnly":4,"psOnly":42,"both":2642,...}`，`noProgram` 445、`draws=25220`、`frames=6731`。剩余 `bothNoPipe=821` 的根因：共享 key 首次编译完成时只对“创建该 key 记录的那个 program”调用 `maybeBuildPipeline`，其它复用该 key 的 program 永远等不到建管线。
  - 已加 `keyPrograms: key -> Set(prog)`：注册阶段时登记，key 编译完成时对**所有**使用者建管线。
  - 新出现的渲染目标格式缺口已补：0x01 R8、0x03/0x04 R8UI/I、0x05 R16F、0x06 R16（unorm→half 转换，已验证 f16 位型）、0x08/0x09 R16UI/I、0x0a-0x0c R32F/UI/I、0x0d RG8、0x0f/0x10 RG8UI/I、0x11 RG16F、0x16 RG32F。验证运行中。

- **缓存维护指令导致的中止与真实资源流（2026-11-22 20:10）**：
  - 清理 worker 后的 360 s 运行在 guest 174 s 处 `ABORT: native code called abort()`；全量日志显示原因：`[nx] unsupported instruction at 0x3243d0: mrs ctr_el0`（实际 sdk VA `0x43243d0`，报错打印的是 base 相对偏移），紧接着同一函数还有 `dc civac` 自旋循环。
  - 中止前的 `[fs]` 日志证明**装载器已经在流式读取真实资源**：`content:/UI/MapTex/MainField/MapTex3_*.sbmaptex`（地图贴图）、`Sound/Resource/M_Mt_Soil.bars` 等，说明阶梯把舞台推进到状态 11 后，UI/场景资源装载真的开始了。
  - 修复：lifter `emit.py` 支持 `mrs ctr_el0`（Cortex-A57 值 `0x8444C004`，64 B 行）并把 `dc/ic/tlbi` 作为 no-op（wasm 内存与宿主一致，无需缓存/TLB 维护）；同时对当前生成树做了等价热补丁（`build/lift/sdk/part_0013.c`、`part_0016.c`、`part_0026.c` 共 3 处 mrs + 4 处 dc/ic），重建后 wasm 中不再有 `mrs ctr_el0`。提交 `ca6a1c9` 记录了 lifter 侧的持久修复。

- **缓存指令修复后的运行（2026-11-22 20:20）——无中止、绘制量 6 倍**：
  - 360 s（`exp=1` 阶梯）运行：**无 abort / 无 unsupported instruction**；`frames=16616, draws=153216`，跳过仅 159（`pipelineBudget 132`（延后重排）、`noProgram 26`、`renderTarget 1`），无 pipeline/frame 错误。说明 `ctr_el0`+`dc/ic` 修复让装载与渲染流水线真正跑起来了（`[fs]` 持续读取 `MapTex/…sbmaptex`、`Sound/Resource/*.bars`）。
  - 舞台状态仍停 11（`g2=0`、`d40=3`，与前述“进度对象无创建者”一致），但绘制量不再是瓶颈；像素探针先前只到 frame 5029 是因为探测条件 `frames%120==109` 在“每个 tick 批量渲染多帧”时几乎不命中，已改为 `frames - lastProbe >= 120`。
  - 提交：`29adc15`（MSAA/HDR 目标与格式）、`ca6a1c9`（lifter CTR_EL0/缓存维护）、`67061a2`（worker 阶段注册/并发编译/格式/清理）。

- **重复 GPU 初始化（2026-11-22 20:35）**：`setupGpu()` 同时由 canvas 交接消息与模块 init 触发，`await requestAdapter()` 之前只有 `if (gpu ...)` 守卫，两个并发调用都能通过 → 创建两个 device、两个 NvnReplayer 与两个 renderFrame 定时器（探针日志里出现一个实例 34572 帧、快照另一个实例 16588 帧的分裂统计）。已加同步 `gpuStarting` 标志使其幂等。此 bug 之前还导致两份重放争用同一 canvas。

- **修正：序列 tick 从未停放（2026-11-22 21:15）**：
  - `[seq]` 探针（`0x1def180` wrapper 与 `0x1df2bb0` tick 入口）实测二者**每帧成对调用**（vt=`0x3b6b7d8`/`0x3b6b5b0`，obj=`0x3b1e...`/`0x3c9f148`，lr=`0x1e1d104`/`0x1def1a0`），此前“delegate 被换、calc/tick 停调”的结论**作废**。
  - 静态：tick 入口 `0x1df2bb0` 先 `[0x3c9f32c]++`，计数 >0x59 时读步骤状态 `[0x3c9f328]`：**== 0xa 才进入 0x1df2d64 发 `-99` 场景请求**；==9 走另一分支，否则直接返回。此前观测计数已到 0x65、步骤状态被复位为 0，所以请求门从未命中。
  - 下一轮探针（已构建）：在 tick 入口打印 `seq`/`step`（seq≥0x50 或 step≠0 时记录，上限 160），并给 applet 会话入口 `0x1e011b0`、wrapper 各自独立上限，确认 step 是否会在计数越过 0x59 之后到达 0xa。

- **场景请求已发出（2026-11-22 21:35）——`[req] w0=-99` 实测命中**：
  - `[seq]` tick 采样显示序列计数与步骤状态同步推进（`seq=0x5f step=0x6 … 0x63 step=0xa …`）；当 tick 入口读到 `seq>0x59` 且 `step==0xa` 时，`0x1df2d64` 分支调用 `0x1e0b330`，实测 `[req] w0=-99 w1=0x1 lr=0x1df2da4`——**Demo102_0 场景请求真的产生**（与是否使用阶梯无关，属启动序列自然行为）。
  - 请求消费后 `[0x3c9f40b]=1`（`b40b=1`）。舞台状态 11 的子状态 5（淡入）仍停在 `[scene+0x8d0]+0x40 == 3`，等待变为 6（装载完成）。`[t11] chain` 在 `e5=0 e6=1 b40b=1 x1=0 f438=5 f43c=257` 下不再前进，说明当前唯一门是**装载完成状态 3→6**。
  - 下一轮：600 s 观察（`?limit=600000&exp=1`），`[tb]` 已加 `d40` 字段（1/s），用于确认 3→6 是否发生、以及 `0x1e10470` 是否被调用。

- **工作树状态（2026-11-22 21:45）**：
  - 已提交：`2841c80`、`5a384e9`、`29adc15`、`ca6a1c9`、`67061a2`、`76f0724`（渲染模块、lifter、MSAA/HDR、CTR_EL0、worker、运行时捕获）。
  - 未提交（A17 诊断用，提交前必须清理）：`runtime/src/overrides.c`（[tb]/[t11]/[seq]/[req]/[d8]/[sw]/[dw]/[hack*] 探针与 `nx_experiments_on`/`nx_set_experiments`）、`runtime/include/cpu.h`（写监视钩子）、`runtime/src/mem.c`/`main_wasm.c`（探针与控制、`nx_w_*` 定义）、`runtime/src/fs_hle.c`/`hid_hle.c`/`ipc.c`/`romfs.c`、`runtime/include/ipc.h`/`nx_ops.h`、`tools/lifter/make_dispatch.py`（调度器 TEMP 探针）、`tools/build-botw-wasm.sh`（实验导出 `_nx_set_experiments`，为本地实验临时加回）、`tests/browser/r3/r4`（等待假设调整）、`zz_*.spec.mjs`/`probes.json`/`diag-pre.js` 等诊断文件（不入库）。
  - 已确认无 TEMP DEBUG 的提交文件：`nvn_hle.c`、`sha256.*`、`botw-worker.js`、`nvn-replay.js`、`nvn-texture.js`、`gpu-shader.js`、`tools/lifter/{nso,emit,lift_nso}.py`、`extract_pack_overlay.py`。

- **600 s 观测结果与观测效率优化（2026-11-22 22:00）**：
  - 600 s（`?limit=600000&exp=1`）整轮：舞台停在状态 11，`[tb] d40` 始终为 **0x3**；`[req] w0=-99` 仅 1 次，切换处理器 `0x1e10470` 0 次。结论：**装载完成状态 3→6 在 600 s 内从未发生**，淡入子状态 5 因此永不继续。墙钟约 19 分钟，主要耗时在 15 万 draw 的 WebGPU 重放。
  - 观测优化：worker 新增 `?replay=off` 诊断模式（不创建 NvnReplayer、不启动 renderFrame，guest 与 C 探针照常），诊断轮可显著缩短；配合 Monitor 对 `d40=0x6`、`[t11] x0=`、`[hack2]`、`ABORT` 做事件监视，关键转变出现即处理，不必等整轮结束。

- **装载状态与重放抢占（2026-11-22 22:20）——`d40` 会随阶段变化，重放会饿死装载线程**：
  - `?replay=off` 快速轮实测：`d40` 在 state 4 为 3，**state 5 变为 6**（装载完成一次），state 7/11 变为 **2**（新阶段装载进行中）。也就是说装载器并非永远不动；此前 600 s 轮一直为 3，是因为开启重放时 15 万 draw 的 WebGPU 重放与 guest 装载线程争抢 CPU，装载被拖死。
  - 状态 11 是标题场景装载阶段（status=2），淡入子状态 5 需要它回到 6；`0x1e10470` 仍未进入。下一轮用 600 s（replay off）观察 state 11 的 `d40` 是否 2→6，并以 `[d40x]` 记录每次状态切换。
  - 这给出产品级结论：**装载阶段必须让出重放预算**（例如按 guest 阶段暂停/限流重放），否则标题装载无法完成；后续应把“stage<11 时降级重放”纳入重放调度策略。

- **装载期让出 CPU（2026-11-22 22:30）——产品化开关 `?pace=1`**：
  - 依据：开启重放时 `d40` 长期为 3，关闭重放后 state 5 能到 6、state 11 进入 2（标题装载进行中）。说明重放（15 万 draw/秒级）与 guest 装载线程抢 CPU。
  - 实现：新增导出 `nx_nvn_stage_state()`（读 `[0x3c9f420]`），worker 在 `?pace=1` 下于 `stage<11` 时跳过 renderFrame（保留 guest 线程预算），进入 11 后恢复正常重放；默认路径不变。
  - 教训：**不要在 Playwright 页面刚加载模块时重建 wasm**——本轮在页面启动瞬间重写 `botw_main.js/wasm`，导致 js 导出表与 wasm 不匹配（`missing Wasm export: nx_nvn_stage_state`）并进入线程崩溃循环。构建必须与测试互斥。
  - 正在验证 `?limit=600000&exp=1&pace=1`：观察 state 11 的 `d40` 2→6、`0x1e10470` 是否进入、以及恢复重放后是否出现非黑像素。

- **装载感知的重放节奏（2026-11-22 22:40）**：
  - pace 第一版（`stage<11` 暂停）结果：state 11 的标题装载 `d40` 长期停在 2、600 s 未完成——因为进入 11 就恢复重放，又把装载线程饿死（`draws=295196` 的后半段重放）。
  - 修正：新增 `nx_nvn_load_state()`（读 `[scene+0x8d0]+0x40`），worker 改为 **stage<11 或（stage==11 且 load_state≠6）时都暂停重放**；只有装载完成（6）才恢复。这样装载期的 CPU 全部留给 guest。
  - 正在验证：state 11 的 `d40` 是否 2→6、`0x1e10470` 是否首次进入、随后重放是否出现非黑像素。

- **装载暂停的最终实验（2026-11-22 23:10）——不是 CPU 抢占**：
  - pace2（stage<11 或 stage==11 且 load_state≠6 都暂停重放）：state 11 的 `d40` 在 **929 次 1/s 采样中一直为 2**，完成写入从未发生；重放全程未启动（无 first frame）。因此标题装载的完成与 CPU 无关，是装载/回调管线本身没完成。
  - `[d8]` 证明 d800 对象 vt=`0x3c0ef00`、vt+0x28=`0x2c4c890`；`[d8+0x40]` 的两个写入：`0x2c4cd34` 写 2（任务启动），`0x2253d08` 写 6（完成），但后者实际是 `br x1` 的**间接回调**（delegate），真正完成者由函数指针调用。
  - 下一步：给 fs_hle 加 open/read/byte 计数并在 1/s 采样中观察 state 11 期间是否仍有文件读取，以区分“加载进行中”与“装载请求未发出”。

- **标题装载的精确停顿点（2026-11-22 23:25）**：
  - state 11 时 fs I/O 在 177 次 open / 218 MB 后停止；SVC 热点变为 `svc 0x1d`（SignalProcessWideKey）97785 次、`svc 0x34`（WaitForAddress）44132 次。
  - `[le]` 栈回溯定位到**主线程**在装载路径里等 LightEvent `0x1496d500`（word 恒为 1、type=2 WaitIfEqual、1 ms 超时轮询），调用链 `0x23a0440 → 0x2506d8c/0x2507e7c → 0x2251718 → 0x2614c60`；`0x23a0424..0x23a0440` 是“遍历 `[x19+0x80]` 子作业数组、逐个等待 `entry+0x170` LightEvent”的循环（x19 在栈上，本列为 `0x9efe6a0`）。
  - 结论：装载作业在轮询其子作业的完成事件，而子作业的完成信号没有产生（对应先前“完成回调经 `0x2253d08` 间接调用”的路径）。下一轮已加 `[job]`：从栈上识别等待的 entry 与父作业数组，打印每个子作业的事件字与状态位（`+0x9c`）。

- **事故与恢复（2026-11-22 23:35）**：一次批量替换脚本把 `runtime/src/main_wasm.c` 覆盖成 `cpu.h` 的内容（545 行，SVC/仲裁器实现丢失）。已定位最近本地快照 `2026-11-22-230236`（23:02）并挂载到 `<Time Machine snapshot mount>`，但本进程被 TCC 拒绝读取（`Operation not permitted`），需用户授予完全磁盘访问或用 Finder/终端拷回。**恢复完成前禁止构建**（当前 wasm 是破坏前构建，可继续跑已启动的实验）。恢复后：校验 `svc_wait_address`/`svc_signal_key`/SVC 分支 → 重加 23:02 后丢失的 `[wf2]`/`[sk2]`/`[job]` 探针 → 编译继续。
  - 另：`[le]` 复看表明 `0x1496d500` 的等待是**主循环帧心跳**（word 在 1/2 间切换、1 ms 轮询，栈 `0x23a0440→0x2506d8c→0x2251718→0x1e562f4→0x4296c9c`），不是装载卡死点；装载在读完 MapTex 批次后进入等待下一阶段，而 `d40` 的 2→6 完成回调（经 `0x2253d08` 的间接 delegate）始终未执行。

- **delegate 语义与线程可观测性（2026-11-22 23:50）**：
  - 静态确认 `0x2253cd0` 是数据，`0x2253ce0` 才是函数：它是 AArch64 **成员函数指针 thunk**。约定：`obj=[d+8]`、`fn=[d+0x10]`、`tag=[d+0x18]`；`tag&1` 表示虚调用（`vt=[obj]`、目标=`[vt+fn]`），`this=obj+(tag>>1)`；`obj==0` 或 `(fn|(tag&1))==0` 时直接返回。据此 `[d8]` 中 `pc=0x2253d08 v=6` 的写入是**经该 thunk 尾调用到某个目标函数**完成的，pc 停留在 thunk 的 dispatch 点。
  - 已把 `[dlg]` 探针改挂到 `0x2253ce0`，解析并记录 `d/obj/slot/tag/tgt/this`，同时写入全局 `nx_dlg_tgt/nx_dlg_this`；`[d8]` 行新增 `lr/dlg/dthis`，下次运行即可把“谁把 +0x40 写成 6”绑定到具体目标函数与 this。
  - 线程快照（`[gt]`，watchdog 每 3 s 全线程 pc/lr/sp/wait/tag）：主线程停在 `pc=0x437ec34 lr=0x4324d60 x0=0xa06e35d8`（SDK LightEvent 等待，`t0/t1/...` 为 0x432e240 通用 worker 池）；另有 `t30 pc=0x29ec634 lr=0x29eae34 cond=0xb3ea4c08 tag=0x1000081e` 在主模块装载相关代码中**活跃**。下一版 watchdog 在 `stage>=10 && d40==2` 持续 15 s 时一次性输出主线程与各线程的栈回溯（`[bt]`）与同步环（`[ring]`），用真实调用链替代猜测。
  - 本轮（旧构建）`?limit=220000&exp=1&pace=1` 在 94 s 时 `s420=5 d40=6 fo=30 fr=19`，说明 pace 生效时装载可推进到 state 5；继续观察 state 11 是否 2→6。

- **完成信号的产生者已定位（2026-11-23 00:00）**：
  - 新探针 `[dlg]`/`[d8]` 联合抓到了 d800+0x40 的完成写入：`[d8] pc=0x2253d08 lr=0x2251718 a=0xb3ee5430 v=0x6 dlg=0x1e3a2f0 dthis=0x1131b520`，`[d40x] 0x3 -> 0x6 state=0x4`。
  - 即完成值 6 由成员函数 `0x1e3a2f0`（this=`0x1131b520` 的 flow 对象，虚表槽 0xb0）写出；该函数按 `[this+0x200]` 字节做状态机 switch（跳表 `0x3611000+0x498`），是**引擎 flow/加载流程对象每帧 step**。`0x1131b520` 的 step 每帧被主线程热循环调用（另含槽 0xb8 → `0x2254f70`）。
  - `[jw]` 证明 `0x23a0440` 是 `Job::Wait(event, 1000000ns)`：事件字语义 **1=进行中/未完成，2=已完成**。启动期子作业 `0x1486c390`(ev `0x1486c500`)、`0x1496d390`(ev `0x1496d500`) 均为 2（已完成）；stage 11 卡死时 `0x1496d500` 停在 **1**——子作业启动后从未完成。
  - 主线程 stall 调用链（`[bt]`）：`0x2290ca8 → 0x23dc174 → 0x22c1020 → 0x23a0860 → 0x23a0404(job wait) → 0x250729c → 0x2251718 → …→ 0x1e562f4(scene tick) → 0x4296c9c`。同一个 `0x2251718` 正是 6 写入时的 lr：wait 返回后由 `0x250729c` 继续，最终回到 `0x1e3a2f0` step 写 6。
  - 修正 watchdog 的 d40 读取为 `[[scene+0x8d0]+0x40]`（此前少一层间接，stall dump 永不触发）；stall 时新增：子作业对象 `event-0x170` 全字段转储、把 `[ev]` 写监视挂到该事件字、打印 boot 线程等待地址与 import 槽解析值。
  - 下一步：重编后运行，用 stall dump 的 vtable/函数指针确定子作业的作业体，并观察事件字是否有人写（`[ev]`），据此定位“作业未完成”的根因。

- **stage 11 卡死的精确现场（2026-11-23 00:10）**：
  - stall dump（`st=11 d40=2`）显示主线程停于 `WaitForAddress(0x1496d500)`（字=1，1 ms 轮询）；worker `tid=7` 在**主模块 `0x226db10`（JobQueue::Pop 类函数）**里无限等待该队列对象自身 cond `0x1496d408`（tag=0x10000405，timeout=-1）；其余线程均在池等待。
  - `obj=0x1496d390` 转储：`+0x00` vt=`0x3c0f1c8`，`+0x38/+0x40` 环形缓冲头尾相等（空队列），`+0x78` cond（被写入 0x10000405），`+0x170` 完成事件字=1（高 32 位亦为 1）。即：**这是子作业内部的 JobQueue；worker 已就位但因队列为空而阻塞；主线程在等该子作业完成事件**。
  - import 槽解析：`0x3128220 → sdk 0x4327ff0 → 0x4523fa0（sdk 内部 import 桩，槽 0x4c0bc38）`；`0x3128c80 → 0x4324e20`（等待）。主线程栈：`0x23a0440(job wait) ← 0x25073cc(fn 0x25073b8) ← 0x2d44d10(fn 0x2d44b60) ← 0x2d481c4(fn 0x2d48160) ← … ← 0x2c80624(fn 0x2c8060c) ← 0x439d940(sdk)`。
  - `[evd]`：对 `0x1496d500`/`0x1486c500` 从启动起做写生命周期监视（新增），下一次运行即可看到事件字 1/2 的写入者（pc/tid/值）。
  - 已加 `[stall] stub ...=名字` 与 sdk import 槽解析（`0x4c0bc38/0x4c0bc40`），把 import 桩直接翻译成加载器符号名，避免继续用猜测的语义。

- **子作业 = 自带线程/队列的 Job worker（2026-11-23 00:20）**：
  - `0x1496d390` 类（vtable `0x3c0f1c8`）经符号表与代码确认为 **Job worker**：`+0x38` 为 `nn::os::MessageQueueType`，内部 mutex/cond 在 `+0x70/+0x78`；`+0xe0` 为 `nn::os::ThreadType*`（本次 `0x14a6e020`，即宿主 tid=7，`[gt] start ... arg=0x14a6e020` 证实）；`+0xd4` 状态字、`+0xc8` 期望任务号、`+0x170` 完成 LightEvent。
  - `vtable+0x18 = 0x226dbb0 = Job::TryStart(item, urgent)`：状态检查后 `SendMessageQueue(this+0x38, item)`；`vtable+0x20 = 0x226dc10` 为阻塞 Receive（worker 主循环，`0x226db3c` 即栈上等待点）；`0x23a0150 = Job::Start` 清子事件（`0x3128110 = ClearLightEvent`）、置 `+0x100=1` 后对每个子作业调用 TryStart。
  - `[mq]` 实测：队列 `0x1ae07668` 正常收发任务号 1..5（发送 lr=0x226dc00，接收 tid=9）；两个装载 worker 队列 `0x1486c3c8`/`0x1496d3c8` **只有初始化时 1 次阻塞 Receive，从未收到 Send**。即装载任务没有被投递给它们的 worker。
  - 下一步已加 `[ts]`（TryStart 入口：job/item/state/want/lr/tid）与 stall 时 `state_d4/byte_9c/want_c8/w100` 显式打印，用来判断是“从未调用 TryStart”还是“被状态检查拒绝”。

- **装载任务派发已证实，问题收敛到“消息队列唤醒/完成信号”（2026-11-23 00:30）**：
  - `[ts]` 实测 stage 11：`Job::Start` 对两个装载作业分别调用 `TryStart(item=1, urgent=1)`（`job=0x1486c390/0x1496d390, state=1, want=0x7fffffff, lr=0x23a03a0`），即派发路径确实执行；urgent 分支尾调用 `nn::os::TrySendMessageQueue(0x3128a80)`（此前 `[mq]` 未覆盖，已补探针）。
  - SDK 反查确认队列布局（`MessageQueueType` = 作业 `+0x38`）：`+0x20` 缓冲指针、`+0x28` 容量、`+0x2c` 消息数、`+0x30` 头索引、`+0x38` 内部 mutex、`+0x40` 条件变量。`ReceiveMessageQueue` 在 `count==0` 时在该 cond 上等待；`TrySendMessageQueue` 在 `count>=capacity` 时返回 0。
  - 两组 stall dump 的队列字段：`capacity=1`；一次采样 `count=1` 且 worker 仍睡在 cond 上 → **消息已入队但唤醒丢失**（或完成信号未发生）；另一次采样 `count=0`（已消费或未入队）。已加定向追踪 `[q1w]/[q1s]`（loader 队列 cond `0x1496d408/0x1486c408` 的 0x1c/0x1d 全量记录 + 队列字 dump）来区分“丢唤醒”和“作业体不 signal”。
  - 下一轮目标：确认 count>0 与 wake 的时序；若是唤醒丢失，修 `svc_wait_key` 的丢失唤醒窗口（注册后重查谓词/更稳妥的 key 语义），而不是继续加日志。

- **Job 生命周期代码已还原（2026-11-23 00:35）**：
  - `Job::TryStart(0x226dbb0)` 的 urgent 分支 → `nn::os::TrySendMessageQueue(queue=job+0x38, item)`；worker（`0x226db10` 阻塞 Receive）取到 item 后与字段 `+0xc8`（哨兵 `0x7fffffff`）比较，不等则调用 `vtable+0x88 = 0x2c4f380`（命令处理器）。
  - 命令处理器：`cmd==2` → 置标志并通知；`cmd!=2` 时若 `[this+0x184]==0xffffffff` 走“停止”分支（不执行任务），否则 `cmd==1` → `vtable+0x98 = 0x2c4f430 → 0x23a0730 = Job::RunTasks`。
  - `RunTasks`：置 `+0x100=2`；自旋并 CAS `+0x128`；任务数 `+0x120`、任务数组 `+0x110`、头/尾 `+0x118/+0x11c`；取任务执行，队列空时 **`+0x100=0` 并 `SignalLightEvent(job+0x170)`**（`0x23a0b20-0x23a0b30`），即完成信号就在 `RunTasks` 尾部。
  - `[q1w]/[q1s]/[mq]` 实测：主线程（tid=1）反复 `TrySend(item=1)` 并广播队列 cond（`0x4325edc` lr），worker 醒来消费后返回 Receive；stall 时队列 `capacity=1, count=0`。因此路径通、命令被消费，但完成信号仍未发生——下一步用 `[cmd]`（cmd/flag184/state100/cnt120）与 `[run]`（count120 变化）确认命令处理是否进入 RunTasks 以及任务计数是否下降。

- **重要修正：两个“装载 worker”并非卡点（2026-11-23 00:45）**：
  - `[cmd]/[run]/[lev]` 实测：`cmd=1` 被消费后进入 `RunTasks`，任务计数在 1/2/3/9/0 间变化，**队列清空时确实反复执行 `SignalLightEvent(job+0x170)`**（`[lev] sig# lr=0x23a0b30`，两个事件各多次）。即作业调度与完成信号链路正常，早期阶段持续循环。
  - `[wait] par=0x1476b890 n=3` 显示该父作业组有 3 个子作业，其中 `0x1486c390/0x1496d390` 就是我们跟踪的两个 worker，事件字在 0↔2 间往返；大量不同调用点（lr=0x2506c58/0x2506d8c/0x2507028/0x2507164/0x250729c/0x25073cc/0x2507e7c/0x250a900）都会进入该组，说明它是**共享任务组**而非标题装载专用。
  - 因此 stage 11 的卡点需在 stage≥10 时观察 `[wait]`：确认是否有第三个子作业（或其它父作业）的事件长期不为 2。探针已改为 stage>=10 才记录（配额 400）。
  - 另：`0xa06e3468` 场景对象在 stage 11 由 `0x250ec5c` 构造（`0x22c1250` 初始化内嵌 LightEvent），父线程会出现 waiting on `0xa06e35d8`；需要观察该事件是否被 signal（`[lev] sig# ev=0xa06e35d8`）。

- **stage 11 是“持续重试”而非静止（2026-11-23 00:50）**：
  - stage≥10 的 `[wait]` 显示：主线程反复经过多个装载步骤函数（`0x1506c30/0x1506d78/0x1507010/0x1507150/0x1507288/0x15073b8/0x1507e68/0x150a640`），每次都 `Job::Start → Job::Wait` 同一 3 子作业组（`0x1476b890`）；子作业（worker）`+0x100` 状态在 1/2/3/4/5/7 间变化、任务数 0..9 循环。即装载流程在**重复执行同一批步骤并等待**，不是一次长等待。
  - 结合 fs 计数在 177 次 open 后不再增长，当前最可能：某一步的任务反复失败/重试（例如 HLE 返回错误或资源缺失），导致 stage 11 永不完成。
  - 已加入隔离实验（`?exp=1`）：stall 时若 boot 线程等待的是场景事件（`0xa0xxxxxx`）则对该事件执行一次 `SignalToAddress` 语义的置 2+唤醒（`[exp7]`）；否则把 `d800+0x40` 直接写成 6（`[exp6]`）。实验用于判定“装载完成门”是否为唯一阻塞，以及置位后流程/标题画面是否推进。

- **里程碑：标题装载首次自然完成，流程推进到 stage 12（2026-11-23 01:00）**：
  - 本轮（`?limit=220000&exp=1&pace=1`）在 guest ~202 s 出现 `[d40x] d800+0x40 0x2 -> 0x6 state=0xb`——**由 guest 自己写入**（实验未触发，无 `[exp6]/[exp7]` 日志），随后 `[wd] st=12 d40=6` 稳定保持到 220 s 结束。
  - 重放在该场景下恢复：`replay: frames=330, draws=4173, skipped=176(pipelineBudget), rtCreated=30, textures=8, texBinds=45185, texWrites=38`；但 1280x720 目标 `non-black 0.0% max 0`，最终截图全黑。
  - 关键时间线：168 s 仍为 st=11/d40=2；~170 s 出现 `nvn-replay: first texel write/RT/texture/blit`（重放开始处理包）；202 s 完成写入 6。说明**重放活动与装载完成相关**（此前 pace 在 stage 11 暂停重放时，d40 可停滞 600 s）。推测装载里的 GPU 提交/fence 依赖 host 侧重放消费，暂停重放反而阻塞装载——pace 策略需要修正（不能在第 11 状态暂停重放）。
  - 待验证：更长 guest 时间（420 s 轮进行中）下标题画面是否出像素；若非黑出现，记录首帧时间与目标尺寸，作为 C3 标题画面验收证据；若仍黑，检查标题场景的渲染目标/格式与 present 路径。

- **stage 12 稳定但画面仍黑（2026-11-23 01:05）**：
  - 420 s 轮（`?limit=420000&exp=1&pace=1`）：在 ~158 s 进入 stage 12 并保持 `d40=6` 直到 420 s；重放在 stage 11 末尾开始处理（`first texel/RT/texture/blit`），随后 `non-black` 仅在 frame 127/283 各报一次 0.0%，之后无新探针（`this.frames` 未再 +120）。
  - `[fs]` 记录显示最后一次文件读取是 `content:/UI/MapTex/MainField/MapTex3_K-9_0.sbmaptex`（行号 26931），**早于** stage 12（行 32134）；stage 12 期间无新的文件读取。
  - 主线程在 stage 12 停在 `pc=0x24f9334 / lr=0x2bef628`（引擎分发器调用 `fn 0x24f9240`），guest frames 持续增长（~75 万），说明 guest 主循环未死。
  - 待查：stage 12 是否还在提交 NVN 绘制（下一轮 [wd] 增加 draws/presents/clears 计数）；若绘制计数不增长，标题场景尚未进入绘制阶段（可能等待自身装载/淡入）；若增长但像素仍黑，则问题在重放侧（目标/格式/pipeline）。

- **stage 12 无绘制的原因待定（2026-11-23 01:10）**：
  - 420 s 轮最终统计：`replay frames=339, draws=4293`（220 s 轮为 330/4173），说明 stage 12 的 200 s 内 guest **只多提交 9 个绘制批/120 draws** —— 标题场景并未真正进入渲染；`pending=13` 无堆积，非消费端问题。
  - 已加 `[wd]` 周期日志：`st/d40/s438(场景链子状态)/s8c9/draws/presents/clears`，用于确认 stage 12 是否零绘制、以及场景链在等待哪个子状态。
  - 下一轮（260 s）目标：记录 stage 11 完成瞬间与之后 60 s 的 draws/s438 曲线，判断标题场景是“仍在装载”还是“装载完成但不绘制”。

- **stage 12：guest 完全停发 GPU 工作（2026-11-23 01:15）**：
  - 260 s 轮 `[wd]` 曲线（3 s 采样）：
    - stage 4/5（d40=3→6）：draws 持续增长（~1000/10 s）、presents/clears 同步增长——装载/标题预备画面在画。
    - stage 7（d40=2）：draws 一次跳增 ~3100（大场景预备批次）。
    - stage 11（d40=2, s438=5）：draws 从 ~16k 增至 **27.4k**，presents ~22k，clears ~16.6k。
    - 完成后 stage 12（d40=6, s438=0）：**draws/presents/clears 全部冻结**（27383/22095/16627 保持不变 14 s+），guest 主循环 frames 仍增长。
  - 结论：stage 12 下引擎主动停止提交 NVN 绘制/呈现（非重放消费问题），需定位其等待点。已加 `[stall12]`：stage≥12 && d40==6 持续 30 s 时输出一次主线程与全部 guest 线程栈 + 同步环。
  - 另注意：pace 在 stage<11 暂停重放，而 guest 在 stage 11 绘制了 27k 次；`pendingMax=4096` 会丢弃旧包，重放恢复后只能渲染窗口末尾——这可能同时解释黑屏与部分装载重试。后续应评估改用 pace=0 或增大 pending，并避免暂停期间丢包。

- **stage 12 线程现场（2026-11-23 01:25，pace=0 轮）**：
  - pace=0（重放常开）下 stage 11 同样在 ~164 s 完成、进入 stage 12；stage 12 的 96 s 内 `draws/presents/clears` 完全冻结（25546/22324/16552），说明**冻结与 pace/重放无关，是 guest 自己停止提交 NVN**。
  - `[stall12]`（stage≥12 && d40==6 持续 30 s）线程栈：
    - 主线程：`0x2bef628(帧分发) ← 0x241d948(fn 0x241d6f0) ← 0x23e9300(fn 0x23e92ec) ← 0x22bbbbc(fn 0x22bba90)` ——在**运行引擎帧循环**，不是阻塞等待。
    - 除 t30（`0x29eae34`，既有 RNG/粒子型工作线程）外，全部 worker 线程处于池/队列空闲等待；无线程卡在 applet/am 服务。
    - 同步环仅为常规 `svc 0xb`（sleep）与 `0x18/0x17`。
  - 即：stage 12 下引擎帧循环照常跑，但渲染提交被状态逻辑关掉（画面保持黑）。下一个定位点：stage 12 对应的状态处理器（0x1e07b90 分发）与主链三个函数（0x22bba90/0x23e92ec/0x241d6f0）的语义；同时确认这些阶段是否本就由**系统 applet 显示画面**（我们的 applet HLE 是成功桩，不产生画面）。
  - pace=0 全程 `non-black` 仍为 0.0%：即便重放连续、无丢包（frames=6636, draws=24987），目标 1280x720 仍是全零。渲染黑屏与 stage 12 冻结是两个问题，需分别处理。

- **stage 12 帧线程卡死的直接原因（2026-11-26，已验证）**：
  - 新 300 s 轮（受控修复后，`?exp=23`）中 t4（tid=6）从 ~stage 12 起 `wait=0` 固定停在 `pc=0x24f9330..0x24f9334`（`0x24f9240` 的排他存储释放循环），draws/presents/clears 冻结在 25240/21836/16541；`[lk]` 采样显示 `x21=0`、`x23=0x160`、`lock=0x80000000`、`excl_val=0`。
  - `[lk] entry`：卡死的是 **cmd 0xc**（调用点 `0x2bef628`，`x2=[x20+0x28]`）；`[dsp2]`（stage 12）：`this=0xa8b3af88`、`x20=[this+0x1048]=0xa8b3a768` 非空，但 `s40=[x20+0x28]=0`，`s80/s176` 非空；guard `f600=[this+0x600]=0xa832ba28` 非零所以 cmd 0xc 未被跳过。
  - 因果：`x2=0` → 锁字地址 `0x160`（空页）→ acquire 的排他写把 `0x80000000` 写入空页，而 `nx_ld32` 对空页读返回 0 → 释放 CAS 期望 0、实际 `0x80000000`，永远失败。**这是运行时“空页读 0 / 写丢弃”语义与排他存储路径不一致**（排他写绕过了丢弃）。
  - 修复（已验证，2026-11-26）：`nx_excl_store` 对 `VA < NX_NULL_PAGE` 的地址同样按写丢弃执行（返回成功），并以前 24 条 `[nx0]` 日志显式记录空页排他写；`[wd]` 增加 `nx0=` 计数。空子对象 `s40=0` 本身作为 C3 待查项保留（谁应在 stage 11→12 置位 `[x20+0x28]`），不得静默忽略。
  - 验证（240 s，`?limit=240000&exp=23`，`/tmp/c3nullfix.log`）：门禁 `r3+r4` 2 passed；`[nx0]` 记录 `pc=0x24f92d0 v=0x80000000` / `pc=0x24f9334 v=0`（tid=1/6），`[wd] nx0` 单调增长（290→688）；stage 由 **12→13→0（新序列）**，`draws` 从冻结的 25240 恢复到 **47274+**、presents/clears 同步增长；guest 开始读 `save:/option.sav`、`save:/0/game_data.sav`、`save:/0/caption.sav`（存档探测，属新阶段行为）；无 unlifted/ABORT/fault，无 `[stall12]`。
  - 仍为黑屏（已验证）：重放侧 `target 1280x720 non-black 0.0% max 0`（至 frame 7323），新增两条缺口：`nvn-replay: unsupported texture format 0x32` 与 `no texture bound for texture_2d<f32> stage=1 ord=2 old=3`。这是 C3 的下一组待修项（纹理格式解码 + 绑定表）。

- **C3 后续：标题仍黑的三类缺口（2026-11-26，已验证）**：
  - 重放统计（240 s，`?exp=23`，`/tmp/c3replay.log`、`/tmp/c3replay2.log`）：stage 12 后每帧约 5.6 个 6 索引全屏四边形，`last` draw 为 `prog` 0x9892…/0x9898…（无纹理）；
    `texUploaded=7`、`texSkip` 1496–2481、`texUnbound` 1231–1682。
  - 纹理跳过**全部是深度格式**：`fmtSkip={"50":806,"52":690}`（十进制 → 0x32 depth16unorm / 0x34 depth32float，阴影/深度图被当采样纹理，`formatBinding` 无对应）。
  - 未绑定样本：`stage=1 ord=2 old=3`；plan 的 stage1 纹理 `old=1..4` 共 4 张，packet 的 tex 只有 `1:0`、`1:1` 两槽（另有 stage0 高索引槽）。引擎只绑定 2 张，或绑定/序数映射仍缺。
  - 程序缺口：manifest `misses=82`（vs/ps）→ `noProgram` 跳过 311 次 draw；`compileFailed/pipelineFailed=0`（不是编译失败，是变体不在 manifest）。
  - 结论：黑屏不是单一渲染 bug，而是 (a) 82 个 shader 变体缺失 → 标题 draw 被跳过；(b) 深度纹理采样未实现；(c) 部分纹理槽未绑定。按该顺序推进。

- **C2 缺失变体运行时抓取与离线翻译（2026-11-26，已验证）**：
  - shader ring（`nvnProgramSetShadersExt`，每槽 64 B）已带 `control`/`code` 地址；`botw-worker.js` 在 manifest miss 时读取 `control[:key_len]` 与 `code[:len]`，经 `postMessage` 交页面 `window.__nxShaderDump`，测试落盘 `/tmp/shdump.json`（82 条，control≈2 KB/条）。
  - 离线：由 dump 生成临时 inventory（`inventory.json` + `shaders.bin`）→ `tools/shader/translate_wgsl.py --keys ...` → `build/shader-cache`（manifest **9975→10017**）。
  - 结果：**42/82 翻译成功**；40 失败（`totk_xlate` 抛 `ArgumentOutOfRangeException`，待查控制块/特性）。已翻译键含标题路径（如 `7133fd77…`、`3d18ad12…`）。
  - 失败变体线索（2026-11-26，已验证）：以 `a0911ae2…` 为例，其 code（7680 B）是 inventory 项 `365a76a7…` 的 code（14848 B）的**精确前缀**，control 前 64 B 相同、但从 `0x6f8` 起有 13 字节差异（含 `size`/`len` 字段，`len`=7680 vs 14848）。失败集合为 vs 18 / ps 12 / cs 10，控制块长度大多 2001 B。推测：guest 使用了“截断变体”（control 声明更短的 code），translator 按控制块解析时越界；或 runtime 的 control/len 解析对该变体不匹配。下一轮需比对 guest 传入的 control 指针与 pool 内控制表条目。
  - 复跑（600 s，`/tmp/c2dump.log`）：已到达阶段的 manifest `misses=0`（此前同阶段的 82 miss 消失），无 `noProgram`/跳过；但该轮在系统高负载（TOTK 进程 245%、load≈15）下只到 **stage 11**，未及 stage 12，标题像素验证待安静环境重跑。
  - 注意：manifest/译文是游戏派生数据，只写 `build/shader-cache`（gitignore），不入库；入库的是抓取/转换代码。

- **深度纹理采样支持（2026-11-27，已验证）**：
  - `formatBinding` 将采样用的 `0x32 depth16unorm` 映射为 `r16`→`r16float`、`0x34 depth32float` 映射为新增 `f32r16`→`r16float`（`r32float` 不可过滤，`r16float` 可过滤且对阴影比较足够）；深度附件路径仍走 `depthFormat()`，不受影响。
  - 验证（360 s，`?limit=360000&exp=23`，`/tmp/c3depth.log`）：门禁 `r3+r4` 2 passed；重放 `textureSkips` **8666→0**、`textures` 5→10、`draws` 61971、stage 12→0，无 bind group/pipeline/upload 错误，`rtFail=1(fmt0x49)` 与本次无关。仍黑屏（`non-black 0.0%`）。
  - 剩余：`noProgram=216`（40 个变体缺译）与 `stage1 old3/4` 未绑定槽。

- **完整变体翻译实验（2026-11-27，收益未证实）**：40 个失败变体中，17 个的 code 是某 inventory 项 code 的前缀；用该 inventory 项的 control+完整 code、以 guest key 命名翻译（manifest 10017→10034）。在高负载轮（只到 stage 11）测得 `noProgram=287`、标题像素未变，收益未证实；23 个无 inventory 前缀对应，需更大窗口的运行时抓取或翻译器支持。
  - 23 个未匹配变体分类（2026-11-27，已验证）：**13 个 vs/ps 新变体**（code 头为 SBF magic `0x12345678`，inventory 无对应）+ **10 个 cs**，其中 **6 个 cs 的 code 全零**——即 runtime 的 pool-relative code 解析失败（未找到 SBF magic 时回落到低地址）。
  - 下一轮方向：miss 抓取改为“从 code 地址向后扫描到下一个 SBF magic”的更大窗口，并对翻译长度做区间尝试；修复 cs 的 code 解析；再跑 stage 6/7 的 `noProgram prog=… stages=[…]` 诊断（`nvn-replay.js`，已提交）定位剩余 program 缺哪一阶段。
  - 环境：2026-11-27 验证轮受主机负载限制（load>200，BOTW 原生版与 Spotlight），浏览器测试暂停，待安静窗口继续。

- **shader ring 顺序与 pipeline 兜底（2026-11-27，已验证）**：
  - `scanShaderRing` 之前在同一轮扫描内推进 `shaderSeqHigh`，而 ring 槽位按 `seq % cap` 索引、槽位序 ≠ 发布序；低 seq 槽排在高于它的槽之后时会被永久跳过。改为先收集 `seq > 上一轮 high` 的条目、按 seq 排序后处理，最后统一推进 high。
  - `maybeBuildPipeline` 加在途去重；新增每 2 s 的 `sweepPipelines()` 兜底：两端 key 都已编译但没有 pipeline 的 program 补建（针对此前观察到的 `stages=[vs=…(ok),ps=…(ok)] base=none`）。
  - 验证：门禁 r3+r4 2 passed；360 s 轮 stage 12→0、`textureSkips=0`、draws 64695。
  - 仍未解决（已验证现象）：最新一轮 `noProgram` 的 `noc` program 两个 key **都在 manifest 中但从未编译**；`shader-cache: miss` 与 dump 只含 cs，说明这些 graphics key 是 miss 但 `dumpMissedShader` 的地址/长度边界检查失败而未落盘、也未入队 → 下一轮需加 `shaderSeen`/`shaderQueue` 状态诊断。
  - 2 个新 vs 变体的 WGSL 被 Tint 拒绝：`textureSample* must only be called from uniform control flow`。**已修复（2026-11-27）**：按 `tools/shader/fix_wgsl.py` 的既有规则改写（`textureSample`→`textureSampleLevel(...,0f)`、`textureSampleCompare`→`textureSampleCompareLevel`；vertex stage 无导数，level 0 等价）。复跑 `compile failed=0`、`npdiag: no program is missing a pipeline`；改动在 `build/shader-cache`（游戏派生，不入库），工具已入库。
  - 6 个 cs 仍为全零 code（`[sk] unresolved data=0x1b200`；mempool `a+data` 无 SBF magic）；O_BUFFER-relative 回退实测无效，已回退，不作为修复保留。
  - 复跑环境：2026-11-27 02:22 的 600 s 轮（负载 18–32）到达 stage 11 但 `d40` 停在 2；**2026-11-27 02:35 的 420 s 轮（负载 12–26）到达 stage 12、`[d40x] 2 -> 6`、`[wd] st=12 d40=6`**，`compile failed=0`、`textureSkips=0`、draws 82454，但 `non-black` 仍 **0.0%**。
  - 剩余 `noProgram`（约 290）为**瞬态**：`noProgram prog=…` 每轮指向不同 program，120 s 的 npdiag 报告“no program is missing a pipeline”；即 draw 在对应 key/pipeline 就绪前被跳过，随后可渲染，不是永久缺口。
  - 标题黑屏的下一组怀疑点：未绑定纹理槽（`stage1 old=3/4`，packet 只绑 2 张）、`texture_depth_2d_array` 比较采样绑定（目前仅 dummy）、以及 uniform/纹理内容是否为零。

- **混合状态捕获与回放（2026-11-27，已实现）**：
  - 引擎通过 `nvnCommandBufferBindColorState`/`BindBlendState` 绑定混合（此前被 `classify()` 的 `Bind`→`K_VOID` 丢弃）。实测目标颜色状态字 `0x83ff`（8 个目标 blendEnable 全开），blend 字 `0x4860a1828`：src=5 `SRC_ALPHA`、dst=6 `ONE_MINUS_SRC_ALPHA`、eq=1 `ADD`（枚举取自参考 `nvn_mtl.m` 的 `bfac`/`bop`；默认 2=`ONE`/1=`ZERO`）。
  - 实现：C 侧每 CB 保存 color/blend 字并写入 draw packet（新字段，偏移经 `_nx_nvn_draw_color_state_off`/`_nx_nvn_draw_blend_state_off` 导出）；worker 解析；replay 的 `blendFor()` 逐目标映射为 WebGPU `GPUBlendState`，`colorCount/blend` 纳入 pipeline 签名。
  - 验证：门禁 2 passed；600 s 轮（stage 12→0、draws 160254、`textureSkips=0`）无 pipeline/bind/compile 错误；`non-black` 仍 **0.0%**。
  - **待验证假设（下一入口）**：黑屏可能不是“未混合”，而是**呈现目标选错**——replay 只 blit/探测每帧最后一个渲染目标组（`frameTarget = t0` 覆盖），若标题画在更早目标、最后一个组是黑色后处理/UI 目标，画布与 `non-black` 探针都只会看到黑色。下一步应跟踪 guest 实际 present 的交换链纹理（窗口纹理 id 512/513）并 blit 它，而不是“最后一个目标”。
  - 辅助诊断（已随本轮提交）：`[texd]`（上传纹理非零比例；标题 0x3d 纹理 5.6% 非零、多处目标 0.0%）、`[drawd]`（UI 四边形顶点/索引正常，但首个 UB 48 B 全零）。

- **呈现纹理捕获（2026-11-27，诊断已验证）**：实现 `nvnWindowPresentTexture`/`nvnQueuePresentTexture` 的窗口交换链解析（`O_WINDOW` 的 textures 数组 → `O_TEXTURE` 的 storage/尺寸，导出 `nx_nvn_present_storage_{lo,hi}`/`w`/`h`），replay 按 storage 查找对应纹理并优先 blit（无匹配则回退到最后一个目标组）。
  - 实测（600 s，`/tmp/c3pres.log`）：两个交换链槽 `0x111cf020/0x111cf100` 都指向 storage **`0x111cc0c0`**、对象尺寸 **0×0**；replay 的 `store` 中**没有**该 storage —— 日志 `[pres] no replayed texture for presented storage 111cc0c0`。即 **guest present 的纹理不是 replay 渲染过的任何目标**。
  - 推论（待验证）：窗口交换链纹理经注册表（id 512/513、fmt 0x3d）建模，但其 guest storage/尺寸与 `O_TEXTURE` 字段不一致（对象 i0/i1=0），或 guest 通过尚未捕获的路径（直接渲染到窗口纹理/拷贝）写入。下一步需对齐窗口纹理身份与 storage，并确认绘制包的 `rtsnap` 是否包含它；否则标题可能被写入一个 replay 从未看到的目标。
  - 本轮其余验证：stage 12→0、`d40 2→6`、draws 131935、textureSkips=0、0 pipeline/bind/frame/upload 错误；`non-black` 仍 0.0%。
  - **身份不一致（2026-11-27，已验证）**：纹理注册表里窗口纹理 **id 512/513 → guest `0xa064c000`、1280×720、fmt 0x3d**（replay 已上传该纹理，见 `[texd]`）；而窗口 builder 的 textures 数组（对象 `0x111cf020/0x111cf100`）按 `pool->a + t->b` 解析得到 `0x111cd000/0x111ce000`，replay 的 store 中没有这两个 storage。即“窗口 builder 传入的纹理对象”和“引擎实际注册/渲染的窗口纹理”不是同一身份。
  - 下一步：确认引擎实际渲染/呈现的是哪个纹理（绘制包 `rtsnap` 的 serial 与 512/513 的对应），并解释窗口 builder 纹理对象为何指向另一个 pool；在此之前 present blit 仍回退到最后一个目标组。
  - 尝试（2026-11-27，未验证）：按 `O_TEXTURE` 指针查注册表失败（窗口 builder 的对象不是注册快照里的对象），遂增加“窗口池纹理”回退——注册表中唯一的 1280×720 `fmt 0x3d` 纹理即交换链（`0xa064c000`）。随后 600 s 轮停在 stage 11（未触发 present），该回退与 present blit 的效果**尚未验证**；需一轮到达 stage 12 的运行确认 `[pres] storage=0xa064c000` 与画布内容。
  - 另：stage 11 装载完成（`d40 2→6`）存在时序波动——同一负载下有的轮次 ~300–500 s 完成，有的 600 s 仍停在 2（`/tmp/c3pres4.log`，frames 538k）；标题验证需兼顾这一点。
  - **验证成功（2026-11-27 08:28，900 s 轮 `/tmp/c3pres900.log`）**：`[pres] storage=0xa064c000 1280x720`（两个交换链槽）；**无** `[pres] no replayed texture`（blit 确实找到并采样了交换链纹理）；stage 12→0（st=0 持续 426 个采样 ≈21 min）、`d40 2→6`、draws 327291、textureSkips=0、0 pipeline/bind/frame/upload 错误。
  - **结论（已验证）**：呈现目标已正确指向 guest 的交换链纹理，但该纹理**全黑**（截图采样像素全 `(0,0,0)`）⇒ 黑屏不再是“replay 选错目标”，而是 guest 没有把标题内容画进交换链；且 `st=0` 长驻 ~21 min 表明装载完成后引擎停在/循环在黑色序列里。下一步回到 guest 侧：st=0 的流程/场景/ applet 生产链（A17 上游）。

- **st=0 长驻的 guest 状态（2026-11-27，已验证）**：
  - `[stall0]`（st==0 && d40==6 持续 60 s）：主线程在 `0x23a03d0`（job 管理器）等待，绝大多数 worker 在其 cond/mutex 上空闲；app/序列步进机计数停在 `appcnt=11`、`seqcnt=101`；仅 t5（`0x22816f8`）与 t30（`0x29ec628`）活跃。
  - `[jto]` 转储 flow 分发表（`0x36112c4 + state*4`）：**st=0 → `0x1e07bf0`**（st=4→`0x1e07e0c`、st=11→`0x1e07f2c`、st=12→`0x1e08148`）。
  - `0x1e07bf0` 读 `[scene+0x2a8]`；若为 0 走 `0x1e08a98`（未就绪）。`[ap]` 实测：boot 时 `[sc+0x2a8]=0xb3ea3ca0`、`[sc+0x2a0]=0`；装载完成后二者互换为 `+0x2a0=0xb3ea3ca0`、`+0x2a8=0` —— 序列对象被移到 `+0x2a0`，而 `+0x2a8`（下一序列对象）无人生产，因此 st=0 永远走未就绪分支。
  - 下一步：定位应为标题序列写入 `[scene+0x2a8]` 的生产者（结合 `0x1e205dc` 的既有记录、BootUp 场景管理器与 applet 会话），确认标题序列为何未启动。
  - **序列层证据（2026-11-27，已验证）**：
    - `[s2a]` 写者链：boot（st=0）`0x1e205dc` 写 `[sc+0x2a8]=0xb3ea3ca0`；st=11 `0x1e0ff58` 把它移到 `+0x2a0`；st=13 `0x1e0829c`（`fn 0x1e0824c`）清空 `+0x2a8` 并回 0。
    - `[s2c]`：安装器 `0x1e20250` 全程只调用一次 —— `lr=0x1e0b54c x0=0xb3ea3ca0 x1=0x3684baf("OpenWorldStage_Custom") x2=0x15`，来自事件处理器 `fn e0b330` → `0x1e27ed0`（尾调用）。即 boot 时收到 `-99` 事件后安装 OpenWorldStage 序列。
    - st=12 处理器 `0x1e08148`：取 `[sc+0x2a8]` 序列对象 → `vt[+0x20]`（序列步进），并传入 `[sc+0x8c9]`；st=13 结束后清对象并回 0，此后不再有安装调用。
  - 下一步（唯一入口）：跟踪序列对象 `0xb3ea3ca0` 的 `vt[+0x20]` 步进函数（记录其内部状态/何时完成），确认序列是否在“装载完成”后直接结束而未进入标题渲染；以及谁应再次触发 `-99`/安装下一序列。
  - **序列步进已解析（2026-11-27，已验证）**：`[sq]` 在 st=12 处理器入口记录 `seq=0xb3ea3ca0 vt=0x3b6c078 step=0x1e27e20 s8c9=1`。`0x1e27e20` 的 lifted 实现是 **`x0=0; return;`**（基类桩），即该序列对象的 `vt[+0x20]` 返回 0；st=12 处理器用返回值做 `1<<r & 0x2a` 等位测试后继续执行，随后 st=13 处理器（`0x1e0824c`）清 `[sc+0x2a8]` 并回 0。
  - 推论（待验证）：`+0x2a8` 上的对象是“序列播放器/基类”，其步进桩返回 0；标题是否由该序列的其它虚方法（`vt+0x30` 等）或另一个对象驱动，需要对照 `0x3b6c078` vtable 的其它槽与 st=12 处理器后的分支。
  - **`-99` 场景请求的来源（2026-11-27，已验证）**：`[evt] w0=0xffffff9d w1=0x1 lr=0x1df2da4 st=0 tid=1` —— 事件由序列 tick `fn 0x1df2bb0`（`0x1df2a00..0x1df2e50` 家族，vtable `0x3b6b698`）发出，正是它在 boot 时安装 OpenWorldStage_Custom；该 tick 在 `seqcnt=101` 后停止，与 app 步进 `0x1df2f00`（`appcnt=11`）一致。
  - 下一步（唯一入口）：定位 app 步进/序列 tick 在 boot 序列结束后为何停止（帧循环分支、app 状态机），以及什么应重新启动它进入标题序列。
  - **applet 会话线索（2026-11-27，静态+已验证）**：app 步进 `0x1df2f00` 的调用方之一是 **applet 更新 `fn 0x1df20b0`**（位于 vtable `0x3b6b638`；`make_dispatch.py` 的 `[av]` 探针正是 applet update 变体），调用链为 applet 更新 → app 步进 → 序列 tick `0x1df2bb0` → `-99` 场景请求 → 安装 OpenWorldStage_Custom。而当前 `appletOE:proxy`/`applet*` 的 IPC 处理是**通用成功桩**（`ipc.c::applet_stub`：每条命令成功并返回假对象；`applet_handler` 建两个代理会话），不实现 applet 场景协议。序列 tick/app 步进在 boot 后停止（`appcnt=11`、`seqcnt=101`）与 applet 更新路径停止一致 ⇒ 标题很可能依赖 applet 会话的实际驱动（计划此前的怀疑得到强化）。
  - **修正（2026-11-27，已验证）**：运行时探针显示 `0x1df20b0` **整轮从未被调用**（vtable `0x3b6b638` 的该项只是表内容）；app 步进 `0x1df2f00` 实际由序列 tick 自身（`0x1df2e44`）与 `0x1df29a0` 调用，tick 自驱动 boot 序列并在结束（`seqcnt=101`）后停止。applet 更新假设作废。

  - 下一步（新的唯一入口）：核对 `appletOE` 实际收到的命令序列（`[ipc]`/`[dbg]` 已有日志）与游戏期望的 applet 事件，判断 OpenWorldStage 是否本应作为 applet 场景被驱动；据此决定是补齐 applet 会话语义，还是另找序列重启点。
  - **修正（2026-11-27，已验证）**：所有运行中 **没有任何 `appletOE`/`applet` IPC 流量** —— 系统 applet 假设不成立；`0x1df20b0` 是引擎内部对象的 update 方法。
  - **标题 demo 请求（2026-11-27，已验证）**：`-99` 事件前，序列 tick（`0x1df2bb0`）调用场景请求 `0x1e200d0`，参数字符串为 **"Demo102_0"**（`0x36c1041`；另有空串 `0x3711714` 与 vtable `0x3a6e6c0`），随后以 `w1=1` 发 `-99` 给 `0x1e0b330` 安装 OpenWorldStage_Custom。即 boot 时引擎已在请求**标题 demo（Demo102_0）**，与随后装载 Title 资源一致。
  - 下一步：确认 `0x1e200d0` 对 "Demo102_0" 的请求如何被消费（请求对象/场景对象字段），以及标题 demo 的播放为何没有发生（序列在装载完成即结束/回 0）。
  - **demo 数据未加载（2026-11-27，已验证）**：900 s 运行中 `[fs]` 打开并读取了 `content:/Pack/Title.pack`、`TitleBG.pack`、`TitleBG_USen.pack`（tid 10/12 各一份），但**没有任何 "Demo" 文件被打开**；结合此前“真实场景（Title/Field）的 program 从未创建”，说明 `Demo102_0` 请求只被登记，demo/标题场景的启动与数据加载没有发生。
  - 下一步：跟踪 `0x1e200d0` 请求对象在 `0x1e0b330` 安装序列前后被写入哪个字段、由谁消费（scene manager/demo player），以及为何 Title 资源已装载却没有创建场景/着色器。
  - **此前请求槽解释作废/修正（2026-11-28）**：`0x3c9ed98` 是保存 SafeString 缓冲区指针的全局槽；其读值 `0x3c9eda4` 指向字节串 `"Demo102_0"`。它不是场景管理器，也不是 `0x1e10470` 的 gate。静态跟踪显示 `0x1e200d0` 把输入请求字符串复制到该全局缓冲区；`vt+0x18` 属输入 SafeString 对象的方法调用，不足以推出它把请求交给该槽所指的对象。此前关于“全局场景管理器 / 请求字段 +0x3c/+0x40”的静态结论无效，应撤回。后续需沿 `[0x3c9ed98]` 指针读写和清名路径追踪真实消费者/创建行为。
  - **请求全局槽的实测（2026-11-27，已验证）**：`[mg] mgr=0x3c9eda4: 0x5f3230316f6d6544 0x30 ...` ⇒ `[0x3c9ed98]` 指向字符串 **"Demo102_0"**（`0x3c9eda4`）；这里只能证明内容字符串，不能据此命名为管理器。
  - **消费者（静态）**：读取 `[0x3c9e000+0xd98]` 的函数有 `0x1defe80`、`0x1df07bc`、`0x1e0096c`、`0x1e00b70`、`0x1e105dc`、`0x1e1d0bc`（另有写入者 `0x1e200d0`）；其中 `0x1e00xxx` 属 flow 状态处理家族。下一步：逐个确认这些消费者在运行中是否执行、如何用该名字启动 demo/场景。
  - **消费者实测（2026-11-27，`[csm]` 每函数独立配额，已验证）**：
    - `0x1e1d0bc`：st=0 持续轮询（唯一在 boot 后运行的消费者）；
    - `0x1e0096c`（←`0x1e00964`）与 `0x1e00b70`（←`0x1e009a4`）：**仅在 st=12 运行一次**；`0x1e00b74` 读取 `[x9+0x3480]`（请求名指针）后于 `0x1e00b7c` 执行 `nx_st8(ptr, 0)`——**把请求字符串首字节清 0（标记已消费）**，再跳 `0x1e01124`（写 `[x24+0x480]` 状态、调用 `0x3127fc0` 后继续）；
    - `0x1defe80`、`0x1df07bc`、`0x1e105dc`：整轮**未运行**。
  - 推论（待验证）：`Demo102_0` 在 st=12 被“消费”掉（清名），但没有后续创建 demo/场景的路径执行；标题 demo 的启动应在 `0x1e0096c/0x1e00b70` 的清名之前或 `0x1e01124` 之后的分支，需继续跟踪 `0x1e00c48` 与状态 `[x24+0x480]`。
  - **子状态实测（2026-11-27，已验证）**：`[0x3c9f480]` 是一台子状态机，st=12 时按 **0→1→2→3→4→5→6** 推进（`[cst]` 记录 store 的旧/新值）；在 **6** 时消费者 `0x1e00b70` 运行、清请求名，随后 flow 回 0。消费后的分支 `0x1e00c48`：若 `x19`（场景对象）非空则调用其 `vt[+0x10]`，按返回值 bit0 与 `[x19+0x3a8]` 决定是否写 `[x19+0xa26]`；随后 `0x1e00c78` 按 `x20` bit0 跳 `0x1e01118`。
  - 下一步：确认 `0x1e00c78`/`0x1e01118` 与场景对象 `vt[+0x10]`/`+0x3a8` 的语义，定位 demo/标题场景的创建点。
  - **安装器守卫（2026-11-27，静态已验证）**：包装 `0x1e27ed0` 先读 `[0x3c9f4c0]`，再读 `[mgr+0x2a8]`；非零则跳过安装（`0x1e27f10`），为零才继续。boot 时为零 → 安装一次；st=13 处理器清空 `[scene+0x2a8]` 后守卫已放开，**但整轮没有任何调用者再次进入安装器**。⇒ 缺口在“谁应在装载完成后再次发起场景请求/安装”，而不是安装器本身拒绝。
  - 下一步：找 boot 之外应调用 `0x1e27ed0`（或发 `-99`）的一方（序列 tick 在 boot 后停止；`0x1defe80`/`0x1df07bc`/`0x1e105dc` 未运行），确认标题序列的重启点。
  - **序列子状态时间线（2026-11-27，已验证）**：给 `[wd]` 增加 `s328/s330/req/f348`（`[0x3c9f328]` 状态、`[0x3c9f32c]` 步进、`[0x3be6330]` 请求名指针、`[0x3c9f348]` 标志）后，900 s 轮显示：
    - 子状态只在 **boot 的前 101 个 tick 内**推进（`seq` 0→0x64、`state` 0→0xb），到 watchdog（3 s 粒度）首采样时已回到 **0**；`s330`（`[0x3c9f32c]`）在 flow 阶段始终为 1（该字段后续另义）。
    - 请求名指针 `req=0x36c1041`（"Demo102_0"）**全程保持**（消费只清字符串首字节，不清指针）；`f348` 在 watchdog 中恒 0（`[tk]` 最后一 tick 曾为 1）。
    - flow 独立推进 4→5→6→7→11→12（`d40=6`）→0 并稳定；`st=0` 时 `s328=0`。
  - 结论（有证据的假设）：boot 的“序列子状态机”与 flow 阶段机是两台独立机器；子状态机在 boot 内完成并复位，标题 demo 请求被留在全局指针里，但没有任何消费者在 flow 回到 0 后再启动它。
  - **请求消费者实测（2026-11-27，已验证）**：静态扫描显示**唯一** flow 侧读取请求指针 `[0x3be6000+0x330]` 的函数是 `fn 0x1e4cab4`（读请求名 → 取管理器/对象，像是“请求→场景/demo 启动”）。运行时整轮 900 s 探针显示 **`0x1e4cab4` 及其两个包装 `0x1e4ca98/0x1e4caa0` 从未运行**；运行时 vtable 扫描（0x3b00000–0x3d30000）对这三个地址 **found=0**（不是 vtable 方法）。
  - st=0 未就绪路径 `0x1e08a98`：清 `[scene+0x8ca]` 等，取 `[scene+0x480]`（vtable 调用 `vt+0x10`）并在非空时写 `[scene+0x488]`——场景切换对象为空，与消费者未运行一致。
  - 旧 `[sc2]` 探针数据：委托链 `0x1e479e0` 在 **st=3、tid=36（装载 worker）** 运行（`x1=0x1e12210, x2=0x1e479e0, lr=0x1e479fc`），说明消费者属于 A17 同一条未返回的委托家族（`0x1e47a10→0x1e479e0→0x1e17110→0x1e12210`）。
  - **触发链批量扫描（2026-11-27，已验证）**：静态上溯显示消费者链为 `0x1e4cab4 ← 0x1e4ca98/0x1e4caa0 ← 0x1e4ca80 ← 0x1e4ca64/0x1e4ca7c ← 0x1e4ca30 ← 场景函数 0x1e2c570/0x1e2ef50/0x1e33e28 ← 各自的成对小包装（0x1e2c4f8/0x1e2c544、0x1e2ef3c/0x1e2ef48、0x1e33e18/0x1e33e20）`。运行时：240 s 内 `[chn]` 对这 6 个入口 **0 次执行**；宽范围数据扫描（`0x3800000–0x3e00000`，14 个地址）**found=0** ⇒ 触发指针不在静态表/主 vtable 窗口，应为堆上对象/闭包中的函数指针（运行期构造）。
  - 下一步：在场景请求对象（`0x1e200d0` 的请求体、vtable `0x3a6e6c0`）或其响应链上做运行期构造点跟踪，或对堆上函数指针做定向扫描（仅扫描含 `0x1e2c4f8/0x1e2ef3c/0x1e33e18` 的对象）。
  - **构造点负结果（2026-11-27，已验证）**：在 `nx_watch_store` 中对 8 个链入口（`0x1e2c4f8/544`、`0x1e2ef3c/48`、`0x1e33e18/20`、`0x1e4ca30`、`0x1e4ca80`）加 64 位存储监视，900 s（到达 stage 12→0）内 `[wsv]=0`。结合静态表扫描（0x3b0–0x3d3、0x380–0x3e0 均 found=0）⇒ 触发指针**既不在已扫描的静态数据段，也不经 guest 的 64 位存储写入**；只可能来自：加载期重定位填充到未扫描区段（如别名区/其它基址）、或经宿主 memcpy 快路径写入的堆对象。
  - 下一步：按 4 KB 页对 guest 堆做定向扫描（只匹配 8 个链入口值，命中即打印页基址与上下文），或对照参考实现（MacNativeGames nvn_mtl.m/hle_nvn.c）的“请求→场景启动”闭包构造路径。
  - **A/B 两路结论（2026-11-27，已验证）**：
    - A（扫描）：`nx_watch_store` 64 位存储监视 `[wsv]=0`；main 模块全镜像扫描（`0x1000000–0x3e10000`，14 地址）`found=0`；≤4 KB 宿主 memcpy/memmove 快路径区间扫描 `[cp]=0`。⇒ 这 8/14 个链入口指针**从未在任何可见 guest 内存中被写入或构造**：不是“指针藏在未扫描处”，而是**构造闭包/对象的代码路径本身从未执行**。
    - B（参考实现）：MacNativeGames 仅在堆注释中提到 “OpenWorldStage”，`nvn_mtl.m`/`hle_nvn.c` 不为“请求→场景启动闭包”做特殊处理（那是游戏自身代码）⇒ 差异在 guest 侧的执行/HLE 行为，而非参考实现有额外路径。
    - 旁证：`nvnCommandBufferCallCommands` 被 guest 调用（`x0=0x111cf3e0 x1=1 x2=0xa24e8a40`），HLE 目前 no-op；绘制在录制时已捕获，但其对场景启动逻辑的影响需单独评估。
  - 下一步（唯一入口）：定位“应构造该闭包/响应对象”的**构造者代码路径**（不是指针），沿请求响应链（`0x1e200d0` 的 delegate、A17 委托链的续行）确认它为何不执行。








- **重要发现：`?exp=1` 旧实验 hack 一直在推动装载状态机（2026-11-23 01:35）**：
  - 宽日志过滤（`^\[`）暴露出本轮 `?exp=1` 下实际触发了：`[hack] tb gate 0 -> 0x400`、`[hack4] simulate load complete: d800+0x40 3->6`、`[hack2] force state 4 -> 5`、`[hack3] ... s8c9 1->0`。
  - 这些 hack（位于 `overrides.c`，由 `nx_experiments_on` 控制）会：清 `scene+0x8c9`、把舞台状态 4..9 强行 +1、把 `d800+0x40` 从 3 写成 6、把 tile gate 写成 0x400。
  - 由于 `[d40x]` 是轮询式探针（比较上次值），hack4 的直接写也会被记为 `[d40x] ... 3 -> 6`——**此前“state 4/5 的 3→6”很可能是 hack，而非 guest 自然完成**。只有 state 11 的 `2 -> 6` 不是 hack4 能产生的值（hack4 仅改 3），但它仍可能受 hack2/hack3 推动。
  - 结论：近期关于“装载完成”的所有推断需重新在**无 exp（hack 关闭）**下验证。已启动对照轮 `?limit=230000&pace=0`（无 exp）：观察是否仍能从 state 4 推进、state 11 是否自然写 6、以及最终停在哪。

- **对照实验结论：hack 制造了“完成”，真实卡点在 state 4（2026-11-23 01:05）**：
  - 无 exp 对照轮（`?limit=230000&pace=0`，hack 全关）：`[req] w0=-99` 在 ~72 s 正常出现；此后 12 s 以上 `[d40x]` 无任何变化，`[wd] st=4 d40=3 s8c9=1` 持续，draws/presents/clears 正常增长。
  - 即 **guest 自己不会把 `d800+0x40` 从 3 写成 6**；此前所有 `3 -> 6`（state 4/5）均为 `[hack4]` 直接写入，`state 4→5→…→11→12` 的推进也依赖 `[hack2]/[hack3]/[hack]`。
  - 因此需要作废“标题装载自然完成/推进到 stage 12”的结论（保留现象记录），并把调查重置到：**state 4 的装载完成（3→6）为什么没有产生**。
  - 下一步：把 stall 触发扩展到 `st==4 && d40==3` 持续 ~60 s（dump 线程栈+同步环），并把 `[wait]` 的 gate 放宽到 stage 4..12，在**无 exp** 环境下分析 state 4 装载等待链。

- **修正（2026-11-23 01:40）：此前“标题装载自然完成、推进到 stage 12”的结论作废**：
  - 原因见上一条对照实验：`?exp=1` 的 `[hack4]` 直接把 `d800+0x40` 由 3 写成 6，`[hack2]/[hack3]/[hack]` 强行推进舞台状态/清场景门/抬瓦片门。无 exp 时 guest 停在 **state 4、d40=3**。所有“完成→stage 12→黑屏”的现象均保留为“hack 下行为记录”，不再作为验收证据。
  - **无 exp 下 state 4 的线程现场（`[stall4]`，stage 4 持续 60 s）**：
    - 主线程：`0x1500fc0(装载步骤) ← 0x139c7c0 ← 0x14a4598`；同步环显示主线程在反复 `svc 0x1d` 广播 `0x1486c408/0x1496d408`（即之前定位的两个装载 Job worker 的 cond），属于正常装载 Job 轮询。
    - `t4` 线程活跃（非池空闲）：`0x1d314c0 ← 0x1381e30 ← 0x14edf60 ← 0x198ead0 ← sdk`；其余 worker 空闲；t30 仍在 `0x29eae34`。
  - 结论：state 4 下装载 Job 在跑、worker 有活跃线程，但**装载完成（`d8+0x40=6`）从未产生**；真正的缺口在这条装载链的完成条件（瓦片/资源生产者或流程状态机），而非 Job 调度本身。
  - 下一步（按优先级）：
    1. 解析 `0x1500fc0`（装载步骤等待点）与 `0x1d314c0/0x198ead0`（t4 实际工作，疑似瓦片/资源生产）语义。
    2. 记录 flow 对象状态字节 `[0x1131b520+0x200]` 与 tile gate `[0x3cc4a40]+0xd0`（已在 `[wd]` 加 gate），确认它们是否停在等待态。
    3. 在无 hack 前提下单独启用“瓦片门”实验，验证抬高 `+0xd0` 是否能让 guest 自己写 6（从而把 A17 收敛为唯一门）。

- **隔离实验设计：exp=2 只抬瓦片门（2026-11-23 01:45）**：
  - 为避免旧 hack 污染，调整 `nx_set_experiments` 语义：worker 传入 URL 的 `exp` 数值；`overrides.c` 中 `hack/hack2/hack3/hack4` 全部改为仅在 `nx_experiments_on == 1` 生效。
  - 新增 `exp=2`：仅当 `st==4 && d40==3` 持续 60 s（state-4 卡死）时，把瓦片门 `[0x3cc4a40]+0xd0` 从当前值写为 0x400（模拟门到达 0x200 以上），**不触碰舞台状态和 d40**。
  - 判定标准：若随后 `[d40x]` 出现 `3 -> 6`，说明瓦片门是 state 4 装载完成的唯一前置；若仍无变化，则装载完成链还有其它缺口（接着看 t4 线程与 0x1500fc0/0x22bc430 这条链）。
  - `[wd]` 已加入 `gate=%u`（即 `[0x3cc4a40]+0xd0`）便于观察实验前后的门值。

- **隔离实验实跑结果（exp=2，2026-11-23 01:55）**：
  - `[exptb] raise tile gate 0 -> 0x400` 在 state 4 卡死 60 s 时触发；随后 `[wd]` 持续显示 `gate=1024`（未被回落），但 `[d40x]` 只有初始 `0xffffffff -> 0x3`，直到 260 s 结束**再未变化**（d40 恒为 3）。
  - 该轮 guest 在 state 4 持续绘制（draws 1.5 万、presents 4 万、clears 4.4 万，重放 frames=14891），即**装载画面在持续画，装载逻辑本身不完成**。
  - 结论：**抬高瓦片门（[0x3cc4a40]+0xd0≥0x200）既不是充分条件，也不能单独推动 state-4 的装载完成**；A17 的瓦片门只是装载链中的一个条件。
  - 下一步调查主线：`0x1500fc0`（主线程装载步骤，调用 `0x22bc430` 虚分发）与 t4 线程链 `0x1d314c0 ← 0x1381e30 ← 0x14edf60 ← 0x198ead0`（疑似瓦片/资源生产）——弄清它们等待的完成条件与信号来源；同时检查 `0x1131b520` flow 对象状态字节 `+0x200` 是否停在等待态。
  - 方法论提醒：后续所有装载结论必须在 **exp=0/exp=2**（不启用旧 hack）下取得；`exp=1` 仅用于历史对照。

- **修正（2026-11-23 02:10）：场景事件并未卡死，卡点在装载 tick/状态机**
  - 新增 SVC 0x35 探针 `[sig]`（`addr ∈ 0xa0..–0xb0..`）：实测 `addr=0xa06e35d8 type=1 val=1 count=-1 lr=0x4324bc0` 被 **tid 6/7/1 反复调用**，即 `SignalLightEvent` 内部 svc 一直在发信号；此前“从未 signal”是 `[lev]` 探针的 128 事件配额/去重造成的假象（作废）。
  - `[wd]` 新增 flow 状态字节 `f200=[0x1131b520+0x200]`：boot 期间 4 → 7 → 9，进入 state 4 后 **恒定 9**。
  - flow 状态 9 的处理器 = `0x1e3a3dc`：取 `[flow+520]` 的对象，调用 **装载 tick `0x1dfd8b0`**（stage loader 子系统），随后检查 `[[flow+520]+156]` 决定是否切换。因此当前真正的停顿在 **`0x1dfd8b0` 的装载机内部**（它维持 stage=4/d40=3），不是任何 LightEvent 等待。
  - 下一步：对 `0x1dfd8b0` 内的 stage 子状态与关键字段加只读探针（它读取 0x3c9f000 区全局），沿用“先证据后语义”的约束。

- **state-9 装载对象状态探测（2026-11-23 02:25）**：
  - `[wd]` 新增 `ldr=[flow+0x208]`、`l9c=[ldr+0x9c]`：场景初始化后 `ldr=0xb3ea2e40`；**`l9c` 恒为 2**（boot 后、f200=7/9、进入 state 4/d40=3 全程不变）。
  - state-9 处理器的判定为 `ld32(ldr+0x9c) - 1 < 0`（即 l9c==0）才走切换分支 `0x1e3a4d8`；`l9c=2` 表示“装载仍在进行”。因此卡点可收敛为：**装载对象 `0xb3ea2e40` 的 +0x9c 状态停在 2，未推进到 0**。
  - 下一步：把 `[ev]` 写监视挂到 `ldr+0x9c`（watchdog 中自动设置），捕捉写入者与值；再据此判断是“生产者未写”还是“写错值/被覆盖”。

- **装载状态 `+0x9c` 无写入者（2026-11-23 02:35）**：
  - 把 `[ev]` 写监视挂到 `ldr+0x9c`（`0xb3ea2edc`）后，30 s 窗口内**没有任何普通 store 写入**（日志中唯一的 `[ev]` 是 applet 请求探针，不是 store 钩子）。`l9c` 从场景初始化到 state 4 结束恒为 2。
  - 结论：该状态是**对象构造时写入的初值 2，装载 tick 从未推进它**。state-9 处理器需要 `l9c==0` 才切换，因此流程永久停在 state 9/舞台 4。
  - 下一步候选：
    1. 静态定位 `ldr` 对象的构造与 `+0x9c` 语义（可能是“数据就绪阶段”；构造处写入 2 = “等待数据”）。
    2. 查装载 tick `0x1dfd8b0` 内部何处应把状态推进到 0（可能依赖瓦片/资源生产者的信号未被产生）。
    3. 若定位到缺失的生产者回调，再决定是实现该 HLE/回调还是修正装载条件，而不是继续用实验强行改状态。

- **装载对象类型已还原（2026-11-23 02:45）**：
  - `[ldr]` 转储：`ldr=0xb3ea2e40`，首字段 **vtable=`0x3b6d670`**（静态 .data），字段：`+8=0xb3ea2f10`（自身子指针）、`+0x10=0xb3ea3040`（flow 同区）、`+0x18=0x3b80ef8`（数据表）、`+0x28/+0x38/+0x48` 为两枚 1.0f（`0x3f80000000000000`）、`+0x58=0x3f800000`。
  - vtable 方法位于 `0x1e4dd30..0x1e4e540`（`0x1e4dd30` 直接返回 1；`0x1e4dd40/0x1e4ddc0/0x1e4de90/0x1e4df60/0x1e4e3e0/0x1e4e540` 等为较大方法）。扫描这些方法**没有直接 `+0x9c` 写入**，说明状态 2 由构造流程写入，推进 0 的写入者要么在未识别的方法（经基址+偏移计算），要么是外部生产者（装载 tick/回调）。
  - 下一步：沿 vtable 方法中访问 `+0x208/+0x210` 子对象的路径（`0xb3ea2f10/0xb3ea3040`）继续追踪谁负责把 `+0x9c` 从 2 推进到 0；必要时对 `ldr+0x9c` 用写监视 + 断点式探针（在疑似写入函数入口记录 this 是否等于 ldr）。

- **待验证假设：初始装载在等异步 I/O/资源完成回调（2026-11-23 02:50）**：
  - state 4 前 fs 计数停在 fo=30/fr=19/fb≈208 MB，随后装载 tick 一直把状态保持在 2。fs 路径（`fsrom_handler` 的 `IStorage::Read` 等）是**同步**实现；如果客户端使用带完成事件/异步回调的读取，我们可能只返回数据而没有触发完成通知。
  - 行动项（按顺序，只读优先）：
    1. 统计 state 4 期间是否有 fs 命令被拒绝/未识别（`[fs]`/`[ipc]` 日志 + cmd 号），确认没有“静默成功”的异步读取。
    2. 在 `fsrom_handler` 增加命令号与事件参数的只读记录，确认是否存在异步读/事件等待。
    3. 若确认缺失，按 Horizon 语义补上完成通知（或正确返回不支持），再复测 state-4 是否推进。
  - 同时保留主线：沿 loader 的 `+0x208/+0x210` 子对象与 vtable 方法追踪 `+0x9c` 的“推进到 0”路径。

- **另一候选假设：state 4 并非死锁而是极慢（2026-11-23 02:55）**：
  - 最近两轮日志显示 fs 读取是**同步并成功完成**的（`[fs] bigread ... lr=0x22495a8` 多次、包括 147 MB 级单次读取），`save:/...` MISS 属正常首启探测；state 4 期间仍有大量绘制（loading 画面在动）。因此“异步 I/O 未完成”假设证据不足。
  - 备选解释：初始装载在把 208 MB 数据解压/初始化，wasm 下可能非常慢（`l9c=2`=进行中），而非永久卡死。
  - 判定实验（下一步）：长轮 `?limit=900000&pace=0`（约 15 分钟 guest），以 1/s 观察 `[wd] st/d40/l9c`：
    - 若 d40 变为 6 / l9c 变为 0 → 只是慢，记录耗时并优化；
    - 若 900 s 仍不变 → 确认为死锁，回到 `+0x9c` 写入者与装载 tick 内部状态定位。
  - 同时保留只读探针（无需构建）：`[wd]` 已含 st/d40/l9c/f200/gate/draws/presents/clears。

- **900 s 判定：确认死锁（2026-11-23 02:05）**：
  - `?limit=900000&pace=0` 全程：`[d40x]` 仅有初始 `0xffffffff -> 0x3`；`[wd]` 到最后仍为 `st=4 d40=3 f200=9 l9c=2 gate=0`（900 s 无变化）。期间 guest 持续绘制 loading 画面（draws≈3.16 万、presents≈7.3 万、clears≈9.4 万），最终 `status frames=744408`。
  - 结论（已验证）：**state 4 是死锁而非慢装载**；装载对象 `0xb3ea2e40` 的状态 `+0x9c` 停在 2，且没有任何写入者把它推进到 0。
  - 下一步（死锁分支）：新建探针转储 loader 的 tick 上下文子对象 `[ldr+8]`（`0xb3ea2f10`）与 `[ldr+0x10]`（`0xb3ea3040`）的字段，对照装载 tick `0x1dfd8b0` 读取的偏移，找出“本应推进状态”的那条路径缺失在哪里。

- **装载对象与 tick 上下文的结构还原（2026-11-23 02:10）**：
  - `[ldr]` 转储（本轮 `ldr=0xb3ea2e40`）：
    - `+0x00` vtable `0x3b6d670`；`+0x08=0xb3ea2f10`（子对象 A）；`+0x10=0xb3ea3040`（子对象 B = 装载 tick 上下文）；`+0x18=0x3b80ef8`；
    - 子对象 A（`0xb3ea2f10`）vt=`0x3bb3cf8`，`+8=0x1131b3f0`（flow 邻域）、`+0x10=0xb3ea2ca0`、`+0x18/0x20/0x28/0x30` 为指针/常量表；
    - 子对象 B（`0xb3ea3040`）vt=`0x3b6b5b0`，`+8=0x3a7a300`（数据）、`+0x10=0xb3ea305c`（自指针）、`+0x18=0x100`，其余 0。
  - 装载 tick 上下文类的方法集：`0x1def7e0 / 0x1def7f0 / 0x1def8f0 / 0x1def9f0 / 0x1defb90 / 0x1defe80 / 0x1df0000 / 0x1df0080 / 0x1df00e0 / 0x1df05f0 / 0x1ded5f0 / 0x1ded600 / 0x1df0660 / 0x1df0670 / 0x1df0730 / 0x1df0740 / 0x1df0750 / 0x1df20b0 / 0x1df26d0 / 0x1df26e0 / 0x1df26f0 …`（装载子系统）。
  - 下一步：在这些方法中查找对“外层 loader 对象 `+0x9c`”的写入（可能需要 this==ldr 的运行时校验），以及子对象 B `+0x18=0x100` 这一状态字段的更新路径；据此定位“装载完成 → 状态 0”缺失的实现点。

- **下一个待验证假设：WaitForAddress 返回码语义可能让引擎跳过完成记账（2026-11-23 02:20）**：
  - 现象：场景事件（`0xa06e35d8` 等）确实在被 `SignalToAddress` 反复置位并被等待者取走，但外层 loader 的状态 `+0x9c` 从未推进到 0。
  - 嫌疑：我们的 `svc_wait_address` 有两条返回路径——收到 token 时返回 **0**，靠字变化自检时返回 **NX_RESULT_INVALID_STATE (0xfa01)**。SDK 的 `TimedWaitLightEvent` 对非 0 结果走错误分支（L_325030），可能因此跳过“事件已触发”的后续记账（而不会 Abort）。
  - 验证方法（只读）：在 `svc_wait_address` 返回前对场景事件地址（`0xa0..–0xb0..`）记录**返回码与路径**（token/自检/超时），确认事件被消费时返回的是 0 还是 0xfa01；若大多是 0xfa01，则修正返回语义（自检命中按成功返回 0，与 Horizon 行为一致），再复测 state 4 是否推进。

- **返回码假设已排除（2026-11-23 02:30）**：
  - 逐行核对 SDK `TimedWaitLightEventImpl`（0x4324fb8..0x4324ffc）：
    - `result == 0` → 返回 true；
    - `result == 0xea01`（超时）→ `(0xea01|0x1000)&0x3fffff == 0xfa01` → 走 `L_324ffc` 返回 false；
    - `result == 0xfa01`（我们的自检命中）→ `(0xfa01|0x1000)&0x3fffff == 0xfa01` → 同样走 `L_324ffc` 返回 **true**。
  - 因此“自检路径返回 0xfa01 会被当成错误”是错的；我们的 WaitForAddress 返回语义与 SDK 期望一致，不是死锁原因。
  - 下一步回到装载完成写入者的排查：优先查构造 `ldr+0x9c=2` 的代码同族分支（写 0/清理的分支），以及装载 tick `0x1dfd8b0` 内部依赖的计数器（子对象 B `+0x18=0x100` 等）。

- **装载对象初始化点定位（2026-11-23 02:40）**：
  - `0x1e410b0`：`nx_st32([x20+156], 2)` —— 这是 `ldr+0x9c = 2` 的**唯一直接写入点**之一（part_0040:629566）。
  - `0x1e410f4`：`nx_st64([flow+0x208], x20)` —— 把该 loader 对象安装到 flow 的槽位（随后调用 `0x225cd50` 并把返回值存 `[x20+8]`）。
  - 同区域另一个 `+156` 的 64 位写（part_0040:607127，`0x1e3b470`）属于别的对象的自链指针，不是本 loader。
  - 因此：状态 2 是**初始化值**，完成路径应把 `+0x9c`（或覆盖它的 `+0x98` 64 位字）写成 0；已把 `[ev]` 监视窗口从 `ldr+0x9c` 扩到 `ldr+0x98`（范围 `+0x98..+0xa0`），同时覆盖 32 位与 64 位写，等待写入者出现或确认无人写。

- **loader 每帧分支与标志位（2026-11-23 08:40）**：
  - 把 `[ev]` 窗口扩到 `ldr+0x98` 后抓到：`pc=0x1e3e01c` 以 **byte 0** 写 `[x25+152]`（`x25==ldr`，命中 `ldr+0x98`），随后跳到 `0x1e3a4dc`。该分支由前序调用 `0x204dc90` 的返回值（0/1）选择。
  - 同函数族 `0x1e3de0c → 0x1e3e01c` 表明：flow 每帧操作 loader 对象（x25=ldr），维护 `+0x98` 标志和多个状态字段；而 **`+0x9c` 状态只在初始化 `0x1e410b0` 写 2，之后无写入**。
  - 下一步：读 `0x204dc90` 的语义与返回值条件，并检查 `0x1e3dxxx` 家族里是否有设置/清理 `+0x9c` 的分支（可能经不同基址/寄存器），确认为何完成分支永不进入。

- **flow 继续路径探针未命中（2026-11-23 18:20）**：
  - 在 `0x1e3a4dc / 0x1e3a4f4 / 0x1e3de0c` 加只读探针后运行 150 s：`[fl] a=…` 无任何输出（同 tag 的旧探针行正常），说明这些地址在本轮没有被作为 `nx_dispatch` 入口进入（可能通过同 part 内的 goto，或该分支未走）。
  - 已把探针集合扩展到 `0x1e3a3dc`（state-9 处理器入口）、`0x1e3a3f8`（继续分支）、`0x1e3a4d8`（切换分支），下一轮构建后验证这两类入口的命中情况和当时的 `l9c/寄存器`。

- **state-9 流逐帧序列与阶段值（2026-11-23 18:25）**：
  - `[fl]` 实测（tid=1，每帧）：`0x1e3a3dc`(处理器入口) → `0x1e3a3f8`(继续分支) → `0x1e3de0c`(loader 每帧检查) → `0x1e3a4dc` → `0x1e3a4f4`；在 `0x1e3a4f0` 处把 `x8` 写入 `[[0x3cd1000+1424]+40]+148`，实测 `v148=3`。
  - 即 flow **确实在推进一个阶段值 `z+148=3`**（z=`[[0x3cd1000+1424]+40]`），而外层 gate `ldr+0x9c` 仍为 2。`z+148` 在整个 part_0040 里只有这一个写入点（`0x1e3a4f0`），没有被读回的迹象（不同基址路径除外）。
  - 结论（有证据的假设）：loader 的真实进度在 z 子系统的 `+148`（3=某阶段），`ldr+0x9c` 只是外层门；需要确认 z 的 `+148` 应推进到什么值、以及是谁/什么条件负责推进，再判断缺失的生产者。

- **z/y 子系统类型识别（2026-11-23 18:35）**：
  - `[fl]` 字段转储：`z=[[0x3cd1000+1424]+40]`，首字段 vtable **`0x3beb9a0`**；`y=[0x3cd1000+1424]`，vtable **`0x3beb980`**，且 `y+0x40` 正好是 `0x3beb9a0`（父/基类关系）。
  - 两个 vtable 的方法集中在 **`0x290ea30..0x2919ca0`**（part_0061，引擎异步/场景/任务子系统区），z 的方法列表是 y 的子集（派生类只在 `+0x10..0x1f` 增加槽位）。
  - z 的字段模式为三元组 `(ptr, 0x20)` 重复（`0xac108400/0xac108a00/0xac109000...`）——像一组 worker/缓冲描述符，与之前识别的 Job/任务系统一致。
  - 结论：flow 每帧把阶段值 3 写进这个**引擎异步子系统对象 z 的 `+148`**；死锁点在该子系统内部的任务状态机（`ldr+0x9c` 只是外层门）。下一步沿 `0x290exxx` 方法集找 `+148` 的读回/推进逻辑（3→完成），并确认其依赖的 worker/任务生产者是否在运行。

- **loader 检查的工作项与空 AABB（2026-11-23 18:50）**：
  - 在 `0x1e3de0c` 处探针记录寄存器：`x20=0`、`x22` 为工作项列表指针；谓词 `0x204dc90` 实际读取的是 `x22+0x28` 处的工作项（入口 `x21` 是旧值，探针曾取错地址）。
  - 旧地址对象 `0xaaba41c0` 字段为：vtable `0x3bcea90`、`+0x18=0x8000000080000000`（两个 -0.0）、`+0x20=0x7f7fffff7f7fffff`（+FLT_MAX 对）、`+0x28=0xff7fffffff7fffff`（-FLT_MAX 对）——即一个**空 AABB（未扩展的包围盒）**，与“无有效工作”的判定一致。
  - 已把 `[fl] item=` 探针改为 `x22+0x28`，并排队“重编 + 120 s 诊断”（`/tmp/item2-test.log`），用于确认真正工作项是否也是空/未填充；若为空，则根因是**没有生产者把瓦片/资源数据填充进工作项**（A17 同源）。

- **决定性证据：loader 工作项全零（2026-11-23 19:00）**：
  - `[fl] item=` 探针修正到 `x22+0x28` 后实测：`item=0xaaba4370` 的 12 个 qword **全部为 0**。
  - 谓词 `0x204dc90` 读取该工作项 +36/+44/+52/+60/+68 的浮点并求和，全零 → 返回 bit0=0 → `0x1e3e01c` 分支 → 结果码固定为 **3（未就绪）** → 外层 `ldr+0x9c` 永远保持 2，state 4 死锁。
  - 结论（已验证）：**没有任何生产者把瓦片/资源数据填充进该工作项**。这是 A17 的同一根因在装载循环里的表现。
  - 下一步：定位该工作项列表（`x19=0xaaba4308`、`x22=0xaaba4348`）的创建者与预期填充者（与 `[0x3cc4a40]` 单例、瓦片创建 `0x1df4eb0` 的路径相关），确认生产者为何不运行。

- **工作项全程为零 + 瓦片创建者被门挡住（2026-11-23 19:10）**：
  - `[wd]` 新增固定地址采样：state 4 全程 `itm=0 itm24=0 itm2c=0`（工作项 `0xaaba4370` 从未被写入），同时 `l9c=2`。
  - 瓦片创建者 `0x1df4eb0` 的唯一调用点是 flow `0x1e41650`（state 4/5 路径，`x0=x[21]`），其入口按 `[[0x3cc4a40]+0xd0] < 0x200` 提前返回；实测该门恒为 **0**。
  - 结论（已验证）：**瓦片创建者在 state 4 每帧被调用但因门值 0 直接返回 → 工作项零 → loader 检查恒返回 3 → state 4 死锁**。
  - 正在做对照：`exp=1`（会抬门）配合 `itm` 采样，若工作项变非零则锁定“门的生产者缺失”为根因；随后定位门的合法递增路径（疑似 MapTex/瓦片解码完成后应累加的计数）。

- **对照结果：抬瓦片门不填充工作项（2026-11-23 19:20）**：
  - `exp=1` 运行：`[hack] tb gate 0 -> 0x400` 触发一次，随后 `gate=1024` 保持；舞台被 hack 推到 **5（d40=6）**。
  - 但 `[wd]` 采样显示 **`itm=0 itm24=0 itm2c=0` 始终不变**，`l9c=2` 也不变。
  - 结论（已验证）：**瓦片创建者不是该死工作项的填充者**（或它的输出被写到别处）。工作项 `0xaaba4370` 的填充者仍未识别。
  - 修正之前的判断：state 4 死锁的主因不是“瓦片门挡住创建者”，而是**没有任何执行路径填充该工作项**；瓦片门只是另一个未解的 A17 条件。
  - 下一步：识别 `x19=0xaaba4308 / x22=0xaaba4348` 这个列表/记录的所有者与创建者（vtable、构造点），并追踪谁应写入 `item+0x24..+0x68` 的浮点字段；据此定位缺失的生产者。

- **工作记录本身是 Job 对象（2026-11-23 19:30）**：
  - `x22=0xaaba4348` 字段：`+0x00` vtable **`0x3bceae8`**、`+0x08=0xaaba4308`、`+0x10=0xaaba4808`、`+0x18=3`（状态）、`+0x20=0xaaba41c0`（空 AABB）、`+0x28=0`（谓词检查的负载=全零）。
  - vtable `0x3bceae8` 含已识别槽位：`+0x98 = 0x226dbb0 (Job::TryStart)`、`+0xa0 = 0x226dc10 (JobQueue::Pop)`、`+0x90 = 0x1e45860`（adjustor thunk）——**x22 是 Job 类实例**。
  - 因此 state-9 的检查是在遍历 Job 对象：Job 的负载 `+0x28`（谓词读取的浮点组）为零，表示**该 Job 没有被投递任何任务/参数**；`+0x18=3` 是它的状态。
  - 下一步：定位这个 Job 的负载应由谁写入（loader 的任务投递路径，可能依赖缺失的资源/瓦片生产者），以及 `+0x18` 状态 3 的含义与推进条件；找到后按 Horizon 语义补齐并复测 state 4→5。

- **谓词“通过”分支的语义（2026-11-23 19:40）**：
  - `0x1e3de3c`（谓词非零时）：把工作项 `x21` 的字段复制进 loader（`x25`）：`+12/+16/+20` 整数 → `ldr+32/+36/+40`，`+36/+40/+44/+48/+52` 浮点 → `ldr+44/+48/+52/+56/...`，并把 `x19!=0` 的布尔存 `ldr+152`。
  - 即：**非零工作项 = 一个具体的装载请求（坐标/尺寸/参数）**，loader 会消费它并继续装载；而当前请求项全零 = **没有任何装载请求被提交**。
  - 因此根因进一步收敛为：**请求生产者未提交请求**（很可能是舞台机 `0x1dfd8b0` 的请求生成被同一个门/计数器阻塞，或瓦片解码/上传步骤未运行）。
  - 下一步：定位请求项的写入点（谁应写 `item+12..+52`）：在 loader 的调用链上游（舞台机/瓦片解码）加只读探针，确认请求生成是否被跳过；若确认，按 Horizon 语义补齐该生产者。

- **请求记录的唯一写入者是 memset（2026-11-23 19:55）**：
  - 新增 `[itm]` 写监视（窗口 `0xaaba4370..+0x80`）后实测：命中全部来自 `pc=0x44f7a78`（sdk `memset`，符号 `0x44f7a70`），按字节/字写入 **0**。
  - 即：请求记录只在创建时被 memset 清零，**从未被任何代码填入装载请求**（坐标/尺寸/参数全为零）。
  - 结论（已验证）：state 4 死锁的直接原因 = **装载请求从未生成**；loader 每帧检查空记录 → 结果码 3 → `ldr+0x9c` 保持 2。
  - 下一步：定位请求生成者（舞台机 `0x1dfd8b0` 的 tile-streaming 请求路径/瓦片解码上传步骤），确认它被哪个门/计数器阻塞；找到后按 Horizon 语义补齐。

- **瓦片门计数从未被写入（2026-11-23 20:05）**：
  - 新增 `[gat]` 写监视（`[[0x3cc4a40]+0xd0]`，实测地址 `0x97821ea8`，即 `[tb]` 打印的 tile 对象 `0x97821dd8+0xd0`）。
  - 整轮（含 stage 4）**零次写入**：`[gat] watch ... initial=0` 之后没有任何 store；`gate` 始终为 0。
  - 静态扫描：没有任何函数同时加载 `[0x3cc4a40]` 并写 `+208`——门的生产者代码路径根本不存在（或使用了完全不同的指针来源）。
  - 综合已验证链：门=0 → 瓦片创建者 `0x1df4eb0` 入口即返回 → 请求记录只被 memset → loader 检查恒 3 → `ldr+0x9c`=2 → **state 4 死锁**。
  - 下一步：确认 tile 对象（`0x97821dd8`）的创建者与任何 `+0xd0` 的写者（可能经寄存器/其它全局），定位这个计数原本应由哪个子系统推进（疑似 tile-streaming/解码生产者，A17 的原始缺口）。

- **tile 对象类型识别（2026-11-23 20:30）**：
  - `[gat] tile obj=0x97821dd8 fields:` → `+0x00` vtable **`0x3bcd5c0`**；`+0x08=0x97821ca8`、`+0x10=0x97821d20`、`+0x18=0x97822300`、`+0x40=0x3a6e6c0`、`+0x48=0x36c7744`、`+0x58=0x3c0fca8`（数据指针）。
  - vtable `0x3bcd5c0` 方法：`0x259b260`(177 行)、`0x259b870`(259 行)、`0x259b9a0`(46)、`0x259b9d0`(129)，其余为 typeinfo/字符串数据；方法区在 part_0055（`0x259bxxx`，与 `[0x3cc4a40]` 的读写同区）。
  - 这些方法本身不直接写 `+208`（门），说明门的写入要么在该类的其它路径/内联代码，要么由外部子系统推进；下一步细读 `0x259b260/0x259b870` 中与 `+0xc0..+0xd8` 相关的逻辑（门与相邻字段的关系）。

- **tile 类方法不触碰门字段（2026-11-23 20:40）**：
  - `0x259b260` 与 `0x259b870` 中仅访问 `+216`（`+0xd8`，单字节标志），**不访问门 `+0xd0`**；
  - 结合动态证据（整轮零写入），门 `+0xd0` 的写入路径在本构建中完全不存在：它不是该类方法维护的字段，也未被任何其它代码写。
  - 目前最可信的解释：门应由一个**尚未运行的外部子系统**（瓦片解码/流式生产）推进；在该子系统补上之前，state 4 无法自然完成。后续需要从“谁会生成 tile 数据”这一侧（载入数据后的解码/上传流程）继续定位，而不是继续在门字段本身打转。

- **state 4 的真实阶段：标题资源装载（2026-11-23 20:50）**：
  - `[fs] open` 序列（最后 12 个）：`Title.pack`(0x4a0541)、**`TitleBG.pack`(0x8c611fa≈147 MB)**、`TitleBG_USen.pack`、`System/Version.txt`、`Sound/DummySound.bfsar`、`Actor/ActorInfo.product.sbyml`——state 4 正在装载**标题资源包**（A17 的“tile background”即标题背景的瓦片化）。
  - 读入后没有任何后续文件请求；门计数 `+0xd0` 仍为 0——**标题包的解码/流式处理从未启动**，因此瓦片创建者一直返回、请求记录为空、loader 恒 3。
  - 结论（有证据的假设）：缺失的生产者是**标题包（TitleBG.pack）的异步解码/瓦片流式生成器**；它本应在读完包后由某个 worker/任务启动并把门推到 ≥0x200。
  - 下一步：定位 `TitleBG.pack` 读取完成后的回调/任务投递点（`[fs] close` 之后、loader tick 内），确认该任务生产者为何未运行；必要时补上对应任务投递。

- **读取完成回调是通用 fs 收尾（2026-11-23 21:00）**：
  - `TitleBG.pack` 关闭点 `lr=0x224945c` 属于 `fn 0x2249430`：按 `[x1+40]/[x1+41]` 分支，调用 import `0x3128890`（随后的路径 `0x31288a0`），并把 `[x19+124]=0`；这是通用文件句柄收尾包装，不含装载编排。
  - 说明：装载推进不在 fs 收尾里，而在更高层的 loader tick；下一步应在 loader tick 内定位“读完标题包之后”的分支（可能是等待某任务/计数）。

- **WaitForAddress 返回码假设被排除（2026-11-23 21:55）**：
  - 新增 `[war]` 探针（包装 `svc_wait_address`，仅记录 `0xa0..–0xb0..` 场景事件）实测：`0xa06e35d8` 的等待 **165 次 `res=0`（token 唤醒）**、2 次 `res=0xfa01`（竞态自检）；`0xac5bd9f8` 32 次 `res=0`。SDK 对 0 与 0xfa01 都按成功处理（0xfa01 经 `|0x1000` 归一后走成功分支）。
  - 结论：唤醒/返回码链路正常，**不是**解释装载状态不推进的原因；该假设作废。
  - 下一步：直接观察装载 tick 上下文（`[ldr+0x10]`=`0xb3ea3040`）的字段随时间变化（`+0x18=0x100`、后续字段），判断 tick 是“在跑但数据条件未满足”还是“空转等待外部输入”。

- **loader 状态字与 tick 上下文实测（2026-11-23 22:05）**：
  - `[ldr] watch status 0xb3ea2ed8 (initial 0/2)`：`+0x98` 低 32 位=0，`+0x9c`（flow 判定用）=2；两者并非常见的 qword 组合语义，需按两个独立字段理解。
  - `[wd] ctx=`（tick 上下文字 `[ldr+0x10]` 的 `+0x18..+0x2c`）：`ctx=100,0,0,0,0,0`，`+0x18=0x100` 恒定（场景初始化后不变）。
  - `itm`（`0xaaba4370`）在场景初始化后仍全 0 —— 该地址来自先前运行，**跨运行失效**；后续需改为从 loader 子对象动态导出，或删除该探针以免误导。
  - 静态侧：全量 lift 中没有字面量 `0x3b6d670`，说明 loader 对象的 vtable 由表/计算写入而非立即数，构造点需以运行时追踪定位（例如在 scene init f200 4→7 期间跟踪分配）。
  - 下一步：把 itm/ctx 探针改为“由 ldr 动态导出”的形式；围绕 `+0x9c` 的构造写入（值为 2）反查同族代码路径，确认“完成→0”的预期实现。

- **tick 上下文在 state 4 完全静止（2026-11-23 22:15）**：
  - 多轮 `[wd]` 采样（间隔 3 s，贯穿 state 4）：`ctx=100,0,0,0,0,0` **始终不变**；`l9c=2`、`gate=0`、`f200=9`、`st=4` 同样不变。仅 draws/presents/clears 增长（loading 动画）。
  - 这表明装载 tick 虽然每帧被调用，但其上下文状态机没有任何推进——要么它依赖的输入（待处理数据/生产者信号）从未到达，要么它把工作委托给了一个从未运行的子系统。
  - 下一步建议（按成本排序）：
    1. 在 tick 入口 `0x1dfd8b0` 记录其参数/返回与 5 次连续调用的上下文快照，确认“每帧都跑但无事可做”；
    2. 跟踪 tick 内对上下文 `+0x18`（=0x100 标志）的读取分支，找出它认为“无事可做”的条件；
    3. 对照引擎正常启动流程，确认缺失的生产者（瓦片/资源/异步 IO 完成回调）究竟是哪一个；找到后实现并复测 stage 4→5。

- **装载 tick 每帧被调用但上下文完全静止（2026-11-23 22:20）**：
  - 新增 `[ldtk]`（tick 入口 `0x1dfd8b0`，state 4 下采样 20 次）：19 次样本全部为 `ctx=0xb3ea3040 vt=0x3b6b5b0 f18=0x100 st=4 lr=0x1e3a3e8 tid=1` —— 同一上下文、同一标志、同一调用点。
  - 结合 `[wd]` 的 `ctx=100,0,0,0,0,0` 长期不变：tick 被调用但不产生任何可观测状态推进；装载状态 `+0x9c` 也无人写。
  - 结论（已验证）：**state 4 的 loader tick 在空转**。要么它依赖的输入队列/生产者从未提供数据，要么它把工作交给了从未运行的子系统；下一步通过扩大 loader 对象转储（40 个 qword，观察 `+0x9c` 邻域结构）来识别该对象的计数器/队列字段，并沿字段找生产者。

- **loader 对象 40 字结构（2026-11-23 22:25）**：
  - `ldr=0xb3ea2e40`：`+0x00` vt `0x3b6d670`；`+0x08=0xb3ea2f10`（子 A）；`+0x10=0xb3ea3040`（子 B/tick 上下文）；`+0x18=0x3b80ef8`；`+0x28..+0x90` 为若干 1.0f 常量对；**`+0x98` qword=`0x2_00000000`（低 32=0、高 32=2，即状态字）**；`+0xb0=0xb3ea2e20`；`+0xb8=0x1131b4e8`；`+0xc0=0x9`；`+0xc8=0x1915d0f0`（疑似描述符/回调指针，未在 lift 中找到对应函数，可能为数据指针）；`+0xd0` 起是**子 A 的嵌入副本**（vt `0x3bb3cf8`、字段与 `0xb3ea2f10` 相同）；`+0x130=0x6_80000001`、`+0x138=0x1132ad70`。
  - 结合 tick 空转与状态字无写入：loader 对象的“完成”应由 `+0xc0/+0xc8` 指向的某个回调/描述符驱动；下一步验证 `0x1915d0f0` 是可执行代码还是数据对象（读其内存/在 lift 中按数据块查找），并沿它找“完成→状态 0”的路径。

- **exp=3 负结果：把 loader 状态写成 0 也不能推进 flow（2026-11-23 22:30）**：
  - `[exp9] force loader status 2 -> 0 obj=0xb3ea2e40` 在 state-4 卡死 60 s 时触发；随后 `[wd]` 显示 `l9c=0` 保持（无写回）、但 **`f200=9` 不变、`st=4`、`d40=3` 不变**（观察 30 s+）。
  - 结论：`l9c==0` 只是 state-9 处理器的一个判定输入，**不是**推动 flow 前进的充分条件；处理器即使在“满足”分支也不会改变 flow 的状态字节（或该分支没有执行）。
  - 下一步：确认 state-9 处理器的实际执行路径（在 `0x1e3a3dc/0x1e3a4d8/0x1e3a4f4` 入口加只读探针），找出真正修改 `flow+0x200` 的位置；按“谁写 f200”而不是“谁写 l9c”来追。

- **flow 分支探针（`[h9]`）首批数据（2026-11-23 22:35）**：
  - stage 4 且 `l9c=2` 时：40 次样本全部是 `a=0x1e3a4f4`（共享尾，lr=`0x1e3de38` 即 scene step 调用），`f200=9`；**`0x1e3a4d8`（l9c==0 的切换分支）一次都没有**——与“状态 2 表示仍在装载、走继续路径”一致。
  - 说明 `0x1e3a4f4` 是每帧由 scene step 调用的公共尾段；`0x1e3a4d8` 才是状态切换入口。
  - 探针配额已拆分（切换分支 60 次、尾段 5 次、l9c==0 的 step 20 次），用于 exp=3 时确认“l9c 置 0 后切换分支是否执行、f200 是否变化”。

- **切换分支执行但 flow 状态不变（2026-11-23 22:40，exp=3 观察）**：
  - `[exp9]` 把 `l9c` 写 0 后，`[h9]` 连续记录到：
    - `a=0x1e3a2f0 f200=9 l9c=0 lr=0x2251718`（step 被调用，lr 为 delegate 热循环入口）
    - **`a=0x1e3a4d8 f200=9 l9c=0 lr=0x1e3a3e8`（切换分支确实执行）**
    - `a=0x1e3a4f4 f200=9 l9c=0 lr=0x1e3a3e8`（公共尾段）
  - 即：`l9c==0` 的切换分支每帧执行，但 **`flow+0x200`（状态选择字节）始终为 9**——状态字节不由该分支修改，而由公共尾段调用的 scene manager（`0x205f300`）/scene step（`0x1e178d0`）在“场景就绪”时修改。
  - 结论（已验证）：缺的不是“谁把 `l9c` 置 0”，而是**scene manager 认为场景未就绪**；下一步对 `0x205f300` 的输入/判定（场景就绪条件）做只读探针，找出它等待的对象/标志。

- **scene manager `0x205f300` 入口（2026-11-23 22:45）**：
  - 固定配额复测确认：`exp=3` 后 `0x1e3a4d8` 每帧执行、`f200=9` 不变（85 条 `[h9]` 记录）。
  - `0x205f300` 入口：保存寄存器后读取 **`byte[x0+0x1a59]` 的 bit3**，为 1 时跳 `0x2062f94`，否则继续 `0x205f32c`。`x0` 来自公共尾段的全局场景管理器（`[0x3ca5000+464]`）。
  - 下一步：在 `0x205f300` 入口与 `0x2062f94`/`0x205f32c` 分支处加只读探针（记录 `x0`、`byte[+0x1a59]`），确认每帧走哪条分支、该字节是否随装载完成变化；沿该标志回溯其写入者。

- **scene manager 每帧路径（2026-11-23 22:50）**：
  - `[sm]`（stage 4，20 帧样本）：每帧固定序列 `0x205f300(obj=0xb3ea0b68, byte[+0x1a59]=0, lr=0x1e3a500)` → `0x205f32c`（继续分支，同一对象）→ 内部 `0x2062f94(obj=0, lr=0x205f37c)`。
  - `byte[+0x1a59]` 的 bit3=0，因此入口检查走继续分支（不是 `0x2062f94` 的另一调用路径）；`0x2062f94` 实际由 `0x205f37c` 在 manager 内部调用。
  - 下一步：读 `0x205f32c` 的继续分支逻辑，定位其“场景就绪”判定（很可能读 `obj+0x…` 的装载标志/队列计数），再把该判定与装载完成的生产者对上。

- **scene manager 继续分支逻辑（2026-11-23 22:55）**：
  - `0x205f32c`：读全局 `[0x3cc6000+544]`；为 0 → 跳 `0x2062f94`。
  - `0x205f338`：取全局对象 `[0x3cc5000+4072]`（x20）；为 0 → `0x205f3e0`。
  - `0x205f350`：调用 **`0x2641c10`**（参数 `[[x20+3040]]` 等）；返回 bit0=0 → 走 `0x205f3e0`（退出路径），否则继续 `0x205f380`。
  - 即管理器每帧把场景更新委托给 `0x2641c10`，并用其返回值决定是否继续——**场景就绪/推进的判定在 `0x2641c10`**。
  - 下一步：读 `0x2641c10` 入口与其返回条件（以及 `0x205f380`/`0x205f3e0` 两条路径的差异），确定它依赖的状态字段，再回溯生产者。

- **就绪判定对象的真实指针链（2026-11-23 23:05）［修正此前“g178”读数］**：
  - 此前 `[wd]` 的 `g178` 读的是 `[0x3cc5000+4072]+0x178`，**对象错了**：`0x205f36c` 的实际 `this` 是 `*(*(sceneObj+0xbe0))`（x8=`ldr [x20,#3040]`，x0=`ldr [x8]`）。
  - 新增 `[gA]` 实测（stage 4，`/tmp/ga-test.log`）：`gsm=0xac95d4f0 be0=0xac95e0f0 A=0xacb26458`，`ld32(A+0x178)=0`，`A` 首字 `0xffffffff`（非 vtable，说明是数据表）；`A+0x180=0xacc36df8` 指向元素数组，`A+0x10/+0x18` 等是 `{ptr,{count,cap}}` 形态的表项（如 `0xacb26848,0xae8`）。
  - `[gA] be0fields:` → `0xacb26458 0 0 0x1000 0 0 0x3bd0850 0xac95e128`；`0x3bd0850` 不在任何 lift part 中（疑似运行期写入的数据指针）。
  - 结论（已验证）：`0x2641c10` 在 stage 4 因 `ld32(A+0x178)==0` 立即返回 0 → `0x205f350` 走 `0x205f3e0`。
  - **修正上一节推断**：`0x205f3e0` 不是“退出”，而是按 `ld32(this+60)`（scene manager `0xb3ea0b68` 的状态字）查 `0x3611dd0` 跳转表的状态机；实测 `sm60=0` → 跳 `0x2062cf0`，该状态 0 分支只检查 `byte[smgr+0x1a49]==0` 就返回。`sm1a59=0`、`sm8c9=0`。即 **scene manager 在 stage 4 每帧只是空转**，“场景就绪”不是它本轮的阻塞点；此前“由 scene manager 决定 f200”只能算有证据的假设，暂降级。
  - 下一步（已构建，build44）：把探针改为回答“谁本该写入”而非“谁写了”：① `[itm]` 增加 `lr/r0/r1/r2/sp`，定位给请求记录做 memset 的**调用者**（生产者入口）；② `[tgp]` 监视单例指针 `0x3cc4a40` 的写入（谁构造了瓦片后台单例）；③ `[tgd]` 监视单例 `+0xc0..+0xe0` 的任意宽度写入（含 64/128 位覆盖，排除此前窗口漏检）；④ `[fs2]` 监视 `flow+0x200` 状态字节写入，拿到 4→9 的写入者与下一次状态迁移的写入点。

- **请求 Job 的构造点与载荷来源（2026-11-23 23:20）**：
  - `[itm]` 增打 `lr/r0/r1/r2/sp` 后定位：载荷 `0xaaba4370` 的 memset 来自 **`lr=0x2838190`**（`0x3128060` = 导入 memset，size=`0x480`）。
  - 该 memset 所在的 Job 构造块：`0x2838154`（`fn_main_1838154`）——写 `[obj]=0x3bceae8`（Job vtable）、`[obj+24]=3`（状态）、`[obj+32]=owner`、`[obj+1200]=0x500…`，`memset(obj+0x28,0,0x480)`，随后把 Job 链入 `[owner+0x148]` 并 `[owner+0x158]++`。
  - 时序：该 Job 在一次 **装载 worker 线程创建之后**创建（`[ct] entry=0x432e240 arg=0xaaba4000 sp=0x6500fe0`；Job 位于 arg 块 `+0x348`）。worker 线程 `tid=18` 正常运行，并长期阻塞在 `pc=0x437eb3c`（sdk MessageQueue/事件等待，`cond=0xaaba1190`）——**worker 活着，但没有消息**。
  - 全轮 `[ts]`（Job::TryStart）只对 `0x75cc64a0/0x75cdb680/0x1ae07630/0x75cf0860/0x75bcb2a0` 生效，**从未对装载 Job `0xaaba4348` 调用**；`[itm]` 也证明载荷前 0x80 字节除 memset 外再无写入。
  - 装载器侧读取该载荷的函数 `0x204dc90`：把 `payload+36/44/52/60/68` 当 **float** 读入并做有效性判定（要求非零/非 1.0），全零时返回 0 → `0x1e3e01c`（不消费）。即载荷本应是**带坐标/尺寸浮点的装载请求**，零值被判为“无请求”。
  - 结论（已验证）：**装载请求 Job 被创建但从未被启动、载荷从未被填写**；worker 线程在等消息。缺的是“提交请求”的一方。

- **瓦片门 `[[0x3cc4a40]+0xd0]` 的写者不存在（静态+动态双重确认，2026-11-23 23:25）**：
  - 单例由 boot 期 `0x2833df4` 构造并写入 `[0x3cc4a40]`（`[tgp] pc=0x2833e50 lr=0x2833d94 v=0x97821dd8`，构造者 `fn_main_1833ca0`；其调用来自间接初始化表）。
  - 静态：全量 lift 中没有任何函数把 `[singleton+0x208]` 作为直接写目标（按“寄存器= [0x3cc4000+2624] 且 store +208”扫描为 0 命中）；`0x259b260/0x259b870` 只清指针本身。
  - 动态：`[tgd]` 监视实例 `+0xc0..+0xe0`（含重叠宽度）整轮 **0 次写入**；`[gat]` 整轮 0 次。gate 恒为 0。
  - 结论（已验证）：该计数在本实现中**没有任何生产者执行**；它不是我们先前的“瓦片门 hack 可绕过”的普通门，而是一个外部子系统负责推进的完成计数（阈值为 0x200/0x2ff/0x300）。

- **NVN 计数器从未实现，guest 每帧都在用（2026-11-23 23:30）**：
  - `[nvn] unimplemented nvnCommandBufferReportCounter` 每帧 2 次；`nvnCommandBufferResetCounter` 也被解析。
  - `[rc]` 实测两个调用点：`lr=0x224ebf0` → `(cb, kind=0x10, addr=0x11200000)`；`lr=0x224ed0c` → `(cb, kind=0, addr=0x11200010)`。即 pair（起点/终点）向 **guest 映射缓冲** 报告 GPU 计数/时间戳。
  - 此前 HLE 直接返回 0（无写入），缓冲恒为 0 —— 任何轮询该缓冲的装载/同步逻辑都会永远看到 0。
  - 已实现（N2 项）：`nvnCommandBufferReportCounter` 以单调递增的 64 位时间戳写入该地址（严格递增，保证 delta>0）；`nvnCommandBufferResetCounter` 作为无副作用标记。正在验证它是否解除 state-4 停滞。

- **NVN 计数器实现后 stage 4 不变（2026-11-23 23:45，已验证负结果）**：
  - `[rc] write 0x11200000/0x11200010` 单调时间戳写入正常（严格递增），但 `?limit=120000&pace=0` 整轮仍为 `st=4 d40=3 f200=9 gate=0`、`sm60=0`。
  - 结论：**GPU 计数器不是 state-4 的生产者**；该修复保留（属于 N2 正确语义），但死锁另有来源。

- **flow 的资源请求与丢失点（2026-11-23 23:50）**：
  - flow 状态机在 `0x1e3a9d0` 处构造请求描述符：`{vtable=0x3bb22f8, name="AIDef_Game.product.byml"(@0x361e981), flow+0x348}`，随后调用编排器 `0x28344c0`（大帧函数，含 worker 线程 + Job 构造）。
  - 全轮 `[fs] open` 中**没有 AIDef_Game.product.byml**：请求在“flow → 编排器 → worker/fs”之间丢失；worker 线程（tid=18，entry `0x432e240`，arg `0xaaba4000`）启动后一直阻塞在 sdk 消息队列，未收到任何装载命令。
  - 编排器在 `0x2837eac..0x2838190` 创建 Job（vt `0x3bceae8`、state 3、`memset(payload,0,0x480)`）并链入 `[owner+0x148]`，此后再无启动/填参。
  - 结论（已验证）：**flow 的装载请求没有被 worker 消费**；下一步用 `[ct] arg…` 转储 worker 参数块（含真实线程函数指针与 Job 字段），并对“谁应向该 worker 队列投递”加只读探针；并行用 `exp=1` 阶梯 + 新计数器语义观察 state 11 的标题装载是否改变。

- **装载 worker 的真实身份与唤醒链路（2026-11-24 00:05）**：
  - `[ct] arg…` 转储（arg=`0xaaba4000`）：`+0x48=0xaaba2000`（栈底）、`+0x50=0x64ff000`、`+0x58=0x2000`（栈）、`+0x60=0xaaba1118`（线程对象，vtable **`0x3bec4c0`**，即编排器在 `0x2837f9c` 处构造的对象）、`+0x68=0x226cec0`（SDK 线程 trampoline 的 invoker）；`arg+0x348`=Job（vt `0x3bceae8`、`+0x18=3`、owner=`0xaaba41c0`）。
  - SDK trampoline `0x432e240` 的实际线程函数取自 `[stacktop-32]`（`stacktop=[arg+0x50]+[arg+0x58]`），已加入 `[wk2]` 转储。
  - `[sg]` 观测：主线程**确实**向 worker 的 cond `0xaaba1190` 广播（`lr=0x4325edc`，位于 SDK `MessageQueue::Send`，tls=主线程）；worker 被唤醒后自信号 `0xaaba118c`（`lr=0x43263b8`）并**立即再次等待**。即唤醒/futex 链路正常，worker 醒来后没有取到可执行任务。
  - `Job::TryStart`（`0x226dbb0`）语义：仅当 `[job+0xd4] ∈ {3,4,5}` 且 `item == [job+0xc8]` 时才 `Send(cb=job+0x38)`/Jam，否则返回 0。全轮 `[ts]` 从未对本 Job 触发。
  - 结论（已验证）：worker 与消息队列机制工作正常；缺的是**任务入队/启动的一方**（或任务状态 `+0xd4/+0xc8` 与取用条件不匹配）。下一步：从 `[stacktop-32]` 取 worker 真实入口并转储 owner `0xaaba41c0`，确认 worker 的取任务条件与任务链。

- **装载 worker 的任务循环语义（静态，2026-11-24 00:20）**：
  - worker 线程入口链：SDK trampoline `0x432e240` → `[stacktop-32]`=`0x4329e20`（线程包装：等 `[arg+0x40]` 状态就绪）→ invoker `0x226cec0(x0=线程对象 0xaaba1118)`。
  - 线程对象 `0xaaba1118` 的 vtable **`0x3bec4c0`** 是 Job 子类（与 `0x3bceae8` 同族）：`+0x98=0x226dbb0(TryStart)`、`+0xa0=0x226dc10(Pop)`；**`+0x80=0x226db10`（Execute 循环）**、`+0x88=0x29305b0`（命令处理）。
  - `0x226db10`（Execute）：对嵌入队列 `this+0x38` 做 `Receive`/`TryReceive`；若取到的 item `== [this+0xc8]`（完成哨兵）则返回（线程结束）；否则调用 `[vt+0x88]=0x29305b0` 后继续循环。
  - `0x29305b0`（命令处理）：先等待 `this+0x100` 的事件，再遍历 `this+0x138` 的请求链，逐项调用其虚方法（`+32`）并处理完成标志（`+0x40/+64`）。
  - 即：worker 的“装载请求”在 `this+0x138` 链表里；消息只是唤醒信号。全轮 `[sg]` 显示主线程两次向 worker cond 发广播（worker 醒来后立即回到 Receive），且 `[itm]` 证明请求 Job 的载荷从未填充 —— **请求链 `this+0x138` 为空** 或链路未建立。
  - 下一步：`exp=12`（TEMP DEBUG）在 state-4 停驻时向 worker 队列投递唤醒消息，观察 `this+0x138` 链是否被处理、AIDef 是否被打开；据此区分“丢失唤醒”与“请求链为空/未被挂接”。

- **exp=12 负结果：唤醒消息不能触发装载（2026-11-24 00:40，已验证）**：
  - state-4 停驻时实测 worker 队列：`q=0xaaba1150 arr=0xaaba1278 cap=1 cnt=0 head=0` —— **队列为空**，worker 阻塞是“无消息”，不是丢失唤醒。
  - 实验向队列投递 item=1 并广播 cond `0xaaba1190`：worker 之后的 `[gt]` 快照出现 `wait=0`（被唤醒），但**没有打开 AIDef**（全轮 0 次）、没有新的 `[fs] open`、`st/d40/f200` 全部不变，随后 worker 重新停驻。
  - 结论（已验证）：worker 的请求链 `thread+0x138` 为空；唤醒只触发一次空处理。**缺的不是唤醒，而是把 AIDef 请求挂到 worker 请求链上的动作**（或该动作挂到了错误的链表/对象上）。
  - 下一步：转储 worker 线程对象 `+0x100..+0x160` 与 owner `0xaaba41c0`（Job 所在链表 `owner+0x148`）的字段，确认 Job 所在的链表与 worker 扫描的链表是否是同一个；若不是，定位“挂接请求”的 API 调用点并核对它为何没有作用到 worker。

- **请求已挂接到 worker，但处理不产生 I/O（2026-11-24 01:00，新证据）**：
  - `[wcall]`（所有以 worker 线程对象 `0xaaba1118` 为 `this` 的派发）
    - `a=0x226dbb0(Job::TryStart) lr=0x25d4d5c x1=0x1 x2=0x1 tid=1` —— **主线程确实启动 worker**（JobThread 的 Start 方法先置 `+0x30/+0x38` 标志、解锁，再对 `this+0x48` 的次基址 vtable 槽 `+0x18` 调 TryStart(item=1, jam=1)）。
    - `a=0x29305b0 lr=0x226db78 tid=18`（两次）—— worker 收到消息后执行了命令处理；其间内部调用 `0x3128080`、`0x4327fd0`。
  - `[wk2] thrd` 实测：`+0x100=0xaaba53a8`、`+0x108=0xaaba4cc0`（**与 `this+0x100` 不相等 ⇒ 请求链非空**）、`+0x138=0x101`（锁字）、`+0x158=0x27100`、`+0x160=1`。
  - 结论（已验证）：**并非“没人启动/没挂接”**——worker 已启动、消息已送达、命令链非空并被处理两次；但两次处理都没有任何 `[fs] open`/读取。缺的是命令项内部的完成条件（其虚方法 `+32` 的 poll/step 永远不就绪）或它依赖的子系统。
  - 下一步：转储链首节点 `0xaaba4cc0`（及其 vtable）与哨兵 `0xaaba53a8`，识别命令项类型与状态位；随后定位其 poll 函数（vtable `+32`）在等什么。

- **worker 请求链的具体形态（2026-11-24 01:20）**：
  - `[wk2]` 转储：worker 对象内嵌哨兵节点在 `wfun+0x100`（`0xaaba1218`）；链首 `[wfun+0x108]=0xaaba4cc0`。构成环形链：哨兵 ↔ 节点 B(`0xaaba53a8`) ↔ 节点 A(`0xaaba4cc0`) ↔ 哨兵。
  - 节点布局（0x38 字节）：`+0=next、+8=prev、+0x10=类型/标志(2)、+0x18=请求对象指针`（节点 A→`0xaaba41c0`，节点 B→`0xaaba4d60`）、`+0x38` 处标志。
  - 请求对象 `0xaaba41c0`：vtable `0x3bcea90`（Job 族），字段含 `0x8000000080000000`、`0x7f7fffff…`、`0xff7fffff…`（FLT_MAX/-FLT_MAX 等“未设置”哨兵）——即**请求参数仍是未设置态**。
  - 命令处理 `0x29305b0` 对每个节点调用其 `+32` 的虚方法（poll），返回地址 `0x2930680`；处理发生在 boot（f200=7）而非 stage 4，处理两轮后 worker 回到等待。
  - 下一步：加 `[poll]`（`lr=0x2930680`）记录 poll 目标与实际 this，读取 poll 的等待条件（很可能是“请求参数已设置”或某个子任务完成）。

- **请求节点的实际处理调用（2026-11-24 01:40，`[poll]` 实测）**：
  - `[poll] a=0x2930140 x0=0xaaba4cb8 x1=0x3ca38d8 tid=18`（`0xaaba53a0` 同样）——命令处理器 `0x29305b0` 对每个节点调用其 vtable 槽 0（返回地址 `0x2930680`），目标为 **`0x2930140`**，`this` 为节点基址（`节点-8`），参数 `x1=0x3ca38d8`（静态目标对象）。
  - `0x2930140` 语义：先以“标志字节+事件 `0x3127fc0`”检查 `0x3ca38e0`，然后与静态目标表（`0x3ca38d8/0x3ca38c0/0x3ca38a0/0x3ca38a8/0x3ca38b0`）比对；`x1==0x3ca38d8` 命中首项即返回 1（就绪）。
  - 即：**处理调用返回“就绪”，但随后并无实际装载**；处理器在就绪分支里检查 `byte[0x3ca3888]`（与 flow state-9 处理器同一个模式标志）、`[node-8+64]` 等后推进链表。
  - 下一步：在 `0x2930664`（poll 返回点）与 `0x2930680`（工作调用返回点）记录返回值，确认两条分支的实际走向；并采样 `0x3ca3880..0x3ca38f0` 的模式标志字节在 stage-4 的取值与写入者——它们与 `Demo102_0`/`-99` 场景请求链共用同一组全局。

- **命令处理器的就绪判定（2026-11-24 02:00，已验证）**：
  - `0x29305b0` 的调用约定修正：`+32` 槽（poll，返回点 `0x2930664`）之后检查全局 `byte[0x3ca3888]`；该字节非 0 才调用节点的 `+0` 槽（工作调用，返回点 `0x2930680`）。上一节的 `[poll]` 实为**工作调用**，目标 `0x2930140`。
  - `[wd] md=` 采样（8 个模式全局 `0x3ca3888/0x3ca3898/0x3ca38a0/0x3ca38a8/0x3ca38b0/0x3ca38b8/0x3ca38c0/0x3ca38e0`）：boot 期这些标志在 0/1/2/3/4/5/8/13 间频繁翻转，`0x3ca3888` 稳定后为 1 —— 工作调用的门是打开的。
  - 工作调用返回后，完成判定为：`float[nodeBase+0x40] > 0` **或** `[nodeBase+0x28] != 0`；实测两节点该两项均为 0，因此 `x27` 从不置位，处理器每轮都以“无完成”收尾并回到事件等待。
  - 结论（已验证）：请求节点已注册、门已开、工作调用已执行且返回就绪，但**完成所需的进度/结果字段（`nodeBase+0x28`、`+0x40`）没有生产者**。下一步：定位这两个字段的写入者（应为实际装载/解码进度回填），即本死锁链的最后一级生产者。

- **下一步探针（已构建 build57）**：`[nd]/[nd2]` 动态写监视覆盖两条命令节点基址 `nodeBase-8 .. +0x50`（含完成字段 `+0x28`、`+0x40`），并在布防时打印节点 vtable 与初始值；用于找出“进度/结果回填”的生产者（若整轮 0 次写入，则证明该生产者在本实现中从未运行）。

- **命令节点的类别与“完成设置器”未运行（2026-11-24 02:20，已验证）**：
  - `[nd] watch A=0xaaba4cb8 vt=0x3bec478 f28=0 f40=0 B=0xaaba53a0 vtB=0x3bec478`：两条命令节点同属 vtable **`0x3bec478`** 的类；布防时完成字段 `+0x28/+0x40` 均为 0。
  - 该类 vtable 槽位（静态，已用镜像重定位表定位）：`+0x00=0x2930140`（工作调用）、`+0x08=0x29302d0`、`+0x10=0x2270390`、`+0x18=0x2930330`、`+0x20=0x2930390`（poll）、**`+0x28=0x2930580`（完成设置器：`byte[this+0x4d]=1`、`float[this+0x50]=1.0f`）**、`+0x30=0x29305a0`（清除 `byte[this+0x4d]=0`）。
  - 历史各轮日志中 **`0x2930580`/`0x29305a0` 从未被派发**；`[nd]` 整轮（boot 起）对节点窗口 0 次写入。
  - 结论（已验证）：命令节点的完成设置器**在本实现中从未被调用**——这是死锁链的最后一级：某个“操作完成”事件本应调用 `nodeVt[+0x28]` 把进度置 1.0，但该调用者不存在/未运行。
  - 下一步：`[nset]` 全轮确认 0 调用；随后以“vtable `0x3bec478` 的 `+0x28` 槽”为线索，静态定位所有经由该槽的间接调用点（需按类实例化点/调用点回溯），找出缺失的完成通知者。

- **命令处理器的计时语义与 PLT 导入解析（2026-11-24 02:40）**：
  - 通过镜像 GOT 重定位（`R_AARCH64_JUMP_SLOT`）解析导入名：`0x3128080=nn::os::GetSystemTick`、`0x3128090=GetSystemTickFrequency`、`0x3128040/0x3128050=Lock/UnlockMutex`、`0x3128060=memset`、`0x3128070=memcpy`、`0x3128220=nn::os::ConvertToTimeSpan`、`0x3128230=nn::os::SleepThread`。
  - 处理器尾部：解锁 → 若本轮有节点“完成”（`x27!=0`）→ 用 `GetSystemTick` 计算间隔 → `ConvertToTimeSpan`/`SleepThread` 节流 → 重新加锁并再次遍历；否则直接返回（回到 Receive，等外部消息）。
  - 节点计时：`byte[this+0x4d]`（仅由 vtable `+0x28` 完成设置器置 1）为门；置位后 poll 每次把 `float[this+0x40]` 累加一个常量并夹到 `float[this+0x3c]`；处理器的完成判定正是 `float[nodeBase+0x40] > 0`。
  - 结论（已验证）：**模式的“启动计时”闸门 `byte[+0x4d]` 从未被置位**（设置器 0x2930580 从未调用），因此即便反复 poll，计时进度也不会前进。
  - 下一步：`exp=13`（向 worker 队列突发投递唤醒消息）验证“重复 poll 是否推进计时”；同时定位应为节点调用 `vt[+0x28]`（Activate）的一方——它才是死锁链真正缺失的调用者。

- **exp=13 结果：重复 poll 不推进计时；Clear 被调用、Activate 从未调用（2026-11-24 03:00，已验证）**：
  - 在 stage-4 向 worker 队列突发投递消息（cap=1，实测送达 20 条，worker 逐条处理）：节点计时字段始终 `f40=0 f50=0 b4d=0` —— **仅靠重复处理/轮询不会推进计时**。
  - `[nset] a=0x29305a0 x0=0xaaba4cb8 lr=0x29303e4 tid=18`（以及 `0xaaba53a0`）：**Clear 设置器（vtable `+0x48` 槽）在 boot 期被 poll 的“无表”分支调用**（`[this+0x30] != 0` 时调用 `vt[+0x48]` 并清零 index）。
  - 关键否定：**Activate 设置器 `0x2930580`（vtable `+0x28` 槽，置 `byte[+0x4d]=1`、`float[+0x50]=1.0`）从未被调用**；没有它，poll 的计时分支永不执行。
  - 证实节点 `this` == 节点基址（`0xaaba4cb8`），字段 `+0x4d/+0x50` 与 ours 采样一致。
  - 下一步（已构建，build61）：`[ndvt]` 在 `a∈{0xaaba4cb8,0xaaba53a0} 且 v==0x3bec478` 时记录构造瞬间的 `pc/lr`，定位节点构造者，并在其邻域查找应有的 Activate 调用。

- **exp=14 结果：手动 Activate 后计时确实推进，但流程仍未解锁（2026-11-24 03:30，已验证）**：
  - 在 stage-4 手动写入 `byte[nodeBase+0x4d]=1`、`float[nodeBase+0x50]=1.0`，再向 worker 队列投递唤醒消息：两次处理后 **`f40` 从 0 推进到 0.5**（`[exp14] A: f40=0.5 f50=1 b4d=1`，B 节点相同），随后队列 count 停在 1（worker 进入“有完成项”的内部循环，不再消费新消息）。
  - poll 完成分支（`0x29304c4`）语义：当 `f40>0` 时先把 `float[this+0x50]` 清零，再把 `f40` 按常量累加、到达 `[this+0x3c]`（=1.0）后清零 `f40` 并以浮点参数调用 **`0x29307e0`（全局 Job 注册表 `[0x3cbf658]+0x178` 链表的通知/步进）**。
  - 整轮仍为 `st=4 d40=3 f200=9 l9c=2`：**计时推进是必要步骤，但不是充分条件**；链路继续指向 Job 注册表步进。
  - 下一步（已加入探针）：`[nstep]` 记录 `0x29307e0` 的调用与参数；`[wk2] reg` 转储注册表哨兵/链首/计数，确认装载 Job 是否在该链表上并被步进。

- **命令节点在 boot 期确实走完过计时周期（2026-11-24 03:50，已验证）**：
  - `[nstep] x0=0xaaba4cb8/0xaaba53a0 x1=0x6500ea0 lr=0x2930558 tid=18`（boot 期每节点 3 次）：poll 的完成分支在计时到顶后调用 **`0x29307e0`（全局 Job 注册表通知）**，`x0` 为节点、`x1` 为栈上浮点参数。说明 boot 期计时确实从 >0 一路走完并复位，随后 worker 回到 Receive。
  - 修正：注册表对象应为 **`reg = ld64(0x3cbf658)`**（不是 0x3cbf658 本身）；此前 `[wk2] reg` 读数无效，已修正转储。
  - 结论（已验证）：**模式节点每次被唤醒可推进一个计时周期，周期结束会通知 Job 注册表；停驻期缺的是持续的“周期唤醒”**（boot 期由启动流程提供，之后无人提供）。
  - 下一步：`exp=15` 以 10 Hz 常驻 ticker 模拟周期唤醒，观察节点计时循环是否持续、`0x29307e0` 是否反复触发、以及 `l9c/d40/f200` 是否最终推进。

- **exp=15 常驻 ticker：模式循环被驱动，但 flow 仍不前进（2026-11-24 04:15，已验证）**：
  - 10 Hz ticker 从 `f200=4` 起持续投递唤醒：`[nstep]` 达配额 40（`0x29307e0` 反复触发，说明 boot 期的节点计时周期确实被反复驱动）；但 A/B 节点在 stage 4 的 `f40/f50/b4d` 均为 0（周期已结束/被 Clear），`st=4 d40=3 f200=9` 不变。
  - 注册表（修正地址 `reg=ld64(0x3cbf658)=0x1131ba40`，vt `0x3bb4928`）：**通知链表为空**（`sent=head=0x1131bca0`），`cnt(+0x184)=8`；首元素读数无意义。
  - 结论（已验证）：AsyncPattern 周期唤醒不是 state-4 的门；节点周期会自然结束，且其通知链表为空，装载 Job 不在这条通知链上。
  - 转向：回到 loader 状态字 `l9c=2` 的生产者与注册表的**数组视图**（`+0x188` 计数、`+0x190` 数组）——state-9 处理器遍历的是数组而非通知链；下一步转储数组与首个 Job 的 vtable，确认装载 Job 的注册形态及其期望的完成写入者。

- **装载注册表数组的真实内容（2026-11-24 04:35，已验证）**：
  - `[wk2] arr cnt=2 ptr=0x1131bbf8`；`arr0=0xaaba41c0 vt=0x3bcea90`（即模式节点 `+0x18` 指向的请求 Job），字段为“未设置模板”：`+0x28=0x8000000080000000`、`+0x30=0x7f7fffff7f7fffff`、`+0x38=0xff7fffffff7fffff`（FLT_MAX/-FLT_MAX）。
  - 第二个数组项是 `0xaaba4348`（载荷 `0xaaba4370` 被 memset 清零的 Job）。
  - 这两个条目正是 state-9 处理器 `0x1e3a3dc` 遍历并做“浮点参数有效性检查”（`0x204dc90`）的对象：**参数保持未设置态 → 判定为“无请求”**。
  - 静态：`0x7f7fffff/0xff7fffff` 的写入来自全局“无效参数模板”初始化（`0x10129d0` 一带写入 `0x3c8a1d8..0x3c8a208`），说明 Job 参数复制了该模板且**无人回填实际参数**。
  - 结论（已验证）：死锁链最后一跳 = **请求参数（Job 浮点字段/载荷）从未被填充**；loader/模式节点都在等它。
  - 下一步：从“请求参数应由谁写入”入手——追踪 `arg0x... Job 0xaaba41c0` 的浮点字段（`+0x28..+0x38`）在 boot 期间的所有写入点（构造模板复制 vs 业务回填），并对 orchestrator `0x28344c0` 的参数分支加断点，找出被跳过的回填分支。

## A17 现状总结（2026-11-26 重写，替代此前冗长逐条记录）

**当前状态**：默认/自然启动停在 stage 4；用 `?exp=24`（stairs 强制推进 + 10Hz ticker，已确认无需瓦片 hack）可到 stage 11，但 `d40=3` 不变、`AIDef_*` 从未被 `[fs]` 打开。目标未达成。

**已验证的因果链（按顺序）**
1. 场景引擎在 st=6/st=11 各调用一次 `0x2c4c930` 配置装载任务 `d800`，正常路径下 `0x1e10470` 等场景切换不执行。
2. `d800` 的 `vt[+0x30]`=`0x2c4c8a0` 是 5 条指令的函数：取 `[task+0x10]` 委托 → 同步 `blr` 委托 vt[0] → 结果位写 `task+0xa`。委托链为 `0x1e47a10 → 0x1e479e0 → 0x1e17110 → 0x1e12210`（标题画面后台处理，日文串 `0x36244dc` 佐证）。
3. 该同步调用**从未返回**，因此消费线程走不到 `0x2c4aed8` 的状态回写（5→6），`status` 永远停在 3，`d40` 恒 3。
4. 消费线程经 tid 复核确认 = 常驻 worker 线程本体（`arg=0xb3ee5020`，`wait=0`，PC 长期在 `0x29ea970..0x29eb420` 的几何生成循环内）。该 worker 入口在镜像中有 11 处描述符登记，属设计上的常驻线程。
5. `0x1e12210` 操作的对象是 **`[0x3cca2d8] = 0x97821940`**（`vt=0x3be2090`），**不是**场景对象 `0xb3ea3040`；其 `+0x168` 与内嵌请求对象 `r=0x97821aa0` 的 `r+8` 是同一字节。
6. 请求对象 `r` 的 flags 写入历史（`[w168b]`）：st=0 `0x1` → `0x2`（bit1 置位）→ `0x0a`（`0x2c72754`，紧跟 `bl 0x2c81820` 提交之后）；st=3 `0x0c`（处理器自清 bit1）。
7. 即 **请求在 st=0 就已经提交**（`0x2c72738..0x2c72754`：管理器非空 → `x1=r` → `bl 0x2c81820` → `r+8 |= 8`）。
8. 装载 Job `d8+0x28` 的生命周期只两次：st=0 被 worker Execute 一次；st=3 主线程调用 `TryStart`，此时 `c8=0x7fffffff`、**`d4=1`**（不在 TryStart 要求的 {3,4,5}）→ 被拒绝，此后无 Execute。

**结论**：A17 的缺口不是“请求未提交”，也不是“无对象/对象传错”，而是 **st=3 时装载 Job 处于未入队状态（`d4=1`），`TryStart` 被拒，之后无人再推进**。

**已作废的判断**（保留以免重复走弯）：容器 vt+0x38 是反注册而非 update；管理器 `+0x98` 是线程表而非垃圾值；“`+0x168` bit1 挡住请求投递”；“场景对象未初始化”；“`0x1e10550` 是缺失的构造调用”；“`0x35951c8` 是类绑定表”；“`[d8j]=0` 表示 Job 从未被驱动”；`exp=23` 是重调度诊断手段而非修复。

**探针方法学（重要，避免假阴性）**
- guest 堆地址逐轮变化，**禁止硬编码**；一律在钩子内运行期解析（`sc=[0x3c9f320]`、`d8=[sc+0x8d0]`、`job=[d8+0x28]`）。
- `nx_override` 的宿主 `memset/memcpy/memmove` 快路径**绕过存储钩子**，已加 `[bw]` 区间重叠检测；若目标结构在“被链接前”被初始化，两类探针都看不见（`[d4w]`/`[bw]` 均 0 命中即属此类）。
- 探针配额不要按“调用次数”截断，应按目标对象过滤（曾因启动期占满配额漏掉 st=11 的调用）。

**入队写点已捕获**：按“写 4 字节值 3 且 `[a-0xd4]` 为镜像内 vtable”扫描（`[st3b]`），得到唯一一处同类命中 —— `obj=0xb3a9ec68 vt=0x3c0ede8 lr=0x226cf74 st=0 tid=33`。即该 Job 类的入队路径在 `0x226cf74`；本轮运行中**装载任务的 Job 从未经过该点**（因此 `d4` 恒为 1）。

**入队写点所属函数**：`0x226cec0..0x226cf90`（尾段：`[x19+0xe0]` → `bl 0x3128440` → `stp w0,w8,[x19,#0xd0]` → `vt[+0x80]` → **`[x19+0xd4]=3`** → ret），即“启动并执行该 Job”的例程；该函数**无直接 `bl` 调用者、无数据指针引用**，只能经间接表/虚调用到达（在 Job 类 vtable `0x3c0ede8/0x3bceae8/0x3bb4800` 中均未找到）。

**此前“切换处理器前置门”的地址结论修正（2026-11-28，静态已验证）**：`fn_main_e10470`（runtime VA `0x1e10470`）从地址 `0x3c9f000` 读取偏移十进制 `3480`（`0xd98`），实际检查的是 **`0x3c9fd98`** 的 bit0；不是 `0x3c9ed98`。后者是另一处已追踪的可写场景请求字符串指针槽，二者相差 `0x1000`，不能混为一谈。当前 `[t11]` 探针把 `0x3c9ed98` 记作 `b98`，所以这些 `b98` 值**并未测量** `0x1e10470` 的真实 gate；先前文档第 131 行及相关推断中将 `0x3c9ed98` 当作此门的依据作废。`0x1e0b160` 也独立读取同一 `0x3c9fd98`。

- **直接写入证据（2026-11-28，静态已验证）**：lifted main image `part_0041.c` 中 `fn_main_e48380` 于 runtime PC `0x1e48384` 明确将 byte 0 写到 `0x3c9f000+3480 = 0x3c9fd98`；`fn_main_e483b8` 于 `0x1e483d0` 明确写 byte 1；`fn_main_e483d8` 于 `0x1e483e0` 再写 byte 0（见 `build/lift/main/part_0041.c:4566-4645`）。这些基本块属于一个分支密集的 main-image 例程，周边还写 `+0xd99..+0xd9d` 等相邻字节；证据支持此地址是共享全局状态簇的一部分，但**不确定具体语义，也不能据写点存在推断本轮运行时最后值**。本轮 `[t11]` 新探针没有 entry 命中，因此尚无动态值。后续应按这些 guest PC 对 store 计数并解析调用上下文；若监视通用 store helper，须另外覆盖 `nx_override` 的宿主 memset/memcpy/memmove 快路径。

**exp=23 完成时序与 gate watcher（2026-11-28，已验证；构建间/轮次间结果不稳定）**

- 已验证：三次未完成的新构建实验——300 s `/tmp/a17-exp23-300-20261128.log`（peer）、600 s `/tmp/a17-exp23-600-d6.log`、复跑 300 s `/tmp/a17-exp23-300-repeat-d6.log`，均以 `st=11,d40=2` 结束；replay-off 300 s `/tmp/a17-exp23-300-replayoff-d6.log` 也同样停在 `st=11,d40=2`。600 s 末段 steps=2,935,029,798、draws=223370、presents=35287、clears=24246；不存在 `unlifted`/`ABORT`/guest fault。日志 400000 行上限导致早期事件被截断，不能据 600 s 日志内探针条数推断“整轮只有 N 次”。
- 已验证：此前 2026-11-26 `/tmp/a17fix300.log` 在 steps≈1.465e9 完成 `d40 2→6`、转 stage 12；新版前三轮未完成。但**后续最新的 gate watcher 300 s 轮 `/tmp/a17-gate-watcher-300-d6.log` 又成功完成**：`[d40x] 0x2→0x6 state=0xb`（行 197328），随后 `[wd] steps=1344985570 st=12 d40=6 ...`（行 199069），最终 stage 转为 0；因此“新版稳定不能完成”“不是只是慢”的结论作废，完成时序具有轮次差异。
- 已验证（gate store）：`[g98w]` 命中一条 `a=0x3c9fd98 sz=1 old=0 new=0 pc=0x1e483e0 lr=0x1e48324 st=3 tid=1`（行 22810）。它写回 0 而非置 1，`[wd] g98=0` 持续；`[t11] x0=`（处理器入口 `0x1e10470`）本轮仍 0 命中。此证据说明该 guest 基本块执行了一次同值清零，但**不支持 gate 被 1→0 解锁，也不能说明 handler 已进入**（handler 先检查 `[0x3ca51d0]` 非空，再读 gate）。
- **d40 writer 探针缺口定位（静态已验证，动态 writer 待验证）**：成功轮的 `[d8]` 观察到普通写入 `d8+0x40` 值 1（`pc=0x1e0af34`）与 2（`pc=0x2c4cd34`），但 `d40x` 后续采到 2→6 时没有对应 `[d8]`/`[d8w]`/`[d8b]`。`runtime/include/nx_ops.h` 的对齐 4/8-byte `nx_excl_store` 直接对 `nx_mem+phys` 调用 `__atomic_compare_exchange_n`，不经过 `nx_watch_store`，因此现有普通 store watcher 会漏掉成功的 STXR/CAS 更新。待验证假设：2→6 通过 exclusive store 写入。源码已追加 `[d8x]`：仅在物理地址等于运行期解析的 `nx_w_d8+0x40`、size=4 且 st>=7 时记录 `cmp/desired/post/ok/VA/phys/pc/lr/tid`；探针不改语义。尚未重新构建/运行，不能先断言它就是实际写者。
- 已验证：本轮门禁构建 exit=0，`botw_main.wasm` mtime 10:37:17；r3+r4 `2 passed (4.6s)`，`/tmp/d6-gate-r3r4.log`。gate watcher spec `tests/browser/zz_a17_gate.spec.mjs` exit=0，`1 passed (5.1m)`。
- 已验证：watcher 构建轮关键状态：`swb=1`，stage 11 后 `d40 2→6`，`nx0` 计数 0→24；draws 16511→24313 后随 stage 12 继续增长。无 d8 store-watch 命中。
- 已验证（旧/新构建共有）：未完成轮之间 st=11 入口 `draws=16511 clears≈16188`、`[t11] chain`（0x1e0c130）序列及 `[hack2]` 强制推进 4→5、5→6、7→8 相同；但这些局部相同不足以证明后续线程交错/任务进度相同。`replay=off` 未完成只排除“WebGPU replay 是唯一原因”，不排除一般调度因素。
- **结论修正**：之前基于三轮未完成运行把 A17 归因为确定性 guest 行为差异，证据不足。当前只可说“同一诊断构建下完成时序不稳定；gate watcher 轮的 `0x3c9fd98` 全程采样为 0，唯一记录写入为 0→0”。下一步优先比较成功/失败轮次的任务与线程进度，并按 st/tid 过滤探针，避免配额/日志环截断；不要再把 gate 写点或 `swb=1` 单独当成解锁/完成根因。
- 方法学：（a）`[t11] chain` 40 条配额在 st=11 早期耗尽，后段无探针证据；按 st/tid/目标对象过滤。（b）worker `logs` 数组上限 400000 行，长轮丢最早行；早期计数用 ≤300 s 轮或落盘前快照验证。（c）`gate=1024` 是瓦片门 `0x3cc4a40+0xd0`，`g98=` 才是 gate byte `0x3c9fd98`。

**`0x226cec0` 的调用者（2026-11-26，`[stt]`）**：整轮 40 条全在 st=0，`lr` 均为 `0x4329e88`（guest 线程 trampoline）→ 它是**线程入口**，被各 Job 线程在启动时调用；`vt=0x3c0ede8`（装载类）的实例在 st=0 有多个被启动（tid 10/11…），但**装载任务本体的 Job 未出现**。探针配额再次被启动期占满（应按 st>=3 或 vtable 过滤）。

**过滤后结果（`[stt]`，按 `st>=3 || vt==0x3c0ede8`）**：40 条全为 `vt=0x3c0ede8`、`lr=0x4329e88`、**全部 st=0** —— 该 Job 类在启动期被大量实例化并启动，说明“启动/线程入口”机制完好。结合 `[jl]`（本 Job st=0 Execute 一次、st=3 仅 TryStart 被拒），可判定：**缺失的是 st=3 时把它重新推入队列（`d4=3` + 调 `0x226cec0`）的那一步**，而不是启动能力。

**`0x2c81820` 内部只有两个调用**：`0x2c4d5c0`（`0x2c81950`，主要处理）与 `0x117e760`（`0x2c819bc`）—— 提交逻辑实际在 `0x2c4d5c0` 内完成，它才是“请求 → Job 入队”的真实落点。

**提交链静态结构（2026-11-26，已验证）**：`0x2c4d5c0` 内部 `0x2c4d690: bl 0x2c4c930`，调用链为 `0x2c81820 → 0x2c4d5c0 → 0x2c4c930`。`0x2c4c930` 的入队判断允许任务状态 `{0,1,6}`，状态 3 走拒绝分支。单次 `exp=23` 实验曾通过把该任务的 3 写回 1，随后观测到该次运行的 `d40 3→6`、stage 12；这是当时支持“重复提交门参与阻塞”的因果证据，不等于证明它是充分根因。

⇒ **此前“A17 单一根因定案”修正为待验证假设**：当时推测装载任务状态 3 使重提交被拒，并以此解释同步委托/状态写回停滞；但 2026-11-28 同一新版构建的 300 s 和共享会话 600 s 复跑都发生 `[swb] 3→1` 后仍停在 `st=11,d40=2`，没有 stage 12。这证明“状态 3→1 + 重提交放行”不足以保证本轮装载完成，原本的“唯一根因/根因定案/链条闭合”措辞作废。当前需分别确认：addJob 是否真的重新配置并启动了该任务、任务 delegate 的返回/线程进度、以及 d40 后续 2→6 的生产者；在获得这些运行时证据前，不把 A17 归因锁定为单一根因。

**A/B 判定已完成（`[wb]`，2026-11-26）**：在 `pc==0x2c4aed8` 且 `st>=3` 条件下记录到 **20 条全部 `v=0x5`** 的回写（task 多样，tid 11/12/13/30/31…）⇒ **消费路径在 st≥3 对其它任务正常返回**，只有装载任务 d800（tid=36）不返回。**结论：属 A 方案——问题局限于该任务的委托链**，不是消费线程整体失效。

**重提交调用路径假设（2026-11-26，静态）**：`0x1e12388` 之后存在对 `0x2c72010/0x2c72680` 的调用；`0x2c72680` 内包含提交调用 `0x2c81820`（`0x2c72738..0x2c72754`）。静态结构说明该路径可重提交任务，但仅凭指令路径不能断言目标运行期间反复走到这里、每次均因状态 3 被拒，或它就是不返回的原因。`exp=23` 单次运行的 3→1 后续变化曾支持这一假设，但 2026-11-28 复跑未再完成 d40 2→6；因此本段“因状态 3 被拒→上层反复重试→处理器不返回”的运行时因果链未被稳定验证。

⇒ **A17 根因尚未定案**：允许受控 3→1 回写是诊断手段/暂存 workaround，不是已证明充分修复。后续应以目标任务身份过滤，直接记录 addJob 返回、delegate 入口与返回、worker 对该 task 的状态变化和 d40 2→6 写点；任何暂时改变状态或放行重提交的实验都必须保持可识别、带计数并与默认语义隔离。

**诊断性介入（2026-11-26 起，当前实现默认开启；非充分修复）：“状态回写先行 / 重提交放行”**
- 位置：`runtime/src/overrides.c` 的 `nx_override` 入口 `a == 0x2c4c930`（`JobQueue::addJob`）。
- 条件：`x0 == [scene+0x8d0]`（装载任务 d800，运行期解析，禁止硬编码）且 `[x0+0x40] == 3`——即“任务仍处于运行中，却收到重提交”。
- 动作：先把状态写回 **1（空闲/就绪）**，再让原有 `{0,1,6}` 闸门（mask `0x43`，`0x2c4c9b0`）放行；`addJob` 随后重新配置并执行该任务，装载自然走 3→2→…→6。
- 作用域：仅 d800（`[wb]` 20/20 其它任务正常返回并写 5，保留“拒绝重复提交”的原始语义）。
- 计数/日志：`[swb] load task <task> status 3 -> 1, re-submission released st=.. n=.. tid=.. lr=..`（前 8 次及每 64 次），计数 `nx_wb_state_n` 输出到 `[wd] ... d40=.. swb=..`。
- 依据：`exp=23` 的同一 `3→1` 写入实测让 `d40 3→6`、stage 12；本实现取代该诊断 hack。
- 验证（2026-11-26）：
  - 门禁 `r3+r4`：`2 passed (3.5s)`，无 `unlifted target`/ABORT（`/tmp/gate-r3r4-a17fix2.log`）。
  - 300 s（`?limit=300000&exp=23`，`/tmp/a17fix300.log`）：`[swb] load task 0xb3ee53f0 status 3 -> 1, re-submission released st=6 n=1 tid=1 lr=0x1e0af38`（行 169227）；`[d40x] 0xffffffff -> 0x3 state=0x4` → `0x3 -> 0x2 state=0x7`（行 169303）→ `0x2 -> 0x6 state=0xb`（行 194557）；末段 `[wd] st=12 d40=6 swb=1 ... draws=25240 presents=21836 clears=16541` 稳定；无 unlifted/ABORT/guest fault。
  - 默认启动对照（150 s，`/tmp/a17default150.log`）：`st=4 d40=3 swb=0` 全程不变、无 `[swb]`、无 fault ⇒ 默认启动（无 stairs）在 150 s 内不到达该重提交点，受控修复不改变默认行为。
  - **复现边界更新（2026-11-28，本轮 `?limit=300000&exp=23`）**：`[swb]` 仍命中一次（st=6，状态 3→1，task=`0xb3ee53f0`），但本轮只走 `st=0→4→5→6→7→11`，`d40=3→2` 后在 st=11 停留；末段 `[wd] st=11 d40=2 swb=1`，未到 stage 12。故 11-21 行的成功轮次不能外推为每轮稳定复现；“本轮未完成”并不推翻已发生的状态回写，只说明该 300 s 组合未重现 `d40 2→6`。黑屏截图 `/tmp/nxweb-exp23-300-20261128.png`；重放统计 frames=7625、draws=37716、presents=20542、clears=17000、textureSkips=0，skipped=289（noProgram=287、pipelineBudget=2）。未见 unlifted target、guest memory fault、ABORT 或 WebGPU fatal/error 匹配。`0x1e10470` 入口探针 0 命中，因此正确 gate 地址 `0x3c9fd98` 本轮没有运行时采样；其值/写入者仍未知。
- 说明：该写回目前默认开启（条件本身即作用域），但新构建复跑证明它**不保证** d40 完成，故不能再称为“已验证修复”。需审视是否将其移至实验开关，避免未确证改动影响默认路径；移除前保留对应诊断数据，并继续追查 `0x2c4c8a0` 同步委托与工作线程进度。

**下一步（更新至 2026-11-28）**：旧的“只需找 `0x226cec0` 调用者”入口不足以解释复跑后 d40 仍停 2，暂不优先重复该扫描。对 `0x3c9fd98` 和运行期解析的 `[d8+0x40]` 已补充写探针 `[g98w]`/`[d8w]`，并在 `nx_override` 的 `memset/memcpy/memmove` 快路径增加区间重叠探针 `[g98b]`/`[d8b]`；它们目前只是未编译源码。**验证受阻（2026-11-28）**：默认三模块 build 被工具权限分类器拒绝，因为脚本会写受保护的 `build/**`；未尝试替代方式绕过，也未对旧 wasm 运行测试。下一步需经授权完成默认 build、确认 wasm mtime，再跑 r3/r4 与 exp23 定向轮；编译成功后检查 gate 与 d40 writer 的 `pc/lr/tid/st`，再按任务对象跟踪 `0x2c4c930` 的配置/返回、delegate 入口和返回、worker 进度，建立 `3→1→2` 后为何没有 `2→6` 的动态链。临时写回在确认前视为默认开启的未验证介入，不新增语义补丁。

**实验开关**：`?exp=23`（stairs + 瓦片门 + 10 Hz ticker；本次受控修复的验证组合，写回已改为默认开启）、`?exp=24`（干净基线：stairs+ticker）、`25`（强制 `scene+0x168` bit1，已证明无效）、`26`（协议对象运行期扫描）。全部为 TEMP DEBUG，位于分支 `wip/a17-diagnostics`，合入 main 前须剥离。

**验收拆分**：C3「标题画面可见」优先，再冲 D「大高原可玩」。**此前“黑屏仅因场景内容未产生、与 A17 同源”的因果归属作废/待验证**：成功轮 `[drawd]` 的 UI VS=`e4b5b096…`、PS=`ecb4242…`；VS manifest `cbufs=1`，对应 `.res.json` 明确为 `{binding:1, slot:3}`，WGSL `vp_c3_` 位于 `@binding(1)`；同一 NVN draw packet 仅绑定 `stage=0,index=0` 的 UBO（guest VA `0xa066e000`，有非零数据）。当前 `planFor()` 把 SPIR-V `old_binding=1` 直接拿来与 NVN packet `u.idx` 匹配，故会 miss `idx=0` 并给 binding 1 填零缓冲；这是已验证的**映射缺口**，解释了 vertex uniform 数据为何未进 shader，但修复后画面效果仍待动态验证。需从反射的 Maxwell cbuf `slot` 与 NVN UBO index 建立经证据支持的映射（本例 slot 3 → NVN index 0），不可用 `old_binding` 代替。另一次 `[drawd]` 采样 `0xa064c000`、render target 为 `0x111cd000`，因此先前用唯一纹理猜测交换链的结论也不足以证明 blit 目标身份。A17 状态门与 C3 渲染缺口暂按独立未决项处理。
