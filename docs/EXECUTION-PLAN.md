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

## 阶段 B — NVN 设备/窗口/队列与首帧路径
- [ ] B1. 当前启动已稳定运行 ≥40 s、16 个 guest 线程、主循环线程在 `0x2cfd490` 反复调用 `0x2cfb700(obj, 100ms)` 等待对象 `[obj+0x98]` 的 SystemEvent（handle 0x200），事件未被 signal，`cnt` 每次 +100；先实现 vsync/帧事件的周期性 signal（或修正事件句柄/auto-clear 语义），让帧推进。 让 `nvnDeviceInitialize` 之后的窗口/队列/命令缓冲创建全部走通。
- [ ] B2. 实现 `nvnWindowAcquireTexture` → `nvnQueueSubmitCommands` → `nvnQueuePresentTexture` 的帧循环骨架（无渲染也可跑）。
- [ ] B3. 保证主循环稳定运行（≥30 秒无 abort/活锁），Playwright 断言新里程碑。

## 阶段 C — WebGPU 后端 MVP
- [ ] C1. `nvn_wgpu.c` + worker 端 WebGPU 设备/交换链；clear + present。
- [ ] C2. 一个已知 shader 走 Maxwell→SPIR-V→WGSL；reflection 驱动 bind group。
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
