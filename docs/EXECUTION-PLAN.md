# NxWeb 执行计划（自动推进）

目标：BOTW 1.6.0 在 Chrome 中从启动走到可玩场景（大高原），持续以“定位 → 修复 → 构建 → 测试 → 提交”的闭环推进。
规则：本清单是唯一进度源；每完成一步立即勾选并继续下一步；发现新问题时**插入**到相应位置并继续，不中断询问。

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
      即：**仅当 `[scene+0x8c9]==0` 才调用切换处理器 `0x1e10470`**。`0x1e10470` 另有前置条件：`[0x3ca51d0]!=0`、`[0x3c9ed98]` 首字节 bit0==0、且 `[0x3ca51d0]+0x3c ∈ {0xa,0xb,0xc,0xd}`，否则立即返回。
    - **自我阻塞链**：第 101 tick 的 state>=0xb 路径（`0x1df312c..0x1df3148`）恰好把 `[scene+0x8c9]` 置为 `(w1&1)=1`（同时清 `[0x3c9f348]`、写 delegate `0x3c9f088`）；而清除 `+0x8c9` 的唯一（热路径）写点在 `0x1e081ac`，属于 `0x1e0bcd0` 的另一分支。若该分支不执行，`[scene+0x8c9]` 永远为 1，`0x1e10470` 永远不被调用——与“请求已发出、整轮不消费”的观测完全吻合。
    - **待运行时确认（探针计划）**：`[tm]` 入口 `0x1e0bcd0`；`[tm2]` 片段 `0x1e0cb14` 与 `0x1e081ac`（lifter 对跨 FDE 条件分支会 `nx_next=target; nx_dispatch()`，emit.py:231，故片段入口探针有效）；`[tf]` 入口 `0x1e10470`；`[tx]` `0x1e50e40`；`[ty]` `0x1e51320`；一次数据快照打印 `0x3c9f40b/0x3c9f40c`、`[0x3ce1e30]+0x5c0/+0x5c8`、`[scene+0x8c9]`、`[scene+0x6e5]`、`[0x3c9ed98]` 首字节、`[0x3ca51d0]+0x3c`、`0x3c9f404`、`[0x3ca49e8]+0x40`。若 `0x1e0bcd0` 根本不运行，则下一步是找“应由谁提交 vtable `0x3b6ba60` 的栈 delegate”（构造点 `0x1dfee78`，同函数在 `0x1dfee24` 调 `0x1e011b0`）。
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

## A17 装载死锁全链路（2026-11-24 汇总，供后续会话直接接续）

停驻态：`st=4 f200=9 l9c=2 d40=3` 永久不变（≥900 s 观察）。已验证的分层链条：

1. **flow 请求**：state-8 构造描述符 `{vt=0x3bb22f8, name="AIDef_Game.product.byml", flow+0x348}` → 编排器 `0x28344c0` 创建 worker 线程（entry `0x432e240`，arg `0xaaba4000`）与请求 Job，并注册到 Job 注册表；该文件**从未被 `[fs]` 打开**。
2. **AsyncPattern worker**：线程对象 `0xaaba1118`（vt `0x3bec4c0`），Execute `0x226db10` 从嵌入队列取消息；命令处理 `0x29305b0`：poll(`+0x20`=0x2930390) → 门 `byte[0x3ca3888]` → work(`+0`=0x2930140)，完成判定 `float[node+0x40]>0 || [node+0x28]!=0`；**Activate 设置器 `0x2930580` 从未调用**（Clear `0x29305a0` 在 boot 被调用）。节点周期在 boot 可被驱动（`0x29307e0` 通知 3 次/节点），10 Hz ticker（exp=15）可继续驱动周期但 flow 不变。
3. **注册表**：`reg = ld64(0x3cbf658) = 0x1131ba40`（vt `0x3bb4928`）；通知链表为空；数组 `cnt=2`：`[0]=0xaaba41c0`（vt `0x3bcea90`，参数为“未设置模板” FLT_MAX/-FLT_MAX）、`[1]=0xaaba4348`（载荷 `0xaaba4370` 全零）。
4. **loader 对象** `0xb3ea2e40`（vt `0x3b6d670`）：`+0x9c=2` 仅构造期写入，**全轮无任何写者** → state-9 的 `l9c==0` 迁移永不发生。
5. **请求 Job** `0xaaba41c0`（vt `0x3bcea90`）的 poll `0x226de70` 是依赖位图状态机（依赖槽为空 `0x8000000080000000`），但该 Job **从未被 TryStart/步进**。
6. **applet/scene 目标表** `0x3ca38xx` 在 stage 4 取值为 `1,1,0x60,1,0xa8,0,0,1`；各 matcher（`0x2930140`/`0x25d3310`/`0x25d4460`）对传入目标返回“就绪”。

根因判断（有证据的假设）：**请求 Job 的参数/载荷无人回填、且 Job 无人步进**——即“请求提交方”未执行；flow 只创建并注册了 Job。

下一步（按成本排序）：
A. `[rq]` 监视请求 Job 字段写入（build67），确认仅有构造模板复制、无业务回填；
B. 以 Job poll `0x226de70` 为入口，找出应调用它的调度方（TryStart / 消息 / loader 数组是否本应调用 poll 而非 vt[0]）；
C. 若确认缺失的是 applet 场景激活服务，按 Horizon 语义补齐后再复测。

- **请求 Job 由独立管理器线程步进（2026-11-24 04:50，已验证）**：
  - `[rcall]`（x0=请求 Job `0xaaba41c0` 的所有派发，80 条）：**tid=19** 在 `lr=0x28697dc/0x2869834/0x28698b8/0x2869980` 反复调用 `vt[0]=0x25d3310`（目标 matcher，`x1=&0x3ca3890`）与 `vt[+0x28]=0x25d3510`（返回 `byte[job+0x17c]&1`）；
  - 主线程（tid=1）在 `lr=0x1e3a484/0x1e3a4c0`（state-9 处理器）也调用同样的两个方法。
  - 管理器函数 `0x2869760`：遍历注册表数组（count `+392`、array `+400`），matcher 返回 1 时读 `byte[job+0x17d]`、调用 `vt[+0x28]` 取标志并按 `0x80000000` 掩码汇总。
  - 结论（已验证）：**请求 Job 并非无人步进**——管理器线程与 state-9 处理器都在查询它；但查询只读 matcher/标志位，**没有任何“启动装载/回填参数”的调用**。缺口仍是“谁把请求参数/载荷写进去并启动实际 I/O”。
  - 下一步：以 `byte[job+0x17c]/+0x17d` 与 `vt[+0x28]` 为线索，找出应有而缺失的“请求已提交”写入（或调用 `vt[+0x20]` poll `0x226de70` 的调度方）。

- **请求 Job 参数从未被业务回填（2026-11-24 05:05，已验证）**：
  - `[rq]` 监视请求 Job `0xaaba41c0` 的 0x80 字节窗口，整轮共 27 类写入，全部来自 **tid=1、pc∈`0x226e48c..0x226e56c`（函数 `0x226e3b0`，经 `lr=0x226e408` 从其调用方进入）**：
    - `+0x08/+0x0c/+0x10/+0x14 = 0`；`+0x18/+0x1c = 0x80000000`（依赖槽“空”哨兵）；`+0x30..+0x7c` 全部写 **0**。
  - **没有任何来自 fs/loader/管理器/模式节点的参数回填写入**。Job 的载荷/参数从构造起就是“零 + 空依赖哨兵”。
  - 结论（已验证，链条闭合）：**请求参数未提供 → 实际 I/O 从未发起 → 载荷恒空 → loader 判定“无请求” → `l9c=2` 无人写 0 → state-9 永久等待**。根因是“请求提交方”（提供参数并启动装载）未执行。
  - 下一步：检查 flow 传给编排器的描述符（`{vt=0x3bb22f8, name, flow+0x348, u16@+40=0}`）中的参数/计数字段——重点验证 `sp+336`（u16=0）是否为“参数个数”，以及 `0x28344c0` 内部是否存在“参数为空则跳过回填”的分支；据此找到缺失的上游（应为场景/UI 层提交真实装载请求的位置）。

- **请求 Job 处于“未初始化/不可启动”状态（2026-11-24 05:20，已验证）**：
  - `[orc] d=0x9eff810 lr=0x1e3aa00 | +0x28=0x978217e0(管理器对象) +0x40="AIDef_Game.product.byml" +0x48=flow+0x348 +0x50=0`。
  - `[wk2] jf`（请求 Job `0xaaba41c0`）：`+0xc8=0x1e1e1e1e1e1e1e1e`（**8 字节 0x1e 填充**，而非 Job 的标准哨兵 `0x7fffffff`）、`+0xd4=0x01010101`、`+0xd8=0x01010101`。
  - 按 `Job::TryStart` 语义（要求 `[+0xd4]∈{3,4,5}` 且 `item==[+0xc8]`），该 Job **不可能被启动**；对比可正常运行的 worker 池 Job（`[ts]` 中 `want=0x7fffffff`、`state=1`）。
  - 结论（已验证）：请求 Job 的**标准初始化未完成**（关键字段仍是堆填充值），因此“启动/装载”无法发生；这解释了为何所有管理器只做只读查询。
  - 下一步：定位本应写 `+0xc8=0x7fffffff`、`+0xd4=3` 的 Job 初始化路径（对照 worker 池 Job 的构造/`TryStart` 前置状态），确认我们的构造分支为何被跳过——这是当前最具体、最可修的一跳。

- **修正：请求 Job 的 0x1e/0x0101 是构造期设计值，非未初始化（2026-11-24 05:35）**：
  - 定位到请求 Job 的构造内联块 `0x2838064`：先调用基类参数初始化 `0x226e100(obj, 0x14, 0x18)`，随后写 vptr `0x3bcea90`、`+0x138=0xf`、`+0x17c(u16)=0x510` 等。
  - `0x226e100` 明确写入 `+0xb0=0x1e`、`+0xb1..+0xc8` 的 `0x1e` 填充、`+0xd1/+0xd9=0x0101…` 等——即 `+0xc8=0x1e1e…`、`+0xd4=0x01010101` 是该 Job 子类的**设计初始值**（“未设置”标记），不是堆垃圾。
  - 因此此前“Job 未初始化/不可启动”的判断**作废**；该子类不走 `Job::TryStart` 队列协议，而由管理器线程调用 `vt[0]`/`vt[+0x28]` 查询。
  - 下一步：确认该子类的 `vt[+0x20]=0x226de70`（依赖位图 poll）是否有任何调用者（若无，即“装载步进”缺失的直接证据），并检查 `vt[+0x30]=0x25d3520`、`vt[+0x38]=0x226dfa0`、`vt[+0x40]=0x226e040` 的运行情况。

- **装载步进的目标身份不匹配（2026-11-24 05:50，二进制级已验证）**：
  - 注册表调度器 `0x226ede0` 会遍历注册表数组并调用每个对象的 `vt[+0x20]`；boot 期实测请求 Job 的 poll 被调用：`[jcall] a=0x226de70 x0=0xaaba41c0 x1=0x10 lr=0x226ee5c`，随后调用 `vt[+0x30]=0x25d3520`（子任务链步进）与 `0x226dfa0` 等。
  - 步进 `0x25d3520` 对每个子任务（`0xaaba4348`/`0xaaba4800`）调用其 `vt[0]` 匹配器，**传入常量目标 `0x3ca38a0`**（原指令 `0x912282f7 = add x23,x23,#0x8a0`）。
  - 子任务为基类 Job（vt `0x3bceae8`），其 `vt[0]=0x25d4460`，只接受 `0x3ca49c8`（`add #0x9c8`）或 **`0x3ca38b0`**（`0x9122c108 = add x8,x8,#0x8b0`）——**与传入的 `0x3ca38a0` 相差 0x10，永不等价**，匹配器恒返回 0，子任务链无法推进。
  - 结论（已验证）：装载链停在 **applet/scene 目标对象的身份比较**上（`0x3ca38a0` vs `0x3ca38b0/0x3ca49c8`）。下一步用 `exp=16` 让该匹配器对 `0x3ca38a0` 返回 1，验证这是否正是解锁装载的最后一门；若解锁，再回溯“为何目标应为 0x3ca38b0 而被传成 0x3ca38a0”（疑似场景对象基址/子对象偏移）。

- **exp=16 负结果：强制目标匹配仍不触发装载（2026-11-24 06:05，已验证）**：
  - 对 `0x25d4460` 在 `x1==0x3ca38a0` 时强制返回 1：命中 20 次（子任务 `0xaaba4348`/`0xaaba4800`/`0xaaba4ee8`，`lr=0x25d3638/0x25d371c`，另有 `lr=0x1f88ba4` 的第二个调用方）。
  - 结果仍无 `AIDef` 的 `[fs] open`，`st=4 d40=3` 不变。
  - 结论（已验证）：目标身份匹配不是唯一门；匹配通过后子任务链只是被标记（`+40=1、byte+56=1`），**并未执行装载**。缺的实际 I/O 动作在更深一层（子任务自身的 poll `vt[+0x20]=0x25d4600` 或其后继步骤）。
  - 下一步：确认子任务（基类 Job）的 poll `0x25d4600` 是否被注册表调度器调用；若从未调用，则“子任务步进”缺失；若调用而仍无 I/O，则沿其分支继续。

- **子任务 poll 同样由注册表调度器驱动（2026-11-24 06:15，已验证）**：
  - `[jcall]` 分布：`0x226de70`(poll)×7、`0x226dfa0`×21、`0x25d3520`(step)×7、`0x25d4460`(matcher)×15、`0x25d4600`(子任务 poll)×10。
  - 子任务 poll 由 `lr=0x226dee4`（注册表调度器 `0x226ede0` 的数组循环）调用，对象为 `0xaaba4348`/`0xaaba4800`/`0xaaba4ee8`。
  - 结论（已验证）：注册表调度器同时驱动请求 Job 与其子任务的状态机；无 I/O 的原因在子任务 poll 内部条件（`byte[sub+381]` 与子对象虚调用结果），即仍在等待某个“applet/scene 就绪”状态。
- **exp=17（阶梯 + 10 Hz ticker + 瓦片门）运行中**：目标是在强制推进 4→5→…→11 的同时，用 ticker 保持 AsyncPattern 周期，观察标题场景装载 `d40` 是否 2→6、`0x1e10470` 是否进入、以及 `MapTex/Title*` 是否被读取。

- **exp=17 重大进展：ticker 让真实资源流式装载跑起来了（2026-11-24 06:35，已验证）**：
  - 阶梯 + 瓦片门 + 10 Hz ticker：舞台推进 `4→5→6→7→8→11`（`[hack2]` 三次强制），到达 **state 11**；`[t11] chain` 首次打印（`x1=1 b40b=1 e5=0 e6=1 d40=3 f438=0 f43c=256`）。
  - **`[fs] open` 中 `content:/UI/MapTex/MainField/MapTex3_*.sbmaptex` 达 120 次**——此前“无生产者”的瓦片/地图资源在 ticker 驱动下**真实流式读取**。这证明：AsyncPattern 周期唤醒正是资源生产链的缺失输入之一。
  - 剩余门仍是 `d800+0x40: 3→6`（加载完成）；`[g12]`/`[lp]` 显示进程对象 `0x3d1fd78` 仍未创建。`[t11]` 因 `d40!=6` 不调用场景切换 `0x1e10470`。
  - 下一步：在 state 11 + ticker 下观察 `d40` 是否随装载推进到 6（本轮继续跑）；若仍停 3，则完成写入依赖的那个对象/回调（与 `0x3d1fd78` 进度对象）就是最后缺口。

- **exp=17 中 state 11 的装载仍在推进（2026-11-24 06:50，已验证）**：
  - `[t11] chain` 的进度字段：`f438` 依次 2→3→4→5、`f43c` 由 256 变为 **257（bit0 置位）**；`[fs] open` 累计 166 次（`MapTex3_*-0_0` 仍在批量读取）。
  - 即场景淡入子状态 5 的两个条件之一（`f43c bit0`）已满足，剩下的仍是 **`d800+0x40 == 6`**。
  - 场景管理器在 state 11 时 `sm60=0`（无场景状态；boot 期为 6）——管理器处于空闲态，其 per-frame 场景更新未运行。
  - 下一步候选：①等本轮 400 s 观察 d40 是否自然到 6；②若始终停在 3，给 `smgr+60` 加写监视（需要全量重编）定位“场景管理器初始化/复位”的写入者，或实验性把 `sm60` 置为 boot 期合法状态（6）观察是否触发场景 tick 与 d40 完成。

- **exp=17 全程结果：流式装载完成但场景完成写入仍缺失（2026-11-24 07:05，已验证）**：
  - 400 s guest：stage 11 持续（168 个 3 s 采样），`d40` 全程 **3**，`f438` 到 5、`f43c=257`；`MapTex3_*` 等共 120 个文件被读取；截图已生成（`/tmp/nvn-replay.png`）。
  - `[d8]`/`[g12]` 仍只有 boot 期写入（d40 写 3、0x3c9fd78 一次），**无 d40=6、无 0x3d1fd78 进程对象**。
  - 结论：ticker 修复了“资源生产/流式读取”，但 **场景装载完成（d40 3→6）的写入者仍然不存在**——它是当前最后的缺口。
  - 下一步：用 `[dlg]*`（非 flow 委托单独记录，cap 120）在 stage 11 重跑，捕获是否存在 d40 完成委托被调用；若出现即定位目标函数，若没有则该完成回调的生产者彻底缺失，需要按引擎语义补齐（对照 `0x2253ce0` thunk 的调用约定与 loader 类方法）。

- **stage-11 全程无任何非 flow 委托（2026-11-24 07:25，已验证）**：
  - 用 `[dlg]*`（非 flow 委托单独记录）重跑 exp=17（300 s guest，stage 11 停留 102 个采样）：**非 flow 委托计数为 0**。
  - 静态：场景装载器类（vt `0x3c0ef00`）的 vtable 槽（`0x2c4cf60/0x2c4cfe0/0x2c4d1a0` 等）与其它类一样是**目标匹配器**（比对静态全局 `0x3d1fef8/0x3d1ff00/0x3d1ff08/0x3d1ff10`）——同一套 applet/scene 身份机制。
  - 结论（已验证）：`d40` 完成写入所依赖的完成委托在 stage 11 从未被调用；即使资源已真实流式读取（120 个 MapTex），完成通知依然缺失。
  - 正在做：900 s guest 长轮（ticker + 阶梯）验证“完成是否只是吞吐/时长问题”（观察 `d40` 是否最终到 6）；若 900 s 仍为 3，则确认是语义缺口而非时间问题。

- **900 s 长轮：不是吞吐/时长问题（2026-11-24 07:40，已验证）**：
  - `limit=900000&exp=17&pace=1`：stage 11 停留 478 个采样，`d40` **始终为 3**；`[fs] open` 仅 165 次（首批 MapTex 之后不再有新读取）。
  - `[exp15]` 采样显示 A/B 节点 `f40/f50/b4d` 在 stage 11 全为 0（周期已结束）；`[nstep]/[jcall]/[wcall]` 均达配额（调度仍在跑）。
  - 结论（已验证）：**装载完成（d40=6）不是时间问题，而是语义缺口**——首批资源读完后，完成通知的生产者从未运行。
  - 下一步：采样子任务状态（新探针 `[c11]`：`child=[reg.array[1]]`、`sub=[child+0x20]` 的 `byte[+0x17d]` 与 vtable），确认子任务在等哪个“就绪”状态；据此定位完成通知缺失的一环。

- **[c11] 首发：数组内容在 stage 11 已变化（2026-11-24 08:00）**：
  - `[c11] n=2 ch=0xaaba4d60 b17c=0x17 b17d=0`；`[ch+0x20]` 读出 `0x7f7fffff7f7fffff`（FLT_MAX 参数哨兵，不是对象指针）——说明该数组项是**带参数的任务对象**，其布局与先前子任务（`0xaaba4348`）不同；采样的 `sub` 假设不成立，需按类分别解释。
  - 结论（有证据的假设）：注册表数组在 boot 后由 {请求 Job, 子任务} 变为 {请求 Job, 另一个任务 0xaaba4d60}；子任务完成链在 stage 11 已切换到该任务。
  - 下一步：改为转储 d800 装载器对象（`[[0x3c9f320]+0x8d0]`）在 stage 11 的完整字段（含状态 `+0x40`、委托结构 `{obj,fn,tag}`、任务指针），判断“完成委托是否已装填但从未被调用”。

- **新假设（2026-11-24 08:15，待验证）：pace=1 暂停重放可能自锁装载完成**：
  - `?pace=1` 在 `stage<11 或（stage==11 且 load_state≠6）` 时暂停 NVN 重放；若场景装载的完成依赖帧回调/present 推进（重放侧驱动），则 `d40` 永远到不了 6 → 重放永远不恢复 → 自锁。
  - 历史旁证：开启重放时 d40 长期 3；关闭重放时 state 5 的 d40 曾到 6。但此前缺 ticker，资源流未跑起来。
  - 下一步实验：`exp=17&pace=0`（重放开启 + 阶梯 + ticker，limit 300 s），观察 d40 是否 3→6、`[t11]` 是否进入 `0x1e10470`、以及 MapTex 是否继续增长。

- **d800 装载器对象在 stage 11 的完整字段（2026-11-24 08:30，已验证）**：
  - `[d8o] obj=0xb3ee53f0: vt=0x3c0ef00, +0x08=0x200, +0x10=0xb3ee53b0(委托/回调结构候选), +0x20=0xb3ee5200, +0x28=0xb3ea4b90(任务对象，与 [jt] tsk 一致), +0x40=3(状态), +0x58=0x3c00a40, +0x68=0x3bb7378, +0x70=0xb3ea3a40, +0x78=0xb3ee5370, +0x80=0xb3ee54c8`。
  - 任务对象 `0xb3ea4b90` 是装载任务；`+0x40` 仍是 3。下一步转储 `0xb3ee53b0`（委托 `{obj,fn,tag}`）与任务对象字段，判断“完成委托是否装填、任务卡在哪个状态”。
  - 并行实验：`pace=2`（stage 11 保持重放）验证“装载完成依赖帧推进”的假设。

- **装载任务的完成委托已武装、任务 Job 从未启动（2026-11-24 08:50，关键证据）**：
  - `[d8o] delg0xb3ee53b0: 0x3b6ce10 0xb3ea3918 0x1e479e0 0 0xb3ee5390` —— 委托结构 `{obj=0xb3ea3918, fn=0x1e479e0, tag=0}`（非虚，直调 `0x1e479e0`；该函数通知 `[obj+88]` 的 `vt[+0x10]`）。
  - `[d8o] task0xb3ea4b90: vt=0x3c0ede8, +0x08=0xb3ea3a40, +0x10=0xb3ea3c18, +0x18=0xb3ea4cc8, +0x20=0x3a6e6c0, +0x28=0x368fc72, +0x30=0x3c0eea0, +0x38..+0x50 自环链表, +0x58=0xb3ea4d58`。
  - 任务类 vtable `0x3c0ede8` 是 **Job 子类**：`+0x18=TryStart(0x226dbb0)`、`+0x20=Pop(0x226dc10)`、`+0x80=Execute(0x226db10)`、`+0x88=0x2c4c210`（本类命令处理）。
  - **`[ts]` 全轮启动列表中没有 `0xb3ea4b90`** —— 装载任务 Job 从未 `TryStart`；其队列 `q=0xb3ee5200`（来自 `[jt]`）也没有被消费。
  - 结论（已验证）：**负载任务的完成委托已装填，但承载它的 Job 从未启动**，因此完成通知永远不会被调用。这与“`d40` 恒 3、无 fs 后续读取”完全一致。
  - 下一步：在 stage 11 转储 task `+0xc8/+0xd4/+0xd8` 与队列 `0xb3ee5200` 的 `array/cap/count/head`，判定该任务是否处于可 TryStart 的合法状态；若可，做实验性 `Send(job+0x38, want)` 并观察委托/`d40` 是否被驱动。

- **pace=2 观察（2026-11-24 09:05，阶段结论）**：stage 11 保持重放（52+ 采样）时 `d40` 仍为 3、非 flow 委托仍为 0 —— “完成依赖帧推进”假设**暂未成立**（大概率同样卡在从未启动的装载任务上）。
- **装载任务对象解析（静态）**：task `0xb3ea4b90` 的类 vtable `0x3c0ede8` 为 Job 子类（`TryStart/Pop/Execute` 槽齐备，`+0x88=0x2c4c210` 本类命令处理）；构造 `0x2c4c110 → 0x2c4a7e0` 初始化基类链表。其队列 `q=0xb3ee5200` 在 `[jt]` 中显示 `array=0、cap=1` —— **队列缓冲未分配**，任务既未 TryStart 也不具备接收消息的缓冲。
- 下一步：转储 task `+0xc8/+0xd4/+0xd8` 与队列 `array/cap/count/head`，确认是否“可启动”；若缓冲为空，则定位应为该 Job 分配队列缓冲/发起 TryStart 的初始化路径（scene loader 的任务启动逻辑）——这是完成链的最后缺口。

- **pace=2 结论（2026-11-24 09:20，已验证负结果）**：stage 11 保持重放达 52+ 采样，`d40` 仍恒为 3、非 flow 委托 0 次 → **装载完成与帧推进无关**，卡点确认为“装载任务 Job 未启动/队列缓冲未初始化”。

- **装载任务字段与队列位置修正（2026-11-24 09:35）**：
  - `[d8o] taskc0: +0xc0=0, +0xc8=0x7fffffff(TryStart 等值哨兵), +0xd0=0x10833cd10, +0xd4=1, +0xd8=1, +0xe0=0xb3ee5020, +0xe8=0xb3ea5000`。
  - **修正**：`d800+0x20`（0xb3ee5200）不是消息队列（其 +0x20..+0x40 为垃圾读数）；任务 Job 的队列应在 **task+0x38 = 0xb3ea4bc8**（与 +0x38/+0x40 自环链表一致）。此前 `[jt] q=` 的解释作废。
  - 下一步（build78）：转储真实队列 `0xb3ea4bc8` 的 `arr/cap/cnt/head/mtx/cond` 与 task `+0xc8/+0xd4`，判定队列是否可用、任务是否具备 TryStart 条件；若条件满足，用实验向该队列投递 `item=[+0xc8]` 并观察委托/`d40`。

- **修正（关键）：装载任务的队列已初始化且有等待线程（2026-11-24 09:50，已验证）**：
  - `[d8o] tq0xb3ea4bc8 c8=0x7fffffff d4=0x1 arr=0xb3ea4d58 cap=32 cnt=0 head=1 mtx=0 cond=0x1000081e`。
  - 即：任务 Job 的消息队列 **已初始化**（数组 `0xb3ea4d58`、容量 32、空），cond 字里有一个**等待者线程句柄 `0x1000081e`** —— 任务 Execute 循环**正在运行并阻塞等命令**。
  - 此前“任务从未启动/队列未初始化”的判断**作废**（那是错读了队列对象）。
  - 现在的缺口收敛为：**没有任何一方向该队列发送装载进度/完成命令**（`cnt=0` 长期不变）。
  - 下一步（exp=19）：在 stage 11 向该队列投递一条唤醒消息并广播 cond，观察命令处理 `0x2c4c210` 是否被驱动、完成委托 `0x1e479e0` 是否被调用、`d40` 是否 3→6。

- **装载工作线程在真实工作（2026-11-24 10:05，已验证）**：
  - `[gt] thread 30`（tid=35，arg=`0xb3ee5020`，与 task `+0xe0` 一致）：43 个采样的 pc 分布在 `0x437ec34/0x437ea6c/0x437eb3c`（等待）与 **`0x29ec988/0x29ec990/0x29ec994`（主模块字节写循环，含 v8–v15 向量与 32 位 xor/shift——哈希/解码类例程）**、以及 sdk `0x452ce3c/0x44e415c`。
  - 即：装载 worker **活着且在做哈希/解码/拷贝工作**，不是空转；`d40` 仍为 3。
  - 结论（有证据的假设）：装载在耗时计算中推进，可能是**吞吐问题**而非语义死锁（但 900 s 内未完成，需更长观察或性能优化）。
  - 下一步：`exp=17` 超长轮（1800 s guest、pace=1）观察 `d40` 是否最终到 6；若仍不到，则确认存在语义停滞点而非纯耗时。

- **性能修复：sdk memset/memcpy/memmove 走宿主实现（2026-11-24 10:20）**：
  - 符号解析：sdk `memset=0x44f7a70`（与 `[itm]` 中 memset pc 一致）、`memcpy=0x44cb770`、`memmove=0x44cbb90`；此前它们以 lift 字节循环执行，装载期的大块拷贝/清零极慢。
  - 已在 `nx_override` 中加入精确 ABI 的宿主快路径（带范围校验；`[mem]` 首 8 次记录）。语义与标准函数一致，仅为性能修复。
  - 目的：验证“装载慢=吞吐瓶颈”假设——若加速后 `d40` 在合理时长内到 6，则此前 900 s 未完成属于纯吞吐问题；若仍不到，则确认语义停滞。

- **mem 快路径验证：吞吐非主因（2026-11-24 10:35，已验证）**：
  - 宿主 `memset/memcpy` 生效（`[mem]` 日志正常，小对象与大块拷贝都走宿主）；400 s 轮仍 `st=11 d40=3`、MapTex 120、非 flow 委托 0。
  - 结论：**装载停驻不是 memcpy/memset 吞吐导致**；语义停滞假设成立。该性能修复保留（对后续长时间运行有益，且语义等价）。
  - 下一步：exp=19 改投 **item=4**（命令处理器主分支：`0x2c4c210` 中 `item==4` → 调 `0x2c95150` 并置状态），验证该命令是否驱动完成链。

- **装载线程所在例程的性质（2026-11-24 10:55，已验证）**：
  - `[cp]` 采样：`th=30 pc=0x29ec97c x8=0x5 x16=0x5 x17=0xb40fa070`（小缓冲 5 字节的循环）与 `pc=0x29ec6d4 x8=0x9e691b1c x16=0x3c7ec48 x17=0x44db1f0`（x8 为哈希/混合状态，x16 为静态地址）。
  - 即该例程是**小数据块的哈希/混合类计算**（不是大块拷贝死循环）；线程在“计算—等待—计算”之间循环。
  - 结合宿主 memcpy 已加速仍不完成：**停滞是语义性的**（装载任务等不到命令/完成通知）。
  - 当前剩余缺口：装载任务队列（task+0x38）没有任何真实发送方；`0x2c4c210` 的命令语义显示 item=4 会通知管理器 `[0x3d20f28]` 并置完成位——下一步从管理器 `0x2c95150/0x2c94f80` 的调用者中寻找“谁应发 item=4 给装载任务”，或定位 `[0x3d20f28]` 的调度线程为何不发送。
  - 并在跑：`pace=2` 300 s 轮，检查 stage 11 是否已重放出标题背景（截图 `/tmp/nvn-replay.png`，不入库）。

- **修正实验相位：exp=16（强制目标匹配）此前只在 stage 4 验证，未与阶梯/ticker 组合（2026-11-24 11:10）**：
  - 资源流式与模式周期只有在 stage 11 + ticker 时才活跃；因此在 stage 4 强制 matcher 不可能体现效果。
  - 新实验 **exp=20 = 阶梯 + 瓦片门 + 10 Hz ticker + 强制 `0x25d4460` 对目标 `0x3ca38a0` 返回 1**：在 stage 11 观察是否产生**后续装载请求**、`[nstep]`/MapTex 增长、以及 `d40` 是否到 6。
  - 若 exp20 解锁 → 目标身份不匹配就是“请求生产者停止”的直接原因，随后按引擎语义修正目标对象（`0x3ca38a0` vs `0x3ca38b0`）。

## A17 当前结论汇总（2026-11-24 11:30，供后续会话直接接续）

**已验证的停驻状态**：`st=11 d40=3 f200=9 l9c=2`；首批 120 个 `MapTex3_*` 读取后不再有 `[fs] open`；`[t11]` 淡入子状态推进（`f438→5`、`f43c` bit0 置位），但 `d800+0x40` 的完成写入（6）从未发生；非 flow 委托 0 次。

**已排除（实验证据）**：
1. 吞吐/时长：900 s、宿主 memcpy/memset 加速后仍不完成；
2. 帧推进：`pace=2`（stage 11 保持重放）无变化；
3. 唤醒缺失：装载任务队列有等待线程且可被宿主 signal；
4. 目标身份匹配：`exp=16`（stage 4）与 `exp=20`（stage 11 + 阶梯 + ticker）强制 `0x25d4460` 命中 `0x3ca38a0` 均无新请求/完成；
5. 队列注入：向装载任务队列投递 item=1/4 未被消费（消费者线程在 `0x29ec6xx` 做小缓冲哈希/混合，未回到 Receive）。

**当前最可信的缺口（有证据的假设）**：资源流式系统在首批请求后**停止产生新请求**，且装载任务的**完成命令（item=4 语义）无人发送**；两者都指向同一上游：`[0x3d20f28]` 装载管理器（`0x2c95150/0x2c94f80`）的调度方未运行或条件不满足。

**下一步（按优先级）**：
A. 给 `[0x3d20f28]` 管理器对象与其调度线程（`0x2c95150` 调用上下文）加只读探针，确认谁在驱动/谁缺席；
B. 从流式请求生成点（首批 120 个 MapTex 的发起者）回溯其停止条件（应为某个 applet/scene 就绪标志未置位）；
C. 若确认上游是 applet/scene 激活表（`0x3ca38xx/0x3ca49c8/0x3d1fexx`），按 Horizon 语义补齐激活生产者。

- **装载管理器 `[0x3d20f28]` 活跃但装载不完成（2026-11-24 11:45，已验证）**：
  - 管理器对象 `0x119acfa8`（`mg=ld64(0x3d20f28)`）；`[mgr]` 实测：
    - boot：任务命令处理器 `0x2c4c210` 经 `0x2c94f80` 通知 9 次（x1=worker Job，x2=线程句柄）；
    - **stage 11：主线程每帧经 `lr=0x25d2e3c` 调用 `0x2c95150`（59+ 次，x1=0xaa910008）**。
  - 即“通知链”完全活着；`d40` 仍 3 → 缺口在**管理器内部处理/下游完成写入**，而不是没人通知。
  - 下一步：转储管理器对象字段（build85），对照 `0x2c95150` 的实现找出它不触发装载完成的条件（很可能是某个“applet/scene 就绪”或“任务完成”标志）。

- **装载管理器类与对象字段（2026-11-24 12:00，已验证）**：
  - `[mgro] obj=0x119acfa8 vt=0x3c10798`；字段：`+0x08=0x3c10778`、`+0x10=0x119aceb8`、`+0x18=0x119acf30`、`+0x20=0x119ad060`、`+0x28=0x200000002`、`+0x30=0x119acfe0`、`+0x38=0xac4a0860`、`+0x40=0xac4a2b60`、`+0x48=0xc1e8000000000000`、`+0x58=0xbf800000`、`+0x60=0x3d08888900000001`、`+0x78/+0x80=0x119ad430/0x119ad460`、`+0x90=0x1c0000001c`、`+0x98=0x1476a378`、`+0xa0=0x3bb4620`。
  - 类 vtable `0x3c10798`：`0x2c8c630/0x2c8d1a0`（生命周期）、`0x2c94bb0`（构造）、`0x2c94da0/0x2c94d10`（事件类匹配器）等；`0x2c94f80/0x2c95150` 是其对外通知入口。
  - 结论：管理器对象结构完整、每帧被通知；缺口在其内部“何时判定装载完成并回调 `0x1e479e0`”的判断条件（很可能读取 `+0x38/+0x40` 指向的两个容器/队列或某个 applet 标志）。
  - 下一步：转储 `+0x38/+0x40` 指向对象（`0xac4a0860/0xac4a2b60`）在 stage 11 的队列计数，并与首批 120 次 MapTex 读取的完成状态对照，找出“完成判定”缺失的输入。

- **管理器容器的类别（2026-11-24 12:20，已验证）**：
  - 两个容器均为类 vtable `0x3c10ea0` 的对象：`c0=0xac4a0860`、`c1=0xac4a2b60`；字段形如 `{vt, +8=buf, +0x10, +0x18=0xaa9x0c10, +0x20=self+0x80, +0x28=…, +0x30=0x3bb4620, +0x38=0xac4115a8, +0x40=0xac498fa8, +0x48=…, +0x50=0x101}`（`0x101` 为标志位）。
  - 类方法：`+0x00=0x2c9f150`（目标匹配器）、`+0x38=0x2c9f2b0`（update：先调 `0x30853d4(this)`，再在锁内读全局）等。
  - 下一步：读 `0x2c9f2b0` 的完整状态机与 `0x30853d4`，找出容器“请求/完成计数”字段与推进条件，判断是否仍有挂起的装载请求（若有，即定位缺失资源；若无，则完成判定缺的是一个外部标志）。

- **R4 门禁恢复 + NVN 有效代码提交（2026-11-24 12:35，已验证）**：
  - 门禁失败根因：r4 断言 `[nvn] proc nvnDeviceInitialize` 等核心 proc 日志，但核心 proc 走宿主导出 `nx_nvn_bootstrap`，该路径调用 `proc_find` 后不打日志；guest 侧 `DeviceGetProcAddress` 的日志只覆盖后续 `DeviceBuilderSetDefaults` 起的 proc。
  - 修复：`nx_nvn_bootstrap` 与 guest 侧同形，仅对 `g_proc_count` 增长的首解析 proc 打 `[nvn] proc %s`；同时恢复 `DeviceGetInteger pname=0/1` 的一次性日志（此前遗失导致 r4 另一条断言失败）。
  - 顺带纳入本次提交的有效实现（无 TEMP DEBUG）：`nvnCommandBufferReportCounter/ResetCounter`（单调时间戳写入 guest 计数器，`nx_read_counter()*1250/24`）、`nx_nvn_stage_state()`（`[0x3c9f420]`）、`nx_nvn_load_state()`（`[[0x3c9f320]+0x8d0]+0x40`，供 web 侧 `PACE_LOADAWARE` 判读）。
  - 证据：`source tools/env.sh && tools/build-botw-wasm.sh` exit=0（`build/wasm/botw_main.wasm` 622,941,749 B @ 02:31）；`npx playwright test tests/browser/r3.spec.mjs tests/browser/r4.spec.mjs` → `2 passed (3.4s)`，日志 `/tmp/gate-r34c.log`。
  - 下一步（A17 未变）：读 `0x2c9f2b0`/`0x30853d4`，确认容器是否仍有挂起请求。

- **容器类判读修正 + flow 就绪轮询已满足（2026-11-24 13:05，已验证）**：
  - `0x30853d4` 是基类析构（重设 4 个 vptr，随后对 `+0x30..+0x60` 六个槽做引用计数递减并在归零时调 `vt[+0x20]` 释放）；`0x2c9f2b0`（容器 vt `+0x38`）不是 update，而是“从注册中心反注册”：先跑基类析构，再经 TLS 对象 `vt[+0x18]` 注销。此前“+0x38=update”的表述作废。
  - 容器 vt `0x3c10ea0` 的 `+0x58=0x2c9f310` 才是投递入口：把 `[x1+0x18]` 指向的对象按其状态 `[obj+0xb4]∈{3,4,6}`（掩码 0x58）推入 `[0x3d20f28]+0x160` 的按索引环（entry=q+0x68+idx*0x18，cap/buf/head/tail）。**stage 11 实测该两环 h=t=0，整轮无推入**。
  - 管理器对象字段重读（修正此前错位一格的读数）：`+0x98={count=0x1c, cap=0x1c}`、`+0xa0=0x1476a378`（线程表数组）、`+0xa8=0x3bb4620`；`0x2c95150` 的“线程表查找→vt[+0x28] 派发”与这些偏移一致。此前“+0x98 垃圾值”作废。
  - flow state-9 轮询（`0x1e3a428` 起）：注册表 `[0x3cbf658]=0x1131ba40`，`c188=2`，两项 `vt=0x3bcea90`，`f17c=0x17`（bit0=1 → `vt[+0x28]=0x25d3510` 返回就绪）。`[fl9]` 实测 stage 11 主线程每帧对 job `0xaaba41c0` 就绪返回 1，**flow 的等待条件已满足**，不是停点。
  - 该 job 的请求链表非空：`head=[job+0x150]=0xaaba4350`，`stride=[job+0x15c]=8`，节点为 `0xaaba4348`/`0xaaba4800`（vt `0x3bceae8`，基类 Job）与 `0xaaba4d10`（vt `0x3bceb20`）；flow 的就绪分支把节点字段拷入 loader 对象 `0xb3ea2e40`（`+0x20..+0x70`）。

- **场景装载任务被“配置”但从未被步进（2026-11-24 13:20，已验证，当前最具体缺口）**：
  - 任务启动入口 `0x2c4c930(task= x0, desc= x1)` 的调用者全部在场景引擎区（`0x1e03614/0x1e0af34/0x1e0bf54/0x1e0cee0/0x1e1be80`）。`[lst]` 实测 d800 装载任务 `0xb3ee53f0` 在 **st=6 与 st=11 各被配置一次**（`desc` 为栈上临时对象，`f10=0xb3ea4b90`=任务 Job、`f20=0xb3ee53b0`=完成委托对象），随后 `[scene+0x8d0]=task`。
  - 该函数末尾按 `desc[+9]` 分叉：非 0 → 立即在调用线程上调用步进 `0x2c4cda0(task, thread)`；为 0 → 走 `0x2c4cbb4` 把任务按优先级插入 `[task+0x20]` 线程对象的环形队列。场景引擎传入的 `desc[+9]=0`（`strh wzr,[sp+0x98]`），即“入队、稍后由属主线程步进”。
  - `[ldx]` 全程只观察到步进 `0x2c4cda0` 被调用一次：`x0=0x75d81ae0`、`st=0`、`tid=11`、`lr=0x2c4cbac`；**d800 的步进从未发生**（`hit=0`）。而 `0x2c4cda0` 正是 `d40: 2→5→4→6` 状态机所在（`0x2c4cef4 mov w8,#6; str w8,[x19,#0x40]`），所以 `d40=3` 永久停驻。
  - 结论（已验证）：资源/请求侧已就绪，最后缺口是 **d800 任务被插入属主线程队列后无人取出执行**；属主对象为 `[task+0x20]=0xb3ee5200`。
  - 下一步：定位 `[task+0x20]`（`0xb3ee5200`）线程对象的取任务循环与其等待条件（`+0x28` 容量、`+0x78/+0x80` 线程表），确认是“该线程未创建/未等待此队列”还是“入队失败”；若是前者，对照 `0x2c4cbb4` 的入队成功条件（`[x21+0x24]+task` 槽位为空）确认第二次配置是否覆盖了首次入队。
  - 证据日志：`/tmp/list-run.log`（`[regd] list`、`[ldx]`）、`/tmp/lst-run.log`（`[lst]`/`[ldx]`）；构建 `build96`（exit=0）。诊断 URL：`?limit=300000&exp=17&pace=1`。

- **属主队列与场景字段（2026-11-24 13:40，部分已验证/待验证）**：
  - `[regd]` 实测：d800 `st40=0x3`；owner `[d8+0x20]=0xb3ee5200`（vt `0x3c0d198`，`+0x20 count=0`，`+0x24 节点偏移=0x48`，`+0x28 cap=1`，`+0x30 环=0xb3ee5318`），任务节点 `d8+0x48=0xb3ee5438` 的 `[+0]=[+8]=0` → **采样时未入队**。
  - 场景字段：`scene+0x8d8=0xb3ea4b90`(任务 Job)、`+0x8e0=d800`、`+0x8e8=0xb3ee53b0`(完成委托对象)。因此 `0x1e0af34` 传入的 `desc[+0x10]` 非空，`0x2c4c930` 不会在入口提前返回，确实走到 `0x2c4cbb4` 的入队分支。
  - **待验证**：`[regd]` 是“首次 st==11 覆盖调用”时采样，可能早于场景引擎的入队调用；需在入队后（例如 st==11 的第 2 万个调用）再采样 count/节点，区分“未入队”与“入队后被消费但步进未发生”。
  - 下一步：把 `[regd]` 改为延迟采样（st==11 计数命中 1/20000/100000），确认入队结果；随后定位消费 `0xb3ee5200` 环的线程（`+0x78 count=1`、`+0x80 数组=0xb3ee52f0`）。

- **A17 突破：`exp=23` 强制任务状态 3→1 后，装载完成 `d40=6`、stage 11→12（2026-11-24 14:10，已验证）**：
  - 延迟采样（st==11 第 1/20000/100000 次覆盖调用）三次结果一致：属主环 `count=0`、任务节点 `d8+0x48` 为空 → **任务从未入队**。
  - 静态复核 `0x2c4c930` 入口：`desc[+0x10]`（=任务 Job）非空后，读 `[task+0x40]` 状态并用掩码 `0x43` 测试 `1<<status`；**status=3 不在 {0,1,6} 内 → 直接返回**，既不入队也不步进。这就是 d800 停在 `status 3` 的直接原因。
  - 实验 `?exp=23`：在 `0x2c4c930` 入口把 status 3 写为 1（TEMP DEBUG，仅只读探针外的唯一写；见 `runtime/src/overrides.c` exp23 块），并让 stairs/ticker 门同时接受 23。
  - 结果（`/tmp/exp23-run.log`，`limit=300000&exp=23&pace=1`）：`[exp23] force status 3->1 task=0xb3ee53f0 st=6` **只命中一次**；随后 `[wd]` 末态 **`st=12 d40=6`**（此前 900 s 均为 `st=11 d40=3`），`MapTex` 读取 120 次。**d40 3→6 首次实现，stage 越过 11**。
  - 结论（已验证）：场景装载任务被创建为 status 3，而引擎的启动入口只接受 {0,1,6}，因此正常的“入队→步进→完成写 6”永不发生。A17 的根因是 **status 3 的赋值方/初始化路径缺失**，不是资源、线程或匹配问题。
  - 下一步：定位把 `[task+0x40]` 写成 3 的构造/初始化路径（d8 写监视此前未见运行期写入，应在场景创建期），确认它是否为“未完成初始化”的标记（对照正常任务创建后应为 1 的路径），再决定修 HLE/加载器语义还是补齐缺失的初始化调用。
  - 注意：exp=23 是实验路径，默认行为未变；提交前必须按规范清理或在计划中保留删除待办。

- **status 3 的来源已定位：消费者出队即置 3（=running），随后调用任务 `vt[+0x30]`（2026-11-24 14:35，已验证）**：
  - 在 store 钩子中按“4 字节写 3 且 `addr-0x40` 处 vtable==`0x3c0ef00`”过滤，并单独捕获 `base==[scene+0x8d0]`：命中 **`[st3] pc=0x2c4ae78 lr=0x2c4abac base=0xb3ee53f0 d8=0xb3ee53f0 tid=35`**。
  - `0x2c4ae78` 上下文：从队列（`x23`，其 `+0x20` 计数减一）摘下任务 → `str w8(=3),[x24,#0x40]` → 记录到 `[x19+0x100]` → 解锁 → `0x2c4aec4` 取 `x22=[x19+0x100]` 并调用其 `vt[+0x30]`。
  - 结论（已验证）：`status 3` 不是初始化残留，而是**属主线程已把 d800 出队并标记为运行中**（属主线程 tid=35，即线程表里 pc 长期位于 `0x29ec6xx` 随机数循环的线程）。`0x2c4c930` 对 status 3 的提前返回是“已在运行”的正常保护，exp=23 的“突破”其实是把运行中的任务重置为 1 才被再次调度，**不能作为正式修复**。
  - 下一步：d800 的 `vt[+0x30]` 静态解析为 `0x2c4c8a0`（仅做类型查询），说明真正的工作在消费者随后的处理体内；需在 `0x2c4aed0` 起的消费循环加只读探针（任务字段、请求项、循环守卫），确认它是卡在等待某个请求完成，还是 tid=35 的 `0x29ec6xx` 循环本身即为装载工作且不终止。

- **[d8j]：任务 Job 从未被任何 Job 生命周期函数驱动（2026-11-24 14:55，已验证）**：
  - 对 d800 的 Job `0xb3ea4b90` 监视 `0x226dbb0`(TryStart)/`0x226db10`(Execute)/`0x226d1e0`/`0x226e040`/`0x226dfa0`（x0==job）：**整轮 0 次**。
  - 结合 `[d8c]`（对 d800 仅有 st=3 的一次 `vt[+0x30]` 与 st=6/11 两次被拒的启动调用）与队列无人等待：**场景装载任务的 Job 从未被启动/执行**，其完成回调因此永不发生。
  - 下一步（具体）：定位引擎为场景任务创建/绑定 JobThread 的路径（对照请求 Job 的编排器 `0x28344c0` 创建 `0xaaba1118` 的方式），确认为何没有为 `0xb3ea4b90` 创建执行线程，再决定是补齐 HLE/线程语义还是修正加载器调用。

- **[d8w]/[rng]：d800 的完成链停在一次不返回的虚调用里（2026-11-24 15:25，已验证）**：
  - `[d8w]`（4 字节写监视，仅 `addr==[scene+0x8d0]+0x40`）整轮**只有一条**：`pc=0x2c4ae78 lr=0x2c4abac v=3 st=3 tid=35`。消费者在 `0x2c4aed8` 的 `str w27,[task+0x40]` **从未执行** → 说明它调用的 `vt[+0x30]`（`0x2c4c8a0`）没有返回。
  - `[rng]`：`0x29ec620` 以间接 `vt[+0x100]` 方式被反复调用，调用点 `0x29eae30`，`tid=35`、`st=5`，参数固定 `x0=0xb40fa020`、`x1=0xb40fb03c`、`x2=0`、`x3=1`；其外层 `0x29eadb0..0x29eaea4` 是带 2048 位位图的遍历/访问循环。线程表中 tid=35 长期 PC 落在 `0x29ec6xx..0x29ec9xx`。
  - 结论（已验证）：`vt[+0x30]` 的调用在 tid=35 上进入 `0x29eadb0` 的访问循环后**不返回**，因此消费者既写不了 w27、也走不到 `vt[+0x38]` 与 `status 4→6` 的完成链；这正是默认路径 `d40=3` 的直接机制。
  - 下一步：确定 `x0=0xb40fa020` 的对象类（vtable）与 `vt[+0x100]` 访问函数的语义（位图遍历的退出条件、`x2/x3` 含义），判断是“等待另一个线程置位”还是“遍历本身无界”；若依赖外部置位，即定位该生产者（很可能是 fs/HLE 完成回执）。

- **[regd] 阻塞对象解析（2026-11-24 15:45，已验证）**：
  - `0xb40fa020`：`vt=0x3bf7628`，`vt[+0x100]=0x29ec620` —— 即外层 `0x29eadb0` 遍历循环的“访问回调”就是 `0x29ec620`，且以固定参数被反复调用（同一节点反复访问）。
  - d800 委托 `0xb3ee53b0`：`vt=0x3b6ce10`，`vt[0]=0x1e47a10` —— 即 `0x2c4c8a0` 内部调用的是 `0x1e47a10`（场景侧入口），`vt[+0x30]` 因此不返回。
  - 下一步：读 `0x1e47a10`（委托入口）与 `0x29ec620`（访问回调）的语义，确认访问循环的退出条件依赖谁置位（是否为 fs/异步完成回执）；这是实现正式修复前的最后一跳。

- **完成回调链继续下钻（2026-11-24 16:05，已验证）**：
  - `0x1e47a10` 是委托转发器：`x0=[del+8]`、`fn=[del+0x10]`、`flags=[del+0x18]`；`flags==0` 时 `br fn`，否则按 vtable 偏移调用。它尾调用 `0x1e479e0(target)`。
  - `0x1e479e0`：`x0=[target+0x58]=0xb3ea3930`（vt `0x3b6ba90`），再 `vt[+0x10]=0x1e121d0`，然后返回 1。
  - `0x1e121d0` 又是同类委托转发器（`[obj+8]/[+0x10]/[+0x18]` → `br`）。即 d800 的完成回调是一条 **多层委托转发链**，最终目标尚未解析。
  - 下一步：打印 `0xb3ea3930`（及其转发目标的委托字段 `+8/+0x10/+0x18`）求出最终被调用函数，确认它是否就是 `0x29eadb0` 访问循环的入口；确认后用最小只读证据定位缺失的外部置位者。

- **负结果：完成链在本轮从未到达场景步进 `0x1e0bf90`（2026-11-24 16:30，已验证）**：
  - 对 `0x1e0bf90` 及其内部任务启动 `0x2c4c930` 的 `[ds]` 探针整轮 **0 条**。
  - 结合 `[d8c]`（仅 `0x2c4c8a0` 一次、`x1=0xb3ea4bc8`）：st=3 时 d800 的委托可能尚未装填（`[d800+0x10]==0` 时 `0x2c4c8a0` 直接返回），而 `[d8w]` 又显示 `0x2c4aed8` 的状态写从未发生——两者存在矛盾，说明 `[d8c]`/`[d8w]` 的调用/写归属需要重新用“调用前后 x22 值”核对（当前探针只记录入口 `x0`，无法确认 `0x2c4aed8` 的 `x22` 就是 d800）。
  - 下一步：在 `0x2c4c8a0` 入口同时打印 `[d800+0x10]`、`x1`，并用一次性的写监视把 `0x2c4aed8` 附近的目标地址确定下来；纠正归属后再决定修复点。

- **完成链在 st=3 的一次实际跳转（2026-11-24 17:00，已验证）**：
  - `[d8c]`（含字段）：st=3 时 d800 的 `+0x10=0xb3ee53b0`、`+0x18=0`、`status=3`；`0x2c4c8a0` 确实进入委托。
  - `[cc]`：`0x1e479e0 o=0xb3ea3918 f=[o+0x58]=0xb3ea3930 fvt=0x3b6baf0 fvt10=0x1e17110 lr=0x2c4c8c8 st=3 tid=35` —— st=3 时该对象的类与 stage 11 不同（`0x3b6baf0` vs `0x3b6ba90`），完成链经 `0x1e17110` 继续转发（又一个通用委托转发器）。
  - 结论：完成回调是一条**多层、随阶段变化的委托链**，逐跳静态解析成本高。下一步改用**窗口式动态追踪**：在 `0x2c4c8a0` 入口进入后，对该线程的后续派发做有界记录（如 64 条，记录 `pc/lr`），一次性得到完整调用序列，再锁定最终阻塞点。

- **窗口追踪结果：链进入 `0x1e12210` 后在同一函数内反复分派（2026-11-24 17:20，已验证）**：
  - `[tr]` 序列：`arm st=3 tid=35` → `0x1e47a10` → `0x1e479e0` → `0x1e17110` → **`0x1e12210`** → `GetSystemTick(0x3128080→0x4327fd0)` → 之后 `0x1e12274/0x1e1227c/0x1e12284` 以 `lr=0x1e12244` 反复出现（占满 64 条窗口）。
  - 静态核对：`0x1e12274..0x1e12290` 是一个把 `x8` 递增到 `0x36` 的小循环（分块派发导致重复出现，不是互斥锁自旋）；随后调用 `0x3128070`（字符串/内存拷贝）并继续。
  - 结论：阻塞点不是锁等待，而是完成回调进入的 `0x1e12210` 场景处理函数；需要扩大窗口并压缩连续同 `lr` 的分块，才能看到函数返回后到底停在哪里。下一步：把窗口提升到 512 条并对 `(a,lr)` 去重，定位 `0x1e12210` 返回后的最后一条派发。

- **4096 条去重窗口：tid=35 最终进入“加锁/解锁轮询”循环（2026-11-24 17:40，已验证）**：
  - 去重后仍记录 4091 条不同 `(a,lr)`；尾部稳定形如：`0x2a55900`（加锁，`lr=0x2a55e30`）/ `0x2c006e0`（`lr=0x2a55928`）/ `0x3128040`(LockMutex) / `0x3128050`(UnlockMutex) / `0x4326aa0`/`0x4326b80`/`0x4523b00` 等锁/调度辅助函数，反复出现。
  - 含义：`0x1e12210` 之后的执行并没有“卡在纯计算”，而是在**带互斥锁的轮询循环**中反复进出（每轮加锁→检查→解锁）。
  - 下一步：读 `0x2a55900`/`0x2a55e1c`/`0x2a55e30` 所在函数（`0x2a55xxx` 类）与 `0x2c006e0`，确认轮询的退出条件字段，以及该字段的写入者；若写入者依赖 HLE 的异步完成/事件（fs、NVN 或线程唤醒），则这就是可修的最后一口。

- **轮询守卫已解析：`0x2a55900` 用同一状态掩码等待 d800 的 status（2026-11-24 18:00，已验证）**：
  - `0x2a55900(x0=锁对象, x1=task)`：`w8=[task+0x40]`；`cmp w8,#6`；`w9=0x43>>w8`；`tbnz w9,#0` 走“可启动”分支，否则（status=3）进入 `0x2a559a0` 等待分支。
  - 即：完成回调 → 场景处理 `0x1e12210` → `0x2a55900` **等待同一个 task 离开 status 3**；而 status 3 正是消费者出队时写下的“运行中”标记，且任务 Job 从未被驱动（`[d8j]` 为 0）→ **自等待死锁**（完成回调在完成它自己的任务时同步进入场景步进）。
  - 下一步：确认 status 3 应由“任务 Job 实际执行完成”迁出；修复方向是让被出队的任务真正获得执行（JobThread 绑定/启动路径），需先定位该绑定在引擎中的调用点，再决定是否属于我们 HLE 线程语义的缺口。

## A17 交接（2026-11-24 18:30，会话上下文耗尽前的状态）

**已验证链条（按时间）**：d800 `0xb3ee53f0` 在 st=3 被 tid=35 出队并置 `status=3`（`[st3] pc=0x2c4ae78`，全程唯一状态写 `[d8w]`）→ 消费者调 `vt[+0x30]=0x2c4c8a0` → 委托链 `0x1e47a10 → 0x1e479e0 → [0xb3ea3918+0x58]=0xb3ea3930(vt 0x3b6baf0) → 0x1e17110 → 0x1e12210` → 场景步进仅进入一次（`[sc2]`），随后内部长时间带锁循环（`[tr]` 4096+ 条，`0x2a55900` 为队列辅助而非自旋）→ `vt[+0x30]` 不返回，消费者 `0x2c4aed8` 的状态写与 `status 4→6` 永不执行。任务 Job `0xb3ea4b90` 的 TryStart/Execute 全程 0 次（`[d8j]`）。

**修正记录**：①“容器 vt+0x38=update”作废（实为反注册）；②“管理器 +0x98 垃圾值”作废（实为线程表 count=0x1c）；③“完成回调同步进入场景步进导致自等待”需精确为“场景步进进入一次后在内部长循环不返回”；④status 3 是出队路径写入的“运行中”标记，非初始化残留；exp=23 是重调度诊断手段，不是修复。

**下一步（可直接接续）**：在 `0x1e12210` 内部循环（`x0+0x8=0x3a7a300`、`x0+0x10=0xb3ea305c` 为线索）打印遍历对象与退出条件，判定它等待的是 HLE 可提供的完成（fs/事件/GPU）还是引擎状态缺失；确认后实现 `runtime/` 正式修复，跑 `r3+r4` 门禁，提交 `area: 结果` 形式代码提交。所有探针仍为 TEMP DEBUG（`?exp=` 隔离/只读），未入库；默认行为未变。

- **重要修正（2026-11-24 18:50，已验证静态）**：`0x1e12210` 不是普通场景步进，而是**错误/诊断上报路径**：它先把静态串（`0x36244dc`）格式化（`0x3128070` 拷贝），检查 `[obj+0x168]` 标志，调用 `0x2a55dd0`（队列辅助）与 `0x2c81820`，并使用 `0x3d20df8` 对象的 `+0x9c06f0` 字段；与之前 `[reg]` 中出现的 `ErrorViewer_00` 一致。即：**d800 的完成回调实际进入了错误处理/错误界面流程**，并在其中长循环不返回。
- 含义：装载任务的“完成”被引擎判定为失败（或触发断言），根因在其之前某次调用返回了错误码；错误界面流程本身又依赖 applet/UI 资源而不返回。
- 下一步：在 `0x1e12210` 内部记录被格式化的错误码/消息来源（`[obj+0x168]` 附近与 `0x2c81820` 的参数），据此回溯最先返回错误的调用（优先检查 fs/open、NVN、applet 激活），再实现正式修复。

- **修正上一条（2026-11-24 19:00，已验证静态字符串）**：上一条“`0x1e12210` 是错误/ErrorViewer 路径”**作废**。`0x36244dc` 处的静态串是日文「タイトル画面のバックグラウンド処理…」（标题画面后台处理），因此 `0x1e12210` 是**标题画面的后台处理/加载画面逻辑**，不是错误上报。`[sc2]` 的一次性进入 + 内部长时间带锁循环即“进入标题画面后台处理后长时间不返回”，任务因此保持 status=3。
- 下一步修正为：在 `0x1e12210` 内部循环记录其处理的条目与退出条件（标题画面后台任务的进度字段），判断它等待的外部输入（很可能就是同一装载任务的完成回执，形成“完成回调里同步跑标题画面后台处理 → 又等待装载完成”的循环依赖）；据此寻找正确的调用时机（延后到帧更新）或补齐缺失的完成事件。

- **方向校准（2026-11-24 19:20，重要）**：以上 A17 证据全部来自 `?exp=17`（stairs 强制 stage 4→5→6→7→8→11 + 10 Hz ticker + 瓦片门）。即“d40 停 3”发生在**被人为跳过阶段推进**的路径上；自然路径（无 exp）根本到不了 stage 11。因此修复优先级应回到 ROADMAP 的 A17 原始目标：先定位“瓦片后台完成 / applet 场景请求（-99）的生产者”，让 stage 自然推进；在强制推进路径上修补任务 status 语义很可能是伪问题。
- 建议下一步（新会话首选）：在 `0x1e07b90`（stairs 门）与 `0x1df4eb0`（瓦片门）处记录真实输入（谁应写、写什么值），对齐 Horizon applet 语义；只有当自然路径到达 stage 11 后仍出现 `d40=3`，才继续追 `0x1e12210` 的标题画面后台等待。

- **瓦片进度字段实测（2026-11-24 19:45，已验证）**：对 `[0x3cc4a40]+0xd0` 加 4 字节写监视（`[tww]`），整轮仅两条写入，均在 **st=0 tid=1**：
  - `pc=0x1e4239c v=0`（初始化），`pc=0x1e41664 v=0x400`（guest 自己写入）。
  - 即该计数在启动期已是 `0x400`（≥ 门限 `0x200`），**exp=17 的“瓦片门”hack 在正常时点是多余的**；此前的 `[hack] tb gate < 0x200` 只会发生在初始化前后，不能作为自然推进失败的证据。
  - 修正：A17 自然推进的阻塞点应从“瓦片后台计数”移开，回到 `0x1e07b90` 的阶段推进函数本身（exp 的 stairs 分支即在此强制 4→9）。下一步：在不施加 tile hack 的情况下重测一次 stage 走向，确认阻塞是否为 stairs 分支所掩盖的另一个条件。

- **exp=24 实测：瓦片门 hack 确属多余（2026-11-24 20:10，已验证）**：
  - 新增实验 24 = stairs(0x1e07b90 强制推进) + 10 Hz ticker，**不包含** `0x1df4eb0` 瓦片门 hack；`limit=300000&exp=24&pace=1` 结果：stage 走向 `4(24) → 5(30) → 7(8) → 11(92)`，`d40` 全程为 3，`[hack] tb gate` 命中 **0** 次，`[hack2]` 3 次。
  - 结论（已验证）：瓦片门 hack 可从实验集中删除；自然推进的唯一被掩盖条件是 `0x1e07b90` 的阶段推进（stairs 分支），它把 4→9 直接推过去。
  - 下一步：把 exp=24 定为后续基线（去掉瓦片干扰），并在 `0x1e07b90` 入口记录其读取的条件字段（对照无 stairs 时的停留状态），找出缺失的推进输入。

- **负结果：`scene+0x438` 全程无写入者（2026-11-24 20:45，已验证）**：
  - `[s4w]`（4 字节写监视，目标 `[0x3c9f320]+0x438`）在 `?exp=15`（无 stairs）整轮 **0 条**；stage 停在 4（154 采样）。
  - 结合 exp=17/24（stairs 强制后 `s438` 才推进 2→5）可知：**`s438` 是阶段推进的结果，不是原因**。
  - 因此自然推进的决策点在 `0x1e07b90`（阶段机）内部，且它每帧以固定参数 `x1=x2=1` 被调用。下一步应读该函数内针对 stage==4 的分支（读取的条件对象/字段），而不再监视 `s438`。

- **阶段机结构已定位（2026-11-24 21:05，已验证）**：`0x1e07b90` 是阶段调度器，入口 `[0x3c9f420]` 经跳转表 `0x36112c4` 分派（0..12）；各 case 目标已解出（case 4 → `0x1e07e0c`，case 5 → `0x1e0877c`，case 9 → `0x1e07ec4`，case 11 → `0x1e07f2c`）。
  - stage 4 分支：比较 `[scene+0x540]`（场景名字符串缓冲）与静态串 `0x36a9f36`；不匹配则落到 `0x1e099f8`/`0x1e08c84`/`0x1e099f4` 的后续处理。
  - 下一步：读 `0x1e099f8` 与 `0x1e08c84`（stage 4 的实际推进体），确定它们等待的条件字段/服务；这是自然推进缺失输入的最直接落点。

- **stage 4 推进体（2026-11-24 21:20，已验证静态）**：`0x1e099f8 → 0x1e09a24` 使用全局计时/状态：`s0 = [0x3c9f428] * [0x360e90]`，更新 `[0x3c9fd78]+0x24`（取较大值），随后读 `[0x3c9f42c]`（与 1 比较）与 `[0x3c9f42d]`。即 stage 4 的推进依赖这几个全局计时/状态字节，而非资源请求本身。
  - 下一步：确认 `[0x3c9f42c]/[0x3c9f42d]` 在当前运行的取值与写入者（可在 `[wd]` 采样里直接读）；若恒为 0，则补齐“场景请求/淡入启动”的生产者即是自然推进的修复点。

- **stage 4 缺失标志已定位到具体写点（2026-11-24 21:40，已验证）**：
  - `[g42]` 实测（exp=15）：stage 4 时 `[0x3c9f428]=0x3e4ccccd`（0.2f）、`[0x3c9f42c]=1`、**`[0x3c9f42d]=0`**。
  - 静态：`0x3c9f42c=1` 由 `0x1e0be8c` 写入（同时清 `0x3c9f42d`）；**`0x3c9f42d=1` 的唯一写点是 `0x1e16c60..0x1e16c68`**，并同时把 `[0x3c9f428]` 置为 `1.0f`。
  - `0x1e16c5x` 上下文：从 `[x20+0x38]` 的链表（计数 `[x20+0x30]`）中移除一个等于 `sp+0x78` 的条目；移除/未找到后都会落到 `0x1e16c60` 置位。即这是**“任务/列表项处理完成”的回调**，当前从未执行。
  - 下一步：定位该函数起点与调用者（应为加载/场景请求完成回调），确认它为何没有被调用（缺失的完成事件），据此补齐生产者；这是自然路径 stage 4→5 的直接门。

- **闭合证据：置位 0x3c9f42d 的代码就在 0x1e12210 内部（2026-11-24 22:00，已验证）**：
  - 用 `nso.func_starts`（eh_frame）取真实函数边界：`0x1e16c60` 所属函数起点为 **`0x1e12210`**（下一个函数 0x1e170b0）。即“置就绪标志”与“标题画面后台处理”是同一个函数。
  - 由此得到自洽的死锁模型：消费者在 `0x2c4ae78` 将 d800 置为 status 3 后调用 `vt[+0x30]` → 委托 → `0x1e12210`；该函数在内部等待任务离开 status 3（`0x2a55900` 的 {0,1,6} 掩码），而 status 只能由消费者在 `vt[+0x30]` **返回后**（`0x2c4aed8`）改写；同时函数末尾（`0x1e16c60`）才会置 `0x3c9f42d=1` —— 它在同一线程上等待自己后才能置位 → 自等待死锁。
  - 下一步（方向性）：核对 `status 3` 与 `vt[+0x30]` 的调用约定是否符合 Horizon 语义（是否应为非阻塞 kick / 在另一线程执行）；若确认是调用约定问题，修 `2c4c8a0` 类任务分发（runtime 侧或加载器语义），而不是继续补状态。

- **判定：消费路径对其它任务正常返回，d800 为个案（2026-11-24 22:30，已验证）**：
  - `[edw]`（存储钩子按 `pc==0x2c4aed8` 过滤，即消费者在 `vt[+0x30]` 返回后的第二次状态写）：整轮命中 40 条（配额），`v=0x5`、`st=0`、tid=10..13，涉及 `0x75cfd848`/`0x32509c58`/`0x97748e18` 等多个任务。
  - 即：**`vt[+0x30]` 对其它任务会正常返回并写入 status 5**；只有 d800 不返回。差异来自 d800 的 `+0x10` 委托（`0xb3ee53b0`）——其调用链进入 `0x1e12210`（标题画面后台），而同类的其它任务委托为空或较轻。
  - 结论：不是调度器公共路径坏了，而是 **d800 的“完成通知委托”被同步调用且不返回**；下一步应确认该委托在正常语义下是否应被同步调用（对比其它任务 `+0x10` 的委托内容），若不应当，则修任务分发处（`0x2c4c8a0`）的调用约定。

- **同类任务委托对比（2026-11-24 22:50，已验证）**：`[edw]` 扩展后，40 个正常写回任务（`v=5`）的 `+0x10` 委托**都非空**，vtable 分布为 `0x3c0fed8`/`0x3c0fe88`/`0x3bec198`，且均能快速返回；d800 的委托 vtable 是 `0x3b6ce10`（→ `0x1e47a10` → `0x1e479e0` → `0x1e12210` 标题画面后台）。
  - 结论：问题不是“委托为空/未装配”，而是 **d800 的委托内容本身是重负载且会阻塞**；正常任务的委托为轻量回调。
  - 下一步：判定 `0x1e12210` 是否本就应作为“加载画面主循环”在专用线程/主线程运行，而非在任务轮询里同步执行；这需要对照该委托在正常流程中的调用时机（谁把 `0x1e479e0` 装进 d800 的委托结构），再决定修复调用约定还是补齐线程。

- **委托安装点（2026-11-24 23:10，已验证）**：`[dg]`（8 字节写值 == `0x1e479e0`）只命中一次：`pc=0x1df53f8 lr=0x1df53d8 a=0xb3ee53c0 st=0 tid=1`。即在 **st=0 主线程的场景初始化**阶段，`0x1e479e0` 被写入 d800 委托结构的 `+0x10`（fn）。
  - 结论：d800 的重委托是**启动期按设计装配**的，不是异常分支产物。
  - 综合：d800 在 st=3 被出队置 3 后，`vt[+0x30]` 同步执行“标题画面后台 + 完成通知”，而该路径在内部等待装载推进；而装载请求（AIDef_Game.product.byml）至今从未提交（早期结论）。即**等待的是从未发生的装载请求**。
  - 下一步：回到装载请求提交方——在标题画面后台路径中定位应当提交请求的调用点（它与 `0x1e12210` 同函数），确认为何没有提交（参数/条件/缺失的 applet 事件），这才是统一解释所有现象的根因。

- **exp=24 复核 + 新结论：场景装载任务的 Job 不在 Job 注册表里（2026-11-24 23:35，已验证）**：
  - `?limit=300000&exp=24&pace=1`（stairs+ticker，**无瓦片 hack**）：`[dg]` 仍命中一次（`pc=0x1df53f8 st=0`），stage 走向 4→…→11，`d40=3`。说明委托安装与瓦片门无关，瓦片 hack 可永久删除。
  - `[regd]` 早先实测：注册表 `0x1131ba40` 的数组只有两项 —— `0xaaba41c0`（AIDef 请求 Job）与 `0xaaba4d60`；**scene load task 的 Job `0xb3ea4b90` 不在其中**，且 `[d8j]`（TryStart/Execute/poll）整轮 0 次。
  - 因此统一解释闭合：装载任务的 Job 从未注册 → 从未被注册表调度器轮询/执行 → 其完成链表永不排空 → `0x1e12210`（同一函数内置 `0x3c9f42d` 就绪标志）永远等不到 → `d40` 恒 3。
  - 下一步：新增 `[d8a]` 探针（凡 x0 或 x1 等于 `0xb3ea4b90` 的派发全部记录），确认该 Job 在何处被创建后是否尝试注册、以及注册入口（对照注册表结构 `+0x184/+0x188/+0x190`）为何未收录它。

- **`[d8a]` 结果：装载任务的 Job 在 st=4 被 tid=36 反复检索（2026-11-24 23:50，已验证）**：
  - 60 条记录全部为 `st=4 tid=36`，`x0=0xb3ea4b90`（装载任务 Job），`x1` 依次为 `0x3d20cf0`、`0x6a0029c`、`0x3ca3b28`；`lr` 集中在 `0x2c806c0` 与 `0x2c80f94`。
  - 静态：`0x2c806c0..0x2c806e4` 与 `0x2c80f94..0x2c80fbc` 都是**成员判定循环**（前者遍历 `[x27+0x1a8]` 的指针数组与 `x0` 比较；后者用 `[x0+0xd0]` 作为键遍历 `[x20+0x208]`）。
  - 含义：st=4 时某个子系统（tid=36）在**检查该 Job 是否属于三张表**，而不是驱动它；此前“注册表里没有它”的表述需限定为“**st=11 时的 0x1131ba40 注册表**没有它”。
  - 下一步：确定 `x1` 三个对象（`0x3d20cf0`/`0x6a0029c`/`0x3ca3b28`）的身份与 `0x2c806c0`、`0x2c80f94` 所属函数，判断该成员检查的失败是否是“任务未被调度”的直接原因。

- **三个 `x1` 对象的身份（2026-11-25 00:10，已验证）**：
  - `0x3d20cf0`：静态对象，vtable `0x3c0fc30`（方法 `0x2c712d0/0x2c71360/0x2c71440/0x2c714a0`），字段 `+8=1`。与正常任务的委托类 `0x3c0fe88`/`0x3c0fed8` 同属 `0x2c7xxxx` 任务/通知族 → 任务通知类对象。
  - `0x6a0029c`：堆对象，vtable `0x3b7d5f8`（方法 `0x1f8d370…`，槽 `+0x38=0x2265ab0` 即 Job 基类方法）→ **Job 子类实例**（场景侧类）。
  - `0x3ca3b28`：**不是对象**，是字符串/路径缓冲（实测含 `Sound/`、`Model/Tex`、`bars` 等 ASCII 片段）→ 说明 `x1` 在这些门点上是**伴随寄存器值**，不是“三张表”的标识；上一轮“三张表”的措辞应改为“三处门点上的伴随参数”。
  - 附带发现：st=4 时引擎已在构造资源路径字符串（`Sound/…`、`Model/Tex…`），说明路径构建在该阶段发生，可作为“请求提交点”的新线索。

- **路径串回溯（2026-11-25 00:30，已验证静态 + 探针就位）**：
  - 观测到的缓冲内容（`0x3ca3b28`）8 字节读为 `Sound/Re`、`sourc/M`、`Model/Li`、`elTex` 等 → 是 **`content://…` 资源路径**（如 `content://Sound/Resource/...`）被逐段拼进缓冲。
  - 静态串表：`content://Sound/Resource/Stream/` 在 `0x361c60c`，`Sound/ResourceList/BarslistInfo.byml` 在 `0x3621107`；**两者都没有 adrp/add 直接代码引用**，说明它们通过数据指针/字符串表索引使用，只能动态追踪。
  - 已加 `[pbw]` 探针（8/4 字节写监视，范围 `0x3ca3b28..+0x60`，cap 48，记录 `pc/lr/a/sz/v/st/tid`），构建中。目的：直接抓到**拼接这些路径的代码地址**，再回溯调用者是否本应发起 I/O（也就是缺失的“请求提交点”）。

- **`[pbw]` 结果：`0x3ca3b28` 是共用暂存区，不是稳定锚点（2026-11-25 00:45，已验证）**：
  - st=0/tid=1：`0x10195ec..0x1019640` 写入一组固定浮点（`0x3f000000`/`0x3f800000`）与 `0x8004ef`（另一个地址的低位）——初始化。
  - st=0/tid=12：`pc=0x2c833e8 lr=0x2c833d0` 写入 **vtable `0x3b7d5f8`**（与此前 `[d8a]` 中堆对象 `0x6a0029c` 同类，即场景侧 Job 子类）到 `0x3ca3b28` → 该地址被用来构造**栈/暂存临时对象**。
  - st=4 时同一地址又被用作 `content://` 路径缓冲（`[d8a]` 读到的 ASCII）→ 说明 `0x3ca3b28` 位于**共用暂存区**，同一块内存被不同用途复用。
  - 结论：该地址不能作为“资源请求点”的稳定锚点；`[pbw]` 只覆盖到 st=0 的两次使用，st=4 的路径拼接发生在别的缓冲（`x1` 指向的其实是调用者栈上的临时串）。
  - 下一步：改为**在 `[fs]` 侧按名字过滤**——凡调用 `open/getsize` 的路径含 `AIDef`/`Game` 等场景名时记录（已有 `[fs] open`，但 AIDef 从未出现），因此真正的缺口是“根本没有发生 open 调用”；应回到 `0x1e12210` 内部分支，找出它本应调用 `0x2c81820`（含请求投递）却走了另一分支的条件。

- **决定性发现：请求投递分支被 `scene+0x168` 的 bit1 挡住（2026-11-25 01:15，已验证）**：
  - `0x1e12320..0x1e12334`：`ldrb w8,[scene+0x168]`；**`tbz w8,#1 → 0x1e12388`**。只有 bit1 置位才会走到 `0x1e12374: bl 0x2c81820`（请求投递）。
  - `[g42]` 扩展采样实测：st=4 与 st=11 时 `scene=0xb3ea3040`、**`b168=0`（bit1=0）**、`f170=0`、`f190=0x1132b4b8`、`mdf8=0x32509690`（管理器非空）。→ **分支被跳过，`0x2c81820` 从未执行**，这与 `[fs]` 从未出现 AIDef/场景资源 open 完全一致。
  - 静态写者：置位型 `str w8=#-1 → [x+0x168]` 出现在 `0x1e10f04`、`0x1e2d904`、`0x1e2d984`、`0x1e2fa08`；清除型在 `0x1e12340`（本函数自己，`and #0xf8; orr #4` 清 bit1/置 bit2）与 `0x1e1b1e4`（`and #0xff80`）。
  - 已加 `[s168]` 写监视（仅当 `addr-0x168 == scene == 0xb3ea3040`，cap 40），构建中 → 将给出该字节最后一任写者，即“请求就绪”标志的生产者。

- **负结果 + 关键推断：`scene+0x168` 从未被写，说明该场景辅助对象没被构造（2026-11-25 01:35，已验证）**：
  - `[s168]`（仅监视 `0xb3ea3040+0x168` 的 1/2/4 字节写）整轮 **0 条** → 该字节从对象创建起就是 0。
  - 静态：置 `-1` 的写位于函数 `0x1e10550..0x1e11b60` 的**构造段**（`0x1e10ef8 str #-1,[x21+0x168]` 紧邻 `+0x48=0xff`、`+0x38` 初始化与 `add x0,x21,#0x178`），即该类构造时 `+0x168` 应为 `0xffffffff`（bit1=1）。
  - 推断（有证据的假设）：`0x1e12210` 期望的 `x0` 是**由 `0x1e10550` 构造的辅助对象**；实际传入的是 `0xb3ea3040`，它的 `+0x168` 为 0 → 请求投递分支永远被 `tbz bit1` 跳过。即“对象身份/构造路径”不匹配（同 `0x1e10470` 场景切换所需的 helper 未被构造）。
  - 下一步：确认 `0x1e10550` 是否在运行中被调用、以及 `0x1e12210` 的 `x0` 应由谁传入（对照调用点 `0x1e0bf54/0x1e0cee0` 传给 `0x2c4c930` 的 `x0`），据此修正对象创建/传递。

- **四个 `+0x168=-1` 初始化函数全部未被调用（2026-11-25 02:00，已验证）**：
  - `[ctf]` 同时监视 `0x1e10550`、`0x1e2d8a0`、`0x1e2d920`、`0x1e2f9a0`（各自都含 `str w=#-1,[x+0x168]`）：整轮 **0 命中**。
  - 结合 `[s168]`（`0xb3ea3040+0x168` 零写入）：**这一族类的构造路径在我们这次运行中完全没有执行**，而 `0x1e12210` 却以 `x0=0xb3ea3040` 进入并读取 `+0x168` 等字段。
  - 结论（有证据的假设）：进入 `0x1e12210` 的 `x0` **不是该类的合法实例**（或其构造被跳过），因此 `+0x168` bit1 恒 0 → `0x2c81820` 请求投递永不执行。这解释了“请求从未提交”的整条因果。
  - 下一步：断言 `0x1e12210` 的 `x0` 来源——在 `0x2c4c8a0`/委托链入口记录 `x0` 与 `[x0]`（vtable）；若 vtable 不属于该族，则问题在**任务对象与处理器类不匹配**（装配错误），修复点回到委托安装处 `0x1df53f8` 的 `x0` 来源。

- **`0x1e10550` 的性质与可调用性（2026-11-25 02:20，已验证）**：
  - 该函数操作 `[x19+0x2a8]` / `[x19+0x2a0]`（`0x1e105ac/0x1e105b4`），与阶段机 `0x1e07bf0` 读取的 `[x19+0x2a8]` 同族 → 它是**场景对象的初始化/启动方法**，`+0x168=-1` 的写入就发生在其内部子对象构造段（`0x1e10ef8`）。
  - 证据：`[ctf]` 0 次调用；`adrp/add` xref 0；`bl` xref 0；`0x1e10550` 的 8 字节指针在整幅镜像中 0 处 → 它**只能经运行期间接表调用**（不在场景 vtable `0x3b6b550` 的 96 个槽内）。
  - 结论：场景初始化/启动方法从未被调用，导致 `+0x168` 未初始化为 `0xffffffff`，请求投递门（bit1）恒关。这就是 A17 缺失的那一步。
  - 下一步（接续点）：在 `0x1e07b90` 的 stage 4 分支（`0x1e07e0c`）之后跟踪该场景对象的初始化调用点；或在运行期扫描“值等于 `0x1e10550` 的函数指针表”以找出装配该指针的位置（可在内存写监视中匹配该立即数）。

## A17 判别已出：属主线程存在且可运行，卡在自己的循环里（2026-11-25 02:40，已验证）

`[gt]` 线程转储（exp=24，stage 11）直接回答“属主线程是否存在/在等什么”：

```
[gt] thread 30 tid=36 started=1 finished=0 pc=0x29eaea4 lr=0x29eae34 sp=0x69fa3d0
     x0=0x7f entry=0x432e240 arg=0xb3ee5020 wait=0 cond=0x3263a630 mutex=0 tag=0x2
```

- `arg=0xb3ee5020` 位于场景装载对象区（d800=0xb3ee53f0、任务 Job=0xb3ea4b90 的属主环=0xb3ee5200），即**该线程就是装载任务的属主/消费线程**。
- `started=1 finished=0 **wait=0**` → **它没有阻塞在任何互斥量/条件变量/SVC 上**，一直在跑。
- 多次采样 PC 固定在 `0x29eae34`（外层循环）与 `0x29ec6bc/0x29ec96c`（被 `vt[+0x100]` 调用的 `0x29ec620`）之间，跨整轮 5 分钟不变。

**三条判据的结论**：既不是“线程从未创建”，也不是“等待条件写错”；而是**属主线程在自己的处理循环里持续运行且不退出**，因此永远走不到“取队列→步进 d800”的那一步。下一步问题变成：“`0x29eae34` 所在循环的退出条件是什么、由谁满足”。

## 方向调整（采纳的三条建议，2026-11-25）

1. **先拿可见胜利**：验收拆成两个 checkpoint —— C3「标题画面可见」（截图留证）与 D「大高原可玩」。当前全程黑屏大幅削弱了进度判断，优先冲 C3。
2. **确定性模式**：文档记录过同一构建多轮 `[ld]` 计数 182/0/2 的方差。新增 `?det=1`（固定轮转 + 固定时间步 + 固定线程唤醒顺序）用于复跑 A17；只有方差消失且卡点稳定，才能把“已排除 X”当作结论。
3. **内核语义对齐作为正式阶段**（新阶段 N）：以参考实现的 `threads.c` 为基准做移植/对拍，覆盖 `0x1A/0x1B/0x1C/0x1D/0x34/0x35/0x08–0x12`；唤醒丢失、TLS 耗尽、独占宽度、队列不步进这四类反复出现的 bug 属同一根因。
4. **post-lift 受控补丁合法化**：参考项目自身也固定了帧时序/呈现间隔/输出分辨率三处补丁。把 `[hack2]/[hack3]` 这类改动沉淀为**有判据、有适用范围、有删除条件**的规则条目（写入本计划），而不是散落在 `overrides.c`。

- **`0x29ea970..0x29eb420` = 属主线程的工作/处理循环（2026-11-25 03:00，已验证）**：
  - 函数入口按 `0x28` 字节记录数组取项（`0x29eaa94 madd x8,x10,#0x28,x8`），**循环次数取自记录内 `[x8+4]`**（`0x29eaab8 ldr w24,[x10]`），内层 `cmp w22,w24; b.lo`、外层 `cmp w21,w24`。
  - 每元素经 `vt[+0x100]`（`0x29eae30 blr`）与 `vt[+0x108]`（`0x29eaf10 blr`）回调；内层 `0x29eadd0..0x29eae9c` 是 2048 位位图 + 伪随机选择。
  - 线程转储显示该线程（arg=`0xb3ee5020`，wait=0）整轮 PC 都落在此函数内 → **它从未返回到取队列代码**，因此不会再步进任何排队任务（包括 d800）。
  - 含义：d800 的 `vt[+0x30]` 一次调用进入这个“逐项处理 + 回调”的长循环后不再返回；`status` 只会在返回后写回（`0x2c4aed8`），所以 `status` 永远停在 3。这与“自等待”判断一致，但更精确：**不是等锁，而是该工作函数的循环没有终止条件被满足**。
  - 下一步：确认 `[x8+4]`（记录内计数）在运行中的取值与来源——若该计数来自“待处理资源请求数”而请求从未提交，则计数逻辑与请求提交点同源；若计数恒定非零，则说明这一项列表在初始化时就未被清空。

- **循环计数来源已定位：静态表 `0x3bf6fc0`（2026-11-25 03:20，已验证）**：
  - `0x29ea9c0 blr vt[+0xe8]` 取得索引 → `0x29ea9d8 adrp 0x3bf6000 +0xfc0`，按 **0x28** 步长取记录，`[rec+4]` 即外层/内层循环上界。
  - 静态表前 4 项：`{id=0x1234567/0x11234567/…, +4=0x1900|0x400, +8=0x8|0xc, +0x18=0x101|0x100, +0x1c=5, +0x20=0.5f}`。
  - 即计数为 **0x400(1024)** 或 **0x1900(6400)** 的固定规模，不是“待处理请求数”——该函数是一个**固定规模、逐项回调的常驻处理循环**（1024 项/轮、0.5f 系数、12 通路），形态与音频/效果渲染类工作一致（此前 `[dbg]` 出现过 `audren:renderer`）。
  - 修正：上一节“计数可能来自请求数”的猜测**作废**；该循环按设计就是长期运行的，问题在于**它被同步调用的位置错了**（在任务的 `vt[+0x30]` 里同步执行常驻循环）。
  - 下一步：确认 `0x29ea970` 是否本就是“独立线程入口”（对照线程 arg `0xb3ee5020`），若是，则正确修复是**不要在主/消费线程上同步调用它**，而应确保它只在其自身线程运行。

- **`0x29ea970` 是注册的 worker 入口（2026-11-25 03:40，已验证）**：
  - 全镜像中有 **11 处**数据引用指向 `0x29ea970`，地址等距 `0x138`（`0x3bf72b8, 0x3bf73f0, 0x3bf7528, …`）→ 这是一张**线程/工作器描述符表**（11 个槽），每个槽都登记同一个 worker 入口。
  - 因此运行在 `0x29ea970` 里的线程是**按设计启动的常驻 worker**，它的忙碌本身正常；上一节“常驻处理器被同步调用位置错了”的措辞需修正为：**该 worker 把 d800 当作工作项处理，但处理项永不完成，导致 worker 无法回到队列循环**。
  - 下一步（收窄后）：确认 worker 在处理 d800 这一项时的退出条件（`vt[+0x100]/vt[+0x108]` 回调的返回值、位图清位），以及该“项完成”是否依赖另一个未运行的线程/未发生的 I/O。

- **worker 的真实职责：程序化几何/背景网格生成（2026-11-25 03:55，已验证静态）**：
  - worker 对象 vtable `0x3bf7628` 的关键槽：`+0xe8=0x29ec4d0`（取索引）、`+0x100=0x29ec620`（RNG+sin/cos 顶点计算）、**`+0x108=0x29ec9e0`（三角带索引生成：`strh w3/w13/w12` 连续写 i, i+1, i+2，步长 6 字节）**、`+0x110=0x29f0100`。
  - 结合静态表 `0x3bf6fc0`（0x400=1024 顶点、12 通路、0.5f）与 2048 位位图选择：该 worker 是**程序化背景网格生成器**（标题画面动态背景/条带），按设计常驻运行并持续产出几何。
  - 结论（已验证到函数级）：d800 的完成回调链最终落到这个**常驻动画/几何生成循环**上，并在任务的消费线程里同步执行 → 该线程无法返回、`status` 写不回、`d40` 恒 3。
  - 修复方向（下一步）：把该背景生成放回它自己的 worker 线程（它本来就有 11 个描述符槽），而**不在任务完成回调里同步调用**；实现前需确认 `0x1df53f8` 安装的委托函数是否选错了目标（应为“标记完成”，而非“跑一帧背景”）。

- **委托装配点细节 + 一处必须复核的归属（2026-11-25 04:10，已验证静态）**：
  - `0x1df53dc..0x1df53f8`：分配 0x20 字节委托对象，写 `vt=0x3b6ce10`（+0）、`x19`（场景对象，+8）、**`fn=0x1e479e0`（+0x10）**、`0`（+0x18），随后 `str x0,[scene+0x8e8]`。与实测 `sc8e8=0xb3ee53b0` 一致。
  - `0x1e479e0` 再取 `[target+0x58]=0xb3ea3930` 的 `vt[+0x10]=0x1e17110` → `0x1e12210`（标题画面后台）。
  - **必须复核**：`0x29ea970` 是 11 槽描述符表登记的常驻 worker（几何生成），而 `[tr]` 追踪是按“线程 id”收窄的；此前把“消费线程卡在几何循环”作为结论，可能把**独立的常驻 worker 线程**误当成 d800 的消费线程。下次追踪必须在 `0x2c4c8a0` 入口记录 `tid`，并只追踪该 `tid`，确认委托链是否真的进入几何循环。
  - 待复核结论标记：**“完成回调→几何循环”暂列“有证据的假设（待验证）”**，不作为已证事实。

- **按 tid 复核结果：消费线程就是该 worker（2026-11-25 04:25，已验证，此前的“待验证”结案）**：
  - 同一轮 `limit=240000&exp=24&pace=1`：`[tr] arm st=3 tid=36` —— 以 `x0=d800` 调用 `0x2c4c8a0` 的线程是 **tid=36**。
  - 同一日志的线程转储：`thread 30 tid=36 … arg=0xb3ee5020 … pc=0x29ec994 / 0x44e42xx` —— **同一个 tid=36 就是 `arg=0xb3ee5020` 的常驻 worker（几何生成循环）**。
  - 结论（已验证）：**消费 d800 的线程 = 常驻几何 worker（tid=36）**。此前“(a) 委托链 inline 进入几何循环 / (b) 线程本身就是 worker”两说，现由 tid 唯一性直接判定为 **(b)**：该 worker 就是任务消费线程。
  - 由此得到的机制：worker 在 st=3 摘下 d800 并用 `status=3` 标记 → 调 `vt[+0x30]`（`0x2c4c8a0`）→ 该调用未返回（`[d8w]` 整轮仅一条状态写），线程随后一直在自己的几何循环 `0x29ec6xx` 内运行 → 永远走不到 `0x2c4aed8` 的状态回写（5/6）。
  - 下一步：判定 `vt[+0x30]`（`0x2c4c8a0`）内部是“同步执行完成回调”还是“投递到自身循环”；若是前者，即为**完成回调在错误线程/错误时机同步执行**的语义缺口。

- **`0x2c4c8a0`（d800 的 `vt[+0x30]`）语义确认：同步调用完成委托（2026-11-25 04:40，已验证静态）**：
  - 函数体只有 5 条有效指令：`x0=[task+0x10]`（委托对象，非空才继续）→ `x1=[task+0x18]` → `x8=[[x0]+0]`（委托 vtable 槽 0）→ `blr x8` → **`strb (w0&1) → [task+0xa]`** → `ret`。
  - 即：**任务工作 = 同步执行完成委托，并把返回位写入 `task+0xa`**。委托 vtable `0x3b6ce10` 的槽 0 = `0x1e47a10` → `0x1e479e0` → `0x1e17110` → `0x1e12210`（标题画面后台）。
  - 结合 `[d8w]`（d800+0x40 整轮唯一一次写）：该同步调用**从未返回**，所以 `0x2c4aed8` 的状态回写（5/6）永不发生 → `d40` 恒 3。
  - 下一步：`0x1e12210` 内部对 `0x2a55dd0 → 0x2a55900` 的调用会以任务状态为键判定（`[task+0x40]` 掩码 `0x43`）；需确认传入的就是 d800（status 3）——若是，则确认“完成回调里又按状态拒绝同一任务”的循环，这是最后一个待证实环节。

- **否证：`0x2a55900` 从不以 d800 为参数（2026-11-25 05:05，已验证）**：
  - `[t40]`（在 `0x2a55900` 入口按任务身份过滤）整轮**没有任何 `D8` 命中**；命中项全部来自 st=4、tid=36、`lr=0x2a55e30`，参数是 `0x9774axxx` 一族对象，**status 恒为 6（已完成）**，彼此地址等距。
  - 因此“完成回调内部又按状态拒绝同一任务（自等待）”这一说法**作废**：处理器检查/移除的是**已完成的任务项列表**，与 d800 无关。
  - 新线索：`0x1e12210` 在 tid=36 上循环处理 status=6 的项；若该链表的终止条件被破坏（环或未置尾），就会永不返回。下一步：检查该链表头/尾与终止哨兵（`0x2a55900` 的 `[x21+0x1a8]`/`[x20+0x208]` 两处数组）在运行时的长度与一致性。

- **场景对象字段采样（2026-11-25 05:25，已验证）**：
  - `[g42]` 扩展后（st=4 与 st=11 相同）：`scene+0x168=0`(bit1=0)、`+0x170=0`、`+0x190=0x1132b4b8`、`+0x198=0xb3ea3260`、**`+0x1a0=0x3b6b838`、`+0x1a8=0x3b6b7a8`（均为镜像内静态对象，非链表）**。
  - 含义：`+0x1a0/+0x1a8` 是静态 **tag/标识对象**，与各处 matcher 比较的静态地址（`0x3ca38xx` 等）同一机制；场景对象已持有它们，说明场景身份装配本身是完成的。
  - 结论：`0x1e12210` 内部遍历的“已完成项列表”不在场景对象这几个字段上，而在 `0x2a55dd0` 传入的容器（`x0=scene+0x178` → `[+0x20]`，即 `[scene+0x198]`=0xb3ea3260）里；下一步应转储 `0xb3ea3260` 的 `+0x1a8/+0x208` 两处数组的 count 与首尾指针，判断是否成环。

- **容器 `0xb3ea3260` 采样（2026-11-25 05:50，已验证，含一处否定）**：
  - `[g42]` 扩展后（st=4 与 st=11 相同）：`cont+0x200=1`（计数）、`cont+0x208` 读出 `0x3c9f31800000000`（上下 32 位混合，**不是干净的指针**）、`[cont+0x1a8]` 指向的向量 `count=0`。
  - 结论（已验证）：`0xb3ea3260` 不是 `0x1e12210` 遍历的那张链表的拥有者（否则 `+0x208` 应是指针），上一节“列表在 0xb3ea3260”的判断**作废**。
  - 下一步：改为直接在被遍历处取样——在 `0x2a55900` 入口记录 `x0`（锁对象）、`x1`（项）与 `[x0+0x20]/[x0+0x24]`（容器与偏移），从而确定真正的容器地址与其数组头/尾。

- **被遍历链表的真实拥有者与规模（2026-11-25 06:10，已验证）**：
  - `[t40]` 扩展后：owner=`0x75cfb200`，`+0x24=72`、`+0x28=9`（计数）、`+0x30=0x75cfb318`（数组基址），项地址 `0x9774aad8`、`0x9774ac18`…（步长 `0x140`），**项状态恒为 6**；调用点 `lr=0x2a55e30`、`st=4`、`tid=36`。
  - 关键观察：**整轮共记录到 15 个不同的项地址，而 owner 的计数只有 9** → 列表在被遍历的同时**持续装入新项**（生产者/消费者队列），因此这一循环按设计就是长期的，不是“卡在一张固定的表上”。
  - 结论（已验证）：`0x1e12210` 内部是**持续处理新到项的常驻处理循环**；它不返回并非因为“链表成环/计数未复位”，而是设计上就该长期运行。
  - 由此回到出发点并收窄：既然 `vt[+0x30]`（`0x2c4c8a0`）是**同步**执行这个常驻处理，那么“任务完成回调被设计成常驻处理”这一点本身就是矛盾点——**修复方向应是让该处理不再由任务工作函数同步驱动**（改由 worker 自身循环调用），而不是继续在队列内部找卡点。

- **`0x1e10550` 无任何形式的静态引用（2026-11-25 06:30，已验证）**：
  - 扫描范围：`main.img`（64 位指针、32 位 VA、32 位镜像偏移三种形式）、`sdk.img`、`subsdk0.img`、`runtime-tables.bin` —— **全部 0 命中**；`bl`/`b` 直接调用也为 0。
  - 结论（已验证）：该函数在当前可执行镜像里**没有任何登记点**，只能由运行期计算出的地址调用（或本就是未被链接的死代码）。因此“补一个构造调用”不是可行修法——我们无法在不猜测语义的前提下凭空决定谁该调用它。
  - 结合前几轮：`scene+0x168` bit1 长期为 0，且 `0x2c81820` 请求投递分支从未执行；即便补上该位，其后续语义仍需验证，因此**不建议**用“强行置位/强行调用”推进 stage —— 这正是规范禁止的绕过式修补。
  - 建议转向（低成本、可交付）：优先做 **C3「标题画面可见」** —— 目前 all-black 使一切判断都缺乏反馈；先把已有 NVN 重放/着色器路径在 title 场景下驱动出画面并截图留证，再回头处理 A17 的语义缺口。

## C3 checkpoint 首次实测（2026-11-25 06:50）

`NX_Q='limit=200000&exp=24&pace=0'` 跑 `zz_shot.spec.mjs`（重放开启、四段截图）：

```
shot a: presents 8972 — draws 0     — audren 0     — waits 0
shot b: presents 8972 — draws 0     — audren 0     — waits 0
shot c: presents 8972 — draws 46    — audren 35635 — waits 35634
shot d: presents 14852 — draws 3300 — audren 192977 — waits 192975
```

- **重放侧确实在工作**：末段 3300 draws、14852 presents，音频线程 19 万次渲染调用；说明 NVN 采集→重放管线是活的。
- **画面仍是纯黑**（`/tmp/nxweb-canvas-{a,b,c,d}.png`）；另有一张早前产物 `/tmp/nvn-replay.png` 显示**极暗的网格**，说明重放能清屏并画出基础网格，但没有任何标题内容。
- 结论（已验证）：C3 的“标题可见”**不是渲染管线问题**，而是**标题场景的资源/绘制尚未产生**——这与 A17（stage 11 的装载完成链未走通）是同一个缺口。即 C3 与 A17 不是两条独立路线，先修 A17 才有内容可渲染。
- 因此后续仍以 A17 为主战场；渲染侧只需保证 `draws/presents` 持续增长（现已满足），等场景装载完成后即可自动出画面。

- **exp=25 结果：bit1 不是唯一门，`scene+0x170` 才是真正的请求队列（2026-11-25 07:10，已验证）**：
  - 实验：`?exp=25` 在 st=11 把 `scene+0x168` 的 bit1 置位（日志 `[exp25] scene=0xb3ea3040 b168 0 -> 0x2`，仅一次）。
  - 结果：stage 仍到 11，**`d40` 全程 3**，`[fs]` 中 **`AIDef` 仍 0 次**。
  - 静态复核门链（`0x1e12344..0x1e12388`）：
    1. `[scene+0x190]!=0` → 调用 `0x2a55dd0(scene+0x178)`（实测 `+0x190=0x1132b4b8` 非空，走此支）；
    2. `[scene+0x170]!=0` → 否则跳 `0x1e12380`：`str w8=0xe → [scene+0x16c]`，**跳过 `0x2c81820` 请求投递**。
  - 实测 `scene+0x170 = 0`（前文 `[g42]` 采样一致）→ **真正的缺口是 `scene+0x170` 这个请求队列为空**：没有任何代码把请求压进去。
  - 结论（已验证）：A17 的请求投递缺的是**上游的“入队”动作**（写 `scene+0x170` 链表），不是状态位。下一步：在这个队列上做写监视（`scene+0x170` 及其链表节点），确认是否有任何写入尝试；若无，追查本应入队的那条调用（很可能是 applet 场景请求 -99 的生产者）。

- **`scene+0x160..0x178` 全程零写入（2026-11-26，已验证，A17 关键否证）**：
  - `[q170]`（仅当场景指针 == `0xb3ea3040` 时监视 `+0x160..+0x178` 的写）整轮 **0 条**。
  - 即请求队列字段 `+0x170`、`+0x168`、`+0x160` **从未被任何代码写过**：不是“入队被丢弃”，而是**这段结构从未被初始化/使用**。
  - 与“`+0x168=-1` 的初始化函数 `0x1e10550` 全镜像无任何引用、且从未执行”合起来，得到唯一自洽解释：**`0xb3ea3040` 并不是承载该协议的那个对象**——完成处理器被传入了一个“类不匹配”的对象，它的这些字段天然是 0。
  - 因此 A17 的最后缺口不是队列逻辑，而是**委托装配时传入的对象身份错误**：`0x1df53ec stp x8,x19` 把 `x19`（当前 app/场景对象）当作委托目标，而处理器期望的是“加载画面辅助对象”。
  - 下一步（一次即可判定）：在 `0x1df53f8` 记录 `x19` 的 vtable 与 `[x19]` 前 8 个字段，与 `0x1e12210` 访问的偏移（`+0x168/+0x170/+0x190/+0x2a8`）做匹配；若 vtable 不是该协议的类，则修复点是**装配处选择正确对象**（或补齐该对象的创建），而不是改队列。

- **辅助类方法的唯一登记处：`0x35951c8` 起的绑定表（2026-11-26，已验证）**：
  - 全镜像扫描“指针落在 `0x1e10550..0x1e11b60`（辅助类方法区）”只有 **1 处**：`0x35951e0 → 0x1e11a10`。
  - 该地址位于一张三元组表：`{func, 0x2c498xx, 0x403}`（相邻项 `0x1e11f80/0x1e12484/0x1e12540/0x1e12684` 与 `0x2c49810/818/820/828`）。形态为**函数绑定/注册表**（func + 键 + 标志 0x403），不是 vtable。
  - 结合前几轮：辅助类（提供 `+0x168` 初始化与请求队列协议）**从未被实例化**，其方法只在这张绑定表里出现；而场景 vtable `0x3b6b550` 的方法全是 `0x1e12xxx`，属于另一个类。
  - 结论（已验证到结构层）：委托链把**场景/app 对象**（vtable `0x3b6b550`）传给了本应接收**辅助类实例**的处理器 `0x1e12210`，而辅助类实例在本轮从未被创建 → 所有字段为 0 → 请求永不投递。A17 的真实缺口是“**辅助对象缺失（未实例化/未绑定）**”。
  - 下一步：读 `0x35951c8` 表的使用者（谁遍历它、按什么键取函数），从而找到该类的工厂/注册入口；补齐实例化即可让 `0x1e12210` 拿到正确对象。

- **更正：`0x35951c8` 不是“绑定表”，而是异常/元数据表（2026-11-26，已验证）**：
  - 三元组为 `{code, code, 0x403}`（例：`{0x1e11a10, 0x2c49818, 0x403}`，`0x2c49818` 亦为代码地址）→ 形态与 **C++ 异常/展开元数据**一致，不是类注册表；上一节“函数绑定表”的说法**作废**。
  - 同时：指向该表项的指针在镜像中也 **0 处**，进一步说明它不是被代码遍历的注册表。
  - 推论（有证据的假设，取代“类未实例化”的强断言）：`0x1e10550` 无任何引用可能只是**该构造函数未被使用**（或被内联展开），并不等于“辅助对象从未被创建”。真正可确认的事实仍是：传给 `0x1e12210` 的对象（`0xb3ea3040`，vtable `0x3b6b550`）其 `+0x160..+0x178` **全程零写入且为 0**。
  - 下一步（更可靠的方向）：不要继续找“类的登记表”，改为**在运行期枚举堆对象**，搜索是否存在任何对象的 vtable 满足“其方法会写 `+0x168`”的特征；若找不到，则可判定该协议对象在本构建中确实不存在，届时再决定是补创建还是改调用约定。

- **类图在镜像里“无静态引用”是普遍现象（2026-11-26，已验证，方法学结论）**：
  - 实测：场景对象 vtable `0x3b6b550`、其副 vtable `0x3b6b5b0`、场景 tag `0x3b6b7a8`，在 `main/sdk/subsdk0` 三个镜像中**均 0 处指针引用**；`0x1e10550` 亦然。
  - 但这些地址在运行期确实被对象使用（`[th]`/`[g42]` 实测到 vtable 值），说明类/表地址是**运行期计算**（基址+32 位偏移或跨模块解析），静态指针扫描对这类结构无效。
  - 因此“枚举堆对象找 +0x168 协议类”的静态路线不可行；正确做法是**运行期扫描**：遍历堆区间，检查「首字段落在 `0x3b00000..0x3d66000`」且「`+0x168` 的 bit1 置位」的对象，找到即证明该协议实例存在并给出其地址。
  - 实现建议：在诊断 spec 中于 st=11 调用一个新导出 `nx_scan_proto_objs()`（只在 `?exp=` 下启用），一次扫描并打印前 8 个命中；成本一次构建。

- **运行期协议对象扫描结果：同类实例存在 6 个，但无一初始化（2026-11-26，已验证，A17 决定性结论）**：
  - 新增 `[scan]`（`?exp=26`，st=11 一次性）：遍历 `0x3200000..min(nx_mem_size,0xc000000)`，以「vtable 在镜像内 且 `vtable+0x550 == 0x1e121d0`（场景/app 类签名）」筛选实例，再检查 `+0x168` 的 bit1。
  - 结果：**`cand=6`（6 个该类实例），`hits=0`（没有任何一个 `+0x168` bit1 置位）**。
  - 对照先前：无签名过滤的粗扫给出 `cand=16076 / hits=957`，几乎全是镜像内静态数据的假阳性 —— 说明必须用 vtable 签名过滤，这一方法已写入计划。
  - 结论（已验证）：该类**实例确实存在**（6 个，含 `0xb3ea3040`），但**没有任何一个执行过会写 `+0x168` 的初始化**。因此 A17 的缺口是“**协议初始化从未对该类任何实例执行**”，而不是“对象不存在/对象传错”。
  - 下一步：把 6 个实例地址打印出来（含 vtable 与 `+0x168/+0x170` 原始值），确认 `0xb3ea3040` 在列；随后只剩一个问题——**谁应当对它调用初始化**（静态无引用，需在运行期按“写 +0x168”的首个缺失调用点反查）。

- **6 个“实例”实为 .bss 静态块，且 `0xb3ea3040` 不在列（2026-11-26，已验证，纠正类身份假设）**：
  - 打印结果：6 个候选全部位于 `0x3c9efc8..0x3c9f1a8`（镜像 .bss 全局区，紧邻 `0x3c9f420` 阶段计数器），vtable 均为 `0x3b6b550`，但字段值呈乱码（`b168=0xd8/0xf8/0xbc`、`f2a8=0x8690e7a6…`）→ **它们是静态数据块中恰好含该 vtable 字样的假阳性**，不是运行期对象。
  - 关键：**`0xb3ea3040` 未被命中**。而扫描已覆盖其地址区间（`0x3200000..0xc000000`）且按 8 字节对齐逐字检查 → 说明 **`0xb3ea3040` 的首字段不是 `0x3b6b550`**，此前“场景对象 vtable = 0x3b6b550”的假设**作废**（该读数来自另一对象 `dl` 行）。
  - 结论（已验证）：我们一直在用错误的类归属解释 `0xb3ea3040`；`+0x168` 等字段对它本是“无意义偏移”。
  - 下一步（最小成本）：直接打印 `[0xb3ea3040]`（首字段）与其相邻 8 个字，确定它真正的类；再用该类 vtable 的签名重做实例枚举。

- **对象身份定案：`0xb3ea3040` 的 vtable 是 `0x3b6b5b0`（2026-11-26，已验证）**：
  - `[sobj]` 实测：`vt=0x3b6b5b0`，字段 `+8=0x3a7a300`、`+0x10=0xb3ea305c`、`+0x18=0x100`，其余 0。
  - 该类 vtable 前 8 槽为 `0x1def7e0/0x1def7f0/0x1def8f0/0x1def9f0/0x1defb90/0x1defe80/0x1df0000/0x1df0080`，并在 `+0x4e0..+0x540` 含 `0x1e12160/0x1e12170/0x1e121d0/0x1e121f0/0x1e12030/0x1e12090` —— **与处理器 `0x1e12210` 同族**。
  - 因此：**对象类是对的**（此前“对象传错/类不匹配”的判断作废，`0x3b6b550` 是另一个对象的 vtable）。
  - 仍成立的事实：`+0x160..+0x178` 零写入、`+0x168` bit1=0、`+0x170` 请求队列为空；而负责置这些位的 `0x1e10550` 不在本类 vtable 内（属相邻类/管理器）。
  - 下一步（明确）：该类 vtable 的 `+0x4e0` 槽（`0x1e12160`）与 `+0x4f0`（`0x1e121d0`）最可能是“初始化/启动”入口；对这两个槽的被调用情况加探针，确认对象是否真的从未被初始化过。

- **初始化槽调用实测（2026-11-26，已验证）**：
  - `+0x4e0` 槽 `0x1e12160`：整轮仅 **3 次**，`obj` 均为**栈上临时对象**（`0x9eff0c8/0x9eff1a0/0x9efefe8`），vtable 为 `0x3b6baf0`（st=3）与 `0x3b6ba90`（st=6/11）—— 即前面委托链里见过的那些小闭包对象，**不是 `0xb3ea3040`**。
  - `+0x4f0` 槽 `0x1e121d0`：**0 次调用**。
  - 结论（已验证）：**该 app 对象从未被初始化过**（两个候选入口都未以它为参调用），与 `+0x160..+0x178` 零写入完全一致。
  - A17 缺口定案为：**app 对象的初始化/启动步骤缺失**（对象已存在、类正确、未被初始化）。下一步是补齐该初始化调用（`0x1e12160` 以 `0xb3ea3040` 为参调用一次），作为**受控 post-lift 补丁**验证：若随后 `+0x168` bit1 置位 → `0x2c81820` 请求投递 → `d40` 推进，即确认修复点。

- **更正：`+0x4e0/+0x4f0` 槽不是初始化入口（2026-11-26，已验证）**：
  - `0x1e12160` 只有一条指令 **`ret`** —— 是空实现（默认虚方法），被调用 3 次只是“空调用”。
  - `0x1e12170` 形如析构/释放包装（走 `0x225f180` 取全局表后 `br [vt+0x38]`）；`0x1e121d0` 是转发 thunk（按 `[obj+8]/[+0x10]/[+0x18]` 再跳转）。
  - 所以上一节“这两个槽可能是初始化入口、应以 0xb3ea3040 调用”的推断**作废**；“用 exp 补丁调用 0x1e12160”的验证方案也不再成立（调用空函数不会写任何字段）。
  - 仍成立的定案事实：app 对象（vt `0x3b6b5b0`）的 `+0x160..+0x178` 从未被写；`0x1e10550`（真正写 `+0x168=-1` 的函数）在三个镜像中无任何引用、从未执行。
  - 新会话接续建议：**不要再用静态假设挑“入口”**。改为对 `0xb3ea3040+0x168` 加“读”监视（记录读取它的 `pc/lr`），从读取者反推应当写入它的调用序列；或在 stage 4 阶段对 `0x1e07b90` 的主分支逐指令采样寄存器，找出本应初始化该对象的启动流程。

- **读监视结果：`0xb3ea3040+0x168` 从未被读 → 关键分支被跳过（2026-11-26，已验证）**：
  - 在 `nx_ld8` 中对 `0xb3ea31a8`（=`0xb3ea3040+0x168`）加读监视，整轮 **0 次命中**。
  - 但 `0x1e12210` 内 `0x1e12330 ldrb w8,[x20,#0x168]` 若执行必然命中 → **该指令从未执行**。
  - 回看函数头：`0x1e12308 cbz x20,#0x1e12494` —— **若 `x20` 为 0，直接跳到 0x1e12494，整段（含 `ldrb +0x168`、`0x2c81820` 请求投递）全部跳过**。
  - 结论（已验证，重大修正）：此前“`+0x168` bit1 挡住请求投递”的整条推理**作废**——根本原因是进入 `0x1e12210` 时 **`x20` 为空**，代码在第一步就跳出了。
  - 注意：`[sc2]` 记录的 `x0=0xb3ea3040` 是**入口参数**，`x20` 是函数内部另行加载的（源自 `[x0+…]` 链），二者不同，之前把 `x0` 当选 `x20` 是错的。
  - 下一步（必须）：在 `0x1e12210` 入口之后、`0x1e12308` 之前，打印 `x20` 的来源（`pc=0x1e1220x..0x1e12304` 的加载指令与值），确认它应为哪个对象、为何为空。

- **`x20` 的真实来源已定位：全局 `[0x3cca2d8]`（2026-11-26，已验证）**：
  - `0x1e122a0..0x1e122ac` 先算出 `x20 = 0x36`（54），但那只是中间量；
  - **`0x1e122e0..0x1e122e4: ldr x20,[0x3cca2d8]`** 把 `x20` 换成该全局对象；
  - `0x1e12308 cbz x20, #0x1e12494` —— 若 `[0x3cca2d8] == 0`，整段（`ldrb +0x168`、`0x2c81820` 请求投递）被跳过。
  - 这也解释了 `[rd168]` 为何整轮 0 命中：`0x1e12330` 读的是 **`[0x3cca2d8]` 对象的 `+0x168`**，不是 `0xb3ea3040+0x168`。此前把场景对象当被读目标，是错的。
  - 结论（已验证到指令级）：A17 的第一道门是 **全局 `0x3cca2d8` 是否为空**；若为空，处理器在 `0x1e12308` 直接返回。
  - 下一步（一次采样即可）：把 `[0x3cca2d8]` 加入 `[g42]` 采样，确认其取值；若为 0，则追该全局的**赋值者**（它在别处被设置，属于 app/场景管理器初始化的一部分），这就是缺失的初始化步骤。

- **重大更正：处理器操作的对象是 `0x97821940`（vt `0x3be2090`），不是场景对象（2026-11-26，已验证）**：
  - 采样：`[0x3cca2d8] = 0x97821940`（**非空**，所以 `0x1e12308` 的 `cbz x20` 不跳）；该对象 `+0x168 = 0x0c`（**bit1 = 0**）、`+0x170 = 0`、`+0x190 = 0`。
  - 因此真正的门在正确对象上是：`0x1e12334 tbz w8,#1` → bit1=0 → 跳到 `0x1e12388`，`0x2c81820` 请求投递从不执行。
  - 同时更正此前两条结论：①“读 `0xb3ea3040+0x168`”对象错误（`[rd168]` 用有效构建复测仍 0 命中，因为该地址本就不是被读目标）；②“场景对象未初始化”不适用于本处理器。
  - 结论（已验证到取值级）：A17 的当前门是 **`0x97821940+0x168` 的 bit1 恒为 0**（现值 `0x0c`）。下一步对该地址加写监视，找出本应置位它的代码——这将是本链条最后一个未知点。

- **A17 重新定位：请求在启动期就被提交，缺口在提交后的执行（2026-11-26，已验证）**：
  - `[w168b]`（监视 `0x97821aa8`）四次写入，全部带 `pc/lr`：
    1. `st=0  pc=0x2832ea4  v=0x1`
    2. `st=0  pc=0x2833498  v=0x2`（bit1 置位）
    3. `st=0  pc=0x2c72754  v=0xa`（bit3 置位，bit1 仍为 1）
    4. `st=3  pc=0x1e12340  v=0xc`（处理器自己：`and #0xf8; orr #4`，清 bit1）
  - 关键结构关系：`0x97821940+0x168 == 0x97821aa0+8` ⇒ **请求对象 `r=0x97821aa0` 内嵌在父对象 `0x97821940` 的 `+0x160` 处**，其 flags 字节即父对象的 `+0x168`。此前“`+0x168` 是父对象字段”与“`r+8` 是请求标志”其实是同一字节。
  - `0x2c72738..0x2c72754` 是**真正的提交点**：`x0=[0x3d20df8]`（管理器，非空）→ `x1=r` → **`bl 0x2c81820`（提交）** → 然后 `r+8 |= 8`（标记已提交）。即 **请求在 st=0 就已经提交过**。
  - `0x2c81820` 入口要求 `[r+0x10] != 0`，取用后立即清零（`str xzr,[x1,#0x10]`）并构建 Job —— 由日志可见它确实被调用了。
  - 结论（已验证，推翻“请求从未提交”的旧结论）：**请求已提交，但提交后的 Job 执行从未导致 `AIDef` 被打开**；处理器后来看到的 `+0x170/+0x190` 为空只是“已消费”的结果。
  - 下一步：对 `0x2c81820` 创建的 Job 加探针（Job 对象地址、TryStart/Execute、其 fs 调用），确认它是否真的被执行；这是 A17 新的唯一入口。

- **Job 生命周期通用观测（2026-11-26，部分结论）**：
  - `[jl]`（`0x226dbb0` TryStart / `0x226db10` Execute，记录前 40 次）：**全部发生在 st=0**，配额在启动期即用完；涉及多类 Job（vt `0x3bb4800`、`0x3bb4a28`、`0x3b6c928`、`0x3c0f1c8`、`0x3c0ec60`、`0x3bebe68`、**`0x3c0ede8`** 等）。
  - 注意：`0x3c0ede8` 正是场景装载任务 Job `0xb3ea4b90` 的类，而启动期有 4 个同类 Job（`0x75bcb2a0/0x75cc64a0/0x75cdb680/0x75cf0860`，tid 10..13）**确实获得了 Execute** —— 说明该类 Job 的执行机制本身是通的。
  - 因此“装载任务 Job 从不被执行”（`[d8j]`）更可能是**该特定 Job 未被注册/未被启动**，而不是机制缺失；下一步需要把探针收窄到“执行时 x0 == `0xb3ea4b90`”，并同时记录 `0x2c81820` 内新建 Job 的地址（在其 `vt[+?]` 调用处取样）以建立对应关系。
  - 说明：本轮 `[jl]` 配额被启动期占满，属于探针设计问题（应按目标 Job 过滤而非按调用次数截断），已记录为下次修正点。

- **目标 Job 过滤结果：`0xb3ea4b90` 在 st=0 执行过一次、st=3 被 TryStart（2026-11-26，已验证，A17 关键定论）**：
  - `[jl]`（`x0 == 0xb3ea4b90` 过滤）整轮仅 **2 条**：
    1. `a=0x226db10`（Execute）`st=0 tid=36`
    2. `a=0x226dbb0`（TryStart）`st=3 tid=1`
  - 含义：**该 Job 并非“从未被驱动”** —— 它在启动期被 worker(tid=36) 执行过一次；随后在 `st=3` 被主线程调用 `TryStart`，但**此后没有任何 Execute**。
  - 结合之前的 `[d8j]`（当时为 0）：其探针按“当轮解析出的 job 地址”过滤，跨轮地址会变，导致漏检；本轮用实际地址重测得到上述结论，`[d8j]=0` 的解读**作废**。
  - 由此得出 A17 最精确的表述：**装载 Job 在 st=3 的 TryStart 之后没有被执行**（TryStart 未真正启动，或启动后未进入 Execute）。这与“处理器 `0x1e12210` 在 st=3 拿不到已完成项、`d40` 不推进”在时间点上吻合。
  - 下一步（一次即可定性）：记录 `TryStart` 的**返回值**与 Job 内部状态（`+0xc8/+0xd4`）在 st=3 前后的取值，判定是“被状态检查拒绝”还是“已入队但队列无人取”。

- **TryStart 前置条件实测：`d4=1` 不在 {3,4,5} → 被拒绝（2026-11-26，已验证，A17 收口）**：
  - `[jl]` 在 `0x226dbb0` 入口记录该 Job 状态：**`c8=0x7fffffff`（无 item 哨兵）、`d4=1`、`d8=1`、`x1=1`**（`st=3 tid=1`）。
  - 按 Job::TryStart 语义（要求 `[+0xd4] ∈ {3,4,5}` 且 `item == [+0xc8]`）：**`d4=1` 不满足 → TryStart 直接拒绝 → 不会产生 Execute**。与“st=3 之后无 Execute”完全一致。
  - 另外 `d8=1` 说明该 Job 在 st=0 的 Execute 之后被复位到“空闲”态（1），没有被任何队列推入（推入会把 `d4` 置 3）。
  - **A17 最终收口表述**：装载请求在 st=0 已提交并被 Job 执行过一次；随后的 st=3 尝试启动时，Job 处于 `d4=1`（未入队），`TryStart` 拒绝，此后无人再推进 → 处理器拿不到“已完成项” → `d40` 恒 3。
  - 下一步（明确、单点）：找到本应把该 Job 的 `d4` 置 3 的**入队调用**（推入装载管理器队列 `[0x3d20f28]+0x160` 或等价路径），确认它为何未发生。

- **静态找“置 d4=3 的入队写点”：无直接命中（2026-11-26，已验证，方法学）**：
  - 扫描 `str/ stur → [x,#0xd4]` 共 **459 处**（全镜像，含大量无关结构）。
  - 严格过滤“前一条为 `mov wX,#3` 且 `str wX,[…,#0xd4]`”：**0 命中** → 说明状态 3 不是以“常量 3 直接存储”的形式写入，可能经 `orr`/位域合并、结构块拷贝（memcpy 状态块）或由计算值写入。
  - 因此静态定位成本高且易错；正确做法是**运行期写监视**：对 `job+0xd4`（本轮 `0xb3ea4bd4`）加 4 字节写监视，记录每次写入的 `pc/lr/值/阶段` —— 一次运行即可拿到“谁把它置 3（或谁把它留在 1）”。
  - 这与此前 `[w168b]` 的成功经验一致（该次直接给出了 4 个写点与调用链）。

- **`[d4w]` 0 命中 —— 硬编码地址的陷阱（2026-11-26，已验证，方法学）**：
  - 监视 `0xb3ea4bd4`（`0xb3ea4b90+0xd4`）整轮 **0 次写入**；但 `[jl]` 明确读到 `d4=1`，说明该值来自构造/清零而非显式写，或**本轮 Job 地址与 `0xb3ea4b90` 不同**。
  - 事实是后者：本会话已多次观察 Job/对象地址逐轮变化（如 `[jl]` 早前不同轮次出现 `0x75bcb2a0`/`0x75cc64a0` 等）。**对宿主侧探针硬编码 guest 堆地址不可靠**。
  - 正确做法：探针在**运行时解析目标地址** —— 在存储钩子内读取 `d8 = [[0x3c9f320]+0x8d0]`、`job = [d8+0x28]`，再判断 `a == job + 0xd4`。这样跨轮次自动跟随。
  - 该修正同时适用于此前若干按固定地址过滤的探针（`[t40]`/`[d8a]`/`[jl]` 中的 `0xb3ea4b90` 判断），后续应统一改为运行期解析，避免再次出现“0 命中即误判为无写入”。

- **动态地址监视仍为 0 命中 → 发现第二个探针盲区（2026-11-26，已验证，重要）**：
  - 改为运行期解析 `job=[ [[0x3c9f320]+0x8d0]+0x28]` 后，`[d4w]` 仍 **0 次写入**。
  - 结合 `d4=1` 的实测值，说明这些字节**不是经普通 `str` 写入**，而是经**宿主侧批量内存操作**：`nx_override` 对 `memset(0x44f7a70)`/`memcpy(0x44cb770)`/`memmove(0x44cbb90)` 走宿主快路径直接写 `nx_mem`，**完全绕过存储钩子**。
  - 因此凡是用存储钩子做的写监视，对这些被批量拷贝/清零的结构**都会假阴性**——这解释了 `[d4w]`、此前的 `[q170]`、`[s4w]` 等多处 0 命中，需重新审视。
  - 修正方案（下次实施）：在宿主 fast-path 的 `memset/memmove` 分支里，对目标区间与关注地址做重叠检测并记录 `pc/lr/区间/长度`；或临时关闭 fast-path（`?exp=` 下）后再用存储钩子观测。

- **fast-path 重叠检测已加，仍 0 命中 → 写入发生在链接之前（2026-11-26，已验证）**：
  - 在宿主 `memset/memcpy/memmove` 快路径里加入“目标区间是否覆盖 `job+0xd4`”检测（`[bw]`，含 `dst/n/off/lr`）：整轮 **0 命中**。
  - 结合 `[d4w]`（存储钩子，动态地址）也 0 命中，可推断：**该字段的初始化发生在 Job 被链入场景任务（`[d8+0x28]`）之前**——两类探针都以“当前已链接的 job”为条件，因此都看不到早期写入。
  - 修正结论：此前“`d4` 从未被写”应改为“**在 Job 可被探针解析之后从未被写**”；状态 1 很可能是创建期（`0x2c81820` 内或对象分配时）写入的。
  - 下一步（明确）：在 `0x2c81820` 入口/出口捕获它创建/使用的 Job 地址（`x1` 与内部新建对象），**从创建时刻起**对该地址的 `+0xd4` 做监视，即可看到状态写入全序列。
