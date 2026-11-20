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
- [ ] A7. 让 `nnMain` 的资源注册阶段完整通过（无活锁、无空接口）。文件层已就绪（索引、挂载名、平台别名、Bootup pack overlay），剩余是接口生命周期。
- [ ] A8. 资源归档接口生命周期：`0x9781e960` 包装对象的 `+0x10` 在 `0x2c81820`（Unload）中被清零并移交给 sm（`0x2c4d5c0([sm+0x1b0], descriptor)`）；随后 `0x2c81da0` 的缓存路径（`0x2c81f3c`）从 `sm+0x9c06f0` 取到同一个已卸载的包装对象，`[wrapper+0x10]` 为空 → 两次 RPC 被跳过 → `0x2c87250` 返回未初始化栈对象（`0xbeef2929…`），最终在 `0x2514e6c` 触发间接调用。已验证：重挂 `impl=0x32507438` 无效，其 `+0x38` 也已清空；在 Unload 处清 `sm+0x9c06f0` 后该槽在 [mk] 前又被写回同一对象（存在未捕获的写入路径）。下一步：定位该写入路径（0x1e08xxx 注册族的 fallthrough 或 sm 的 0x9c06f0 维护代码），恢复“卸载即失效/重新注册”的语义。
- [ ] A9. 资源注册成功后继续推进：`0x2c87250` 状态机（`[obj+0x10]` 状态 8/0xa/0xb/0xe）与 `0x2c4d5c0` 的注册表，确认新建接口而非复用已卸载缓存。

## 阶段 B — NVN 设备/窗口/队列与首帧路径
- [ ] B1. 让 `nvnDeviceInitialize` 之后的窗口/队列/命令缓冲创建全部走通。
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
