# Instructions

- Following Playwright test failed.
- Explain why, be concise, respect Playwright best practices.
- Provide a snippet of code with the fix, if possible.

# Test info

- Name: r4.spec.mjs >> R4: BOTW reaches NVN init and runs guest threads
- Location: tests/browser/r4.spec.mjs:7:1

# Error details

```
Error: expect(received).not.toContain(expected) // indexOf

Expected substring: not "unlifted target"
Received string:        "phase: instantiated
[boot] data=/data
[ipc] server ready (sm:)
[romfs] index: 41052 files, 2782154 bytes
[loader] unresolved import __rel_dyn_end -> stub 0x9000000
[loader] unresolved import __rel_dyn_start -> stub 0x9000010
[loader] unresolved import __rel_plt_end -> stub 0x9000020
[loader] unresolved import __rel_plt_start -> stub 0x9000030
[loader] unresolved import glslcCompile -> stub 0x9000040
[loader] unresolved import glslcCompilePreSpecialized -> stub 0x9000050
[loader] unresolved import glslcCompileSpecialized -> stub 0x9000060
[loader] unresolved import glslcFinalize -> stub 0x9000070
[loader] unresolved import glslcGetDefaultOptions -> stub 0x9000080
[loader] unresolved import glslcGetVersion -> stub 0x9000090
[loader] unresolved import glslcInitialize -> stub 0x90000a0
[loader] unresolved import glslcSetAllocator -> stub 0x90000b0
[loader] unresolved import __rel_dyn_end -> stub 0x9000000
[loader] unresolved import __rel_dyn_start -> stub 0x9000010
[loader] unresolved import __rel_plt_end -> stub 0x9000020
[loader] unresolved import __rel_plt_start -> stub 0x9000030
[loader] unresolved import __rel_dyn_end -> stub 0x9000000
[loader] unresolved import __rel_dyn_start -> stub 0x9000010
[loader] unresolved import __rel_plt_end -> stub 0x9000020
[loader] unresolved import __rel_plt_start -> stub 0x9000030
[loader] entry _ZN2nn4init5StartEmmPFvvES2_ at 0x4296c50; relocated 262781 (cross 7953), unresolved 22
[loader] main     base=0x01000000 size=0x2e0e988 text_end=0x2129ba4 syms=480 relocs=211961 (cross 1402, unresolved 12)
[loader] subsdk0  base=0x05000000 size=0x79d498 text_end=0x3732b0 syms=11520 relocs=19175 (cross 6541, unresolved 4)
[loader] sdk      base=0x04000000 size=0xd4fdc0 text_end=0x52d880 syms=25091 relocs=31667 (cross 10, unresolved 6)
[boot] entering _ZN2nn4init5StartEmmPFvvES2_ at 0x4296c50 sp=0x9f00000
[svc] first #0x29 pc=0x437ebc0 x0=0x9effe90 x1=0xb x2=0 x3=0x2
[svc] first #0x6 pc=0x437ea28 x0=0x9effe48 x1=0x9effe78 x2=0x9effe90 x3=0x4000
[sync] QueryMemory stack addr=0x9effe90 state=0 base=0x6000000 size=0x3f00000
[svc] first #0xc pc=0x437ea78 x0=0x9effe7c x1=0x1 x2=0x9effe78 x3=0x4000
[svc] first #0x25 pc=0x437eb90 x0=0x9effe40 x1=0x1 x2=0x1c0 x3=0x6000000
[hle] unresolved stub called: 0x90000c0 (pc=0x452472c)
[init] sdk: 106 entries at 0x4c13648
[init] sdk[0] -> 0x4004ad0
[init] sdk[1] -> 0x4004bf0
[init] sdk[2] -> 0x4004c40
[init] sdk[3] -> 0x4004d00
[init] sdk[4] -> 0x4012420
[svc] first #0x1d pc=0x437eb44 x0=0x4bee55c x1=0xffffffff x2=0x4490d48 x3=0x7
[init] subsdk0: 44 entries at 0x5600338
[init] subsdk0[0] -> 0x5000570
[init] subsdk0[1] -> 0x5000ec0
[init] subsdk0[2] -> 0x5001020
[init] subsdk0[3] -> 0x50015b0
[init] subsdk0[4] -> 0x5003020
[ipc] ConnectToNamedPort(\"sm:\")
[ipc] sm: type=6 cmd=0 data=12 special=1 handles=0/0
[ipc] sm: Initialize
[ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"lm\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] lm type=6 cmd=0 data=12 special=1 handles=0/0
[ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[svc] first #0x2c pc=0x437ebdc x0=0xf0000000 x1=0x1000 x2=0x10000000 x3=0
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"aoc:u\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[svc] first #0x1 pc=0x437e9f0 x0=0x9efff68 x1=0xc3000000 x2=0xc3000000 x3=0x8
[init] main: 1009 entries at 0x3c87de0
[init] main[0] -> 0x1012890
[init] main[1] -> 0x1012b60
[init] main[2] -> 0x1012d50
[init] main[3] -> 0x1012d90
[init] main[4] -> 0x1012de0
[boot] nnMain reached (guest pc=0x451ee4c)
[svc] first #0xd pc=0x437ea8c x0=0x1 x1=0x2c x2=0x10 x3=0
[svc] first #0xf pc=0x437eab4 x0=0x1 x1=0xffffffff x2=0x1 x3=0x1
[svc] first #0x10 pc=0x437eabc x0=0x4ca5bb8 x1=0xc000310 x2=0x1 x3=0x1
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"nvdrv\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] nvdrv type=6 cmd=3 data=8 special=0 handles=2/0
[ipc] nvdrv cmd 3 type 6 data 8 (generic success)
[ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] nvdrv type=7 cmd=4 data=12 special=0 handles=0/0
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] nvdrv type=6 cmd=8 data=12 special=1 handles=0/0
[ipc] nvdrv cmd 8 type 6 data 12 (generic success)
[ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] nvdrv type=6 cmd=13 data=16 special=0 handles=0/0
[ipc] nvdrv cmd 13 type 6 data 16 (generic success)
[ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[nvn] proc nvnDeviceInitialize
[nvn] proc nvnDeviceGetProcAddress
[nvn] proc nvnDeviceBuilderSetDefaults
[nvn] proc nvnDeviceBuilderSetFlags
[nvn] proc nvnDeviceBuilderGetFlags
[nvn] proc nvnDeviceFinalize
[nvn] proc nvnDeviceSetDebugLabel
[nvn] proc nvnDeviceGetInteger
[nvn] proc nvnDeviceGetCurrentTimestampInNanoseconds
[nvn] proc nvnDeviceSetIntermediateShaderCache
[nvn] proc nvnDeviceGetTextureHandle
[nvn] proc nvnDeviceGetTexelFetchHandle
[nvn] proc nvnDeviceGetImageHandle
[nvn] proc nvnDeviceInstallDebugCallback
[nvn] proc nvnDeviceGenerateDebugDomainId
[nvn] proc nvnDeviceSetWindowOriginMode
[nvn] proc nvnDeviceSetDepthMode
[nvn] proc nvnDeviceRegisterFastClearColor
[nvn] proc nvnDeviceRegisterFastClearColori
[nvn] proc nvnDeviceRegisterFastClearColorui
[nvn] proc nvnDeviceRegisterFastClearDepth
[nvn] proc nvnDeviceGetWindowOriginMode
[nvn] proc nvnDeviceGetDepthMode
[nvn] proc nvnDeviceGetTimestampInNanoseconds
[nvn] proc nvnDeviceApplyDeferredFinalizes
[nvn] proc nvnDeviceFinalizeCommandHandle
[nvn] proc nvnDeviceWalkDebugDatabase
[nvn] proc nvnDeviceGetSeparateTextureHandle
[nvn] proc nvnDeviceGetSeparateSamplerHandle
[nvn] proc nvnDeviceIsExternalDebuggerAttached
[nvn] proc nvnQueueGetError
[nvn] proc nvnQueueGetTotalCommandMemoryUsed
[nvn] proc nvnQueueGetTotalControlMemoryUsed
[nvn] proc nvnQueueGetTotalComputeMemoryUsed
[nvn] proc nvnQueueResetMemoryUsageCounts
[nvn] proc nvnQueueBuilderSetDevice
[nvn] proc nvnQueueBuilderSetDefaults
[nvn] proc nvnQueueBuilderSetFlags
[nvn] proc nvnQueueBuilderSetCommandMemorySize
[nvn] proc nvnQueueBuilderSetComputeMemorySize
[nvn] proc nvnQueueBuilderSetControlMemorySize
[nvn] proc nvnQueueBuilderGetQueueMemorySize
[nvn] proc nvnQueueBuilderSetQueueMemory
[nvn] proc nvnQueueBuilderSetCommandFlushThreshold
[nvn] proc nvnQueueBuilderSetQueuePriority
[nvn] proc nvnQueueBuilderGetQueuePriority
[nvn] proc nvnQueueBuilderGetDevice
[nvn] proc nvnQueueBuilderGetFlags
[nvn] proc nvnQueueBuilderGetCommandMemorySize
[nvn] proc nvnQueueBuilderGetComputeMemorySize
[nvn] proc nvnQueueBuilderGetControlMemorySize
[nvn] proc nvnQueueBuilderGetCommandFlushThreshold
[nvn] proc nvnQueueBuilderGetMemorySize
[nvn] proc nvnQueueBuilderGetMemory
[nvn] proc nvnQueueInitialize
[nvn] proc nvnQueueFinalize
[nvn] proc nvnQueueSetDebugLabel
[nvn] proc nvnQueueSubmitCommands
[nvn] proc nvnQueueFlush
[nvn] proc nvnQueueFinish
[nvn] proc nvnQueuePresentTexture
[nvn] proc nvnQueueAcquireTexture
[nvn] proc nvnWindowBuilderSetDevice
[nvn] proc nvnWindowBuilderSetDefaults
[nvn] proc nvnWindowBuilderSetNativeWindow
[nvn] proc nvnWindowBuilderSetTextures
[nvn] proc nvnWindowBuilderSetPresentInterval
[nvn] proc nvnWindowBuilderSetNumActiveTextures
[nvn] proc nvnWindowBuilderGetDevice
[nvn] proc nvnWindowBuilderGetNumTextures
[nvn] proc nvnWindowBuilderGetTexture
[nvn] proc nvnWindowBuilderGetNativeWindow
[nvn] proc nvnWindowBuilderGetPresentInterval
[nvn] proc nvnWindowBuilderGetNumActiveTextures
[nvn] proc nvnWindowInitialize
[nvn] proc nvnWindowFinalize
[nvn] proc nvnWindowSetDebugLabel
[nvn] proc nvnWindowAcquireTexture
[nvn] proc nvnWindowGetNativeWindow
[nvn] proc nvnWindowGetPresentInterval
[nvn] proc nvnWindowSetPresentInterval
[nvn] proc nvnWindowSetCrop
[nvn] proc nvnWindowGetCrop
[nvn] proc nvnWindowSetNumActiveTextures
[nvn] proc nvnWindowGetNumActiveTextures
[nvn] proc nvnWindowGetNumTextures
[nvn] proc nvnProgramInitialize
[nvn] proc nvnProgramFinalize
[nvn] proc nvnProgramSetDebugLabel
[nvn] proc nvnProgramSetShaders
[nvn] proc nvnProgramSetShadersExt
[nvn] proc nvnProgramSetSampleShading
[nvn] proc nvnMemoryPoolBuilderSetDevice
[nvn] proc nvnMemoryPoolBuilderSetDefaults
[nvn] proc nvnMemoryPoolBuilderSetStorage
[nvn] proc nvnMemoryPoolBuilderSetFlags
[nvn] proc nvnMemoryPoolBuilderGetDevice
[nvn] proc nvnMemoryPoolBuilderGetMemory
[nvn] proc nvnMemoryPoolBuilderGetSize
[nvn] proc nvnMemoryPoolBuilderGetFlags
[nvn] proc nvnMemoryPoolInitialize
[nvn] proc nvnMemoryPoolSetDebugLabel
[nvn] proc nvnMemoryPoolFinalize
[nvn] proc nvnMemoryPoolMap
[nvn] proc nvnMemoryPoolFlushMappedRange
[nvn] proc nvnMemoryPoolInvalidateMappedRange
[nvn] proc nvnMemoryPoolGetBufferAddress
[nvn] proc nvnMemoryPoolMapVirtual
[nvn] proc nvnMemoryPoolGetSize
[nvn] proc nvnMemoryPoolGetFlags
[nvn] proc nvnTexturePoolInitialize
[nvn] proc nvnTexturePoolSetDebugLabel
[nvn] proc nvnTexturePoolFinalize
[nvn] proc nvnTexturePoolRegisterTexture
[nvn] proc nvnTexturePoolRegisterImage
[nvn] proc nvnTexturePoolGetMemoryPool
[nvn] proc nvnTexturePoolGetMemoryOffset
[nvn] proc nvnTexturePoolGetSize
[nvn] proc nvnSamplerPoolInitialize
[nvn] proc nvnSamplerPoolSetDebugLabel
[nvn] proc nvnSamplerPoolFinalize
[nvn] proc nvnSamplerPoolRegisterSampler
[nvn] proc nvnSamplerPoolRegisterSamplerBuilder
[nvn] proc nvnSamplerPoolGetMemoryPool
[nvn] proc nvnSamplerPoolGetMemoryOffset
[nvn] proc nvnSamplerPoolGetSize
[nvn] proc nvnBufferBuilderSetDevice
[nvn] proc nvnBufferBuilderSetDefaults
[nvn] proc nvnBufferBuilderSetStorage
[nvn] proc nvnBufferBuilderGetDevice
[nvn] proc nvnBufferBuilderGetMemoryPool
[nvn] proc nvnBufferBuilderGetMemoryOffset
[nvn] proc nvnBufferBuilderGetSize
[nvn] proc nvnBufferInitialize
[nvn] proc nvnBufferSetDebugLabel
[nvn] proc nvnBufferFinalize
[nvn] proc nvnBufferMap
[nvn] proc nvnBufferGetAddress
[nvn] proc nvnBufferFlushMappedRange
[nvn] proc nvnBufferInvalidateMappedRange
[nvn] proc nvnBufferGetMemoryPool
[nvn] proc nvnBufferGetMemoryOffset
[nvn] proc nvnBufferGetSize
[nvn] proc nvnBufferGetDebugID
[nvn] proc nvnTextureBuilderSetDevice
[nvn] proc nvnTextureBuilderSetDefaults
[nvn] proc nvnTextureBuilderSetFlags
[nvn] proc nvnTextureBuilderSetTarget
[nvn] proc nvnTextureBuilderSetWidth
[nvn] proc nvnTextureBuilderSetHeight
[nvn] proc nvnTextureBuilderSetDepth
[nvn] proc nvnTextureBuilderSetSize1D
[nvn] proc nvnTextureBuilderSetSize2D
[nvn] proc nvnTextureBuilderSetSize3D
[nvn] proc nvnTextureBuilderSetLevels
[nvn] proc nvnTextureBuilderSetFormat
[nvn] proc nvnTextureBuilderSetSamples
[nvn] proc nvnTextureBuilderSetSwizzle
[nvn] proc nvnTextureBuilderSetDepthStencilMode
[nvn] proc nvnTextureBuilderGetStorageSize
[nvn] proc nvnTextureBuilderGetStorageAlignment
[nvn] proc nvnTextureBuilderSetStorage
[nvn] proc nvnTextureBuilderSetPackagedTextureData
[nvn] proc nvnTextureBuilderSetPackagedTextureLayout
[nvn] proc nvnTextureBuilderSetStride
[nvn] proc nvnTextureBuilderSetGLTextureName
[nvn] proc nvnTextureBuilderGetStorageClass
[nvn] proc nvnTextureBuilderGetDevice
[nvn] proc nvnTextureBuilderGetFlags
[nvn] proc nvnTextureBuilderGetTarget
[nvn] proc nvnTextureBuilderGetWidth
[nvn] proc nvnTextureBuilderGetHeight
[nvn] proc nvnTextureBuilderGetDepth
[nvn] proc nvnTextureBuilderGetLevels
[nvn] proc nvnTextureBuilderGetFormat
[nvn] proc nvnTextureBuilderGetSamples
[nvn] proc nvnTextureBuilderGetSwizzle
[nvn] proc nvnTextureBuilderGetDepthStencilMode
[nvn] proc nvnTextureBuilderGetPackagedTextureData
[nvn] proc nvnTextureBuilderGetPackagedTextureLayout
[nvn] proc nvnTextureBuilderGetStride
[nvn] proc nvnTextureBuilderGetSparseTileLayout
[nvn] proc nvnTextureBuilderGetGLTextureName
[nvn] proc nvnTextureBuilderGetZCullStorageSize
[nvn] proc nvnTextureBuilderGetMemoryPool
[nvn] proc nvnTextureBuilderGetMemoryOffset
[nvn] proc nvnTextureBuilderGetRawStorageClass
[nvn] proc nvnTextureViewSetDefaults
[nvn] proc nvnTextureViewSetLevels
[nvn] proc nvnTextureViewSetLayers
[nvn] proc nvnTextureViewSetFormat
[nvn] proc nvnTextureViewSetSwizzle
[nvn] proc nvnTextureViewSetDepthStencilMode
[nvn] proc nvnTextureViewSetTarget
[nvn] proc nvnTextureViewGetLevels
[nvn] proc nvnTextureViewGetLayers
[nvn] proc nvnTextureViewGetFormat
[nvn] proc nvnTextureViewGetSwizzle
[nvn] proc nvnTextureViewGetDepthStencilMode
[nvn] proc nvnTextureViewGetTarget
[nvn] proc nvnTextureViewCompare
[nvn] proc nvnTextureInitialize
[nvn] proc nvnTextureGetZCullStorageSize
[nvn] proc nvnTextureFinalize
[nvn] proc nvnTextureSetDebugLabel
[nvn] proc nvnTextureGetStorageClass
[nvn] proc nvnTextureGetViewOffset
[nvn] proc nvnTextureGetFlags
[nvn] proc nvnTextureGetTarget
[nvn] proc nvnTextureGetWidth
[nvn] proc nvnTextureGetHeight
[nvn] proc nvnTextureGetDepth
[nvn] proc nvnTextureGetLevels
[nvn] proc nvnTextureGetFormat
[nvn] proc nvnTextureGetSamples
[nvn] proc nvnTextureGetSwizzle
[nvn] proc nvnTextureGetDepthStencilMode
[nvn] proc nvnTextureGetStride
[nvn] proc nvnTextureGetTextureAddress
[nvn] proc nvnTextureGetSparseTileLayout
[nvn] proc nvnTextureWriteTexels
[nvn] proc nvnTextureWriteTexelsStrided
[nvn] proc nvnTextureReadTexels
[nvn] proc nvnTextureReadTexelsStrided
[nvn] proc nvnTextureFlushTexels
[nvn] proc nvnTextureInvalidateTexels
[nvn] proc nvnTextureGetMemoryPool
[nvn] proc nvnTextureGetMemoryOffset
[nvn] proc nvnTextureGetStorageSize
[nvn] proc nvnTextureCompare
[nvn] proc nvnTextureGetDebugID
[nvn] proc nvnTextureGetRawStorageClass
[nvn] proc nvnSamplerBuilderSetDevice
[nvn] proc nvnSamplerBuilderSetDefaults
[nvn] proc nvnSamplerBuilderSetMinMagFilter
[nvn] proc nvnSamplerBuilderSetWrapMode
[nvn] proc nvnSamplerBuilderSetLodClamp
[nvn] proc nvnSamplerBuilderSetLodBias
[nvn] proc nvnSamplerBuilderSetCompare
[nvn] proc nvnSamplerBuilderSetBorderColor
[nvn] proc nvnSamplerBuilderSetBorderColori
[nvn] proc nvnSamplerBuilderSetBorderColorui
[nvn] proc nvnSamplerBuilderSetMaxAnisotropy
[nvn] proc nvnSamplerBuilderSetReductionFilter
[nvn] proc nvnSamplerBuilderSetLodSnap
[nvn] proc nvnSamplerBuilderGetDevice
[nvn] proc nvnSamplerBuilderGetMinMagFilter
[nvn] proc nvnSamplerBuilderGetWrapMode
[nvn] proc nvnSamplerBuilderGetLodClamp
[nvn] proc nvnSamplerBuilderGetLodBias
[nvn] proc nvnSamplerBuilderGetCompare
[nvn] proc nvnSamplerBuilderGetBorderColor
[nvn] proc nvnSamplerBuilderGetBorderColori
[nvn] proc nvnSamplerBuilderGetBorderColorui
[nvn] proc nvnSamplerBuilderGetMaxAnisotropy
[nvn] proc nvnSamplerBuilderGetReductionFilter
[nvn] proc nvnSamplerBuilderGetLodSnap
[nvn] proc nvnSamplerInitialize
[nvn] proc nvnSamplerFinalize
[nvn] proc nvnSamplerSetDebugLabel
[nvn] proc nvnSamplerGetMinMagFilter
[nvn] proc nvnSamplerGetWrapMode
[nvn] proc nvnSamplerGetLodClamp
[nvn] proc nvnSamplerGetLodBias
[nvn] proc nvnSamplerGetCompare
[nvn] proc nvnSamplerGetBorderColor
[nvn] proc nvnSamplerGetBorderColori
[nvn] proc nvnSamplerGetBorderColorui
[nvn] proc nvnSamplerGetMaxAnisotropy
[nvn] proc nvnSamplerGetReductionFilter
[nvn] proc nvnSamplerCompare
[nvn] proc nvnSamplerGetDebugID
[nvn] proc nvnBlendStateSetDefaults
[nvn] proc nvnBlendStateSetBlendTarget
[nvn] proc nvnBlendStateSetBlendFunc
[nvn] proc nvnBlendStateSetBlendEquation
[nvn] proc nvnBlendStateSetAdvancedMode
[nvn] proc nvnBlendStateSetAdvancedOverlap
[nvn] proc nvnBlendStateSetAdvancedPremultipliedSrc
[nvn] proc nvnBlendStateSetAdvancedNormalizedDst
[nvn] proc nvnBlendStateGetBlendTarget
[nvn] proc nvnBlendStateGetBlendFunc
[nvn] proc nvnBlendStateGetBlendEquation
[nvn] proc nvnBlendStateGetAdvancedMode
[nvn] proc nvnBlendStateGetAdvancedOverlap
[nvn] proc nvnBlendStateGetAdvancedPremultipliedSrc
[nvn] proc nvnBlendStateGetAdvancedNormalizedDst
[nvn] proc nvnColorStateSetDefaults
[nvn] proc nvnColorStateSetBlendEnable
[nvn] proc nvnColorStateSetLogicOp
[nvn] proc nvnColorStateSetAlphaTest
[nvn] proc nvnColorStateGetBlendEnable
[nvn] proc nvnColorStateGetLogicOp
[nvn] proc nvnColorStateGetAlphaTest
[nvn] proc nvnChannelMaskStateSetDefaults
[nvn] proc nvnChannelMaskStateSetChannelMask
[nvn] proc nvnChannelMaskStateGetChannelMask
[nvn] proc nvnMultisampleStateSetDefaults
[nvn] proc nvnMultisampleStateSetMultisampleEnable
[nvn] proc nvnMultisampleStateSetSamples
[nvn] proc nvnMultisampleStateSetAlphaToCoverageEnable
[nvn] proc nvnMultisampleStateSetAlphaToCoverageDither
[nvn] proc nvnMultisampleStateGetMultisampleEnable
[nvn] proc nvnMultisampleStateGetSamples
[nvn] proc nvnMultisampleStateGetAlphaToCoverageEnable
[nvn] proc nvnMultisampleStateGetAlphaToCoverageDither
[nvn] proc nvnMultisampleStateSetRasterSamples
[nvn] proc nvnMultisampleStateGetRasterSamples
[nvn] proc nvnMultisampleStateSetCoverageModulationMode
[nvn] proc nvnMultisampleStateGetCoverageModulationMode
[nvn] proc nvnMultisampleStateSetCoverageToColorEnable
[nvn] proc nvnMultisampleStateGetCoverageToColorEnable
[nvn] proc nvnMultisampleStateSetCoverageToColorOutput
[nvn] proc nvnMultisampleStateGetCoverageToColorOutput
[nvn] proc nvnMultisampleStateSetSampleLocationsEnable
[nvn] proc nvnMultisampleStateGetSampleLocationsEnable
[nvn] proc nvnMultisampleStateGetSampleLocationsGrid
[nvn] proc nvnMultisampleStateSetSampleLocationsGridEnable
[nvn] proc nvnMultisampleStateGetSampleLocationsGridEnable
[nvn] proc nvnMultisampleStateSetSampleLocations
[nvn] proc nvnPolygonStateSetDefaults
[nvn] proc nvnPolygonStateSetCullFace
[nvn] proc nvnPolygonStateSetFrontFace
[nvn] proc nvnPolygonStateSetPolygonMode
[nvn] proc nvnPolygonStateSetPolygonOffsetEnables
[nvn] proc nvnPolygonStateGetCullFace
[nvn] proc nvnPolygonStateGetFrontFace
[nvn] proc nvnPolygonStateGetPolygonMode
[nvn] proc nvnPolygonStateGetPolygonOffsetEnables
[nvn] proc nvnDepthStencilStateSetDefaults
[nvn] proc nvnDepthStencilStateSetDepthTestEnable
[nvn] proc nvnDepthStencilStateSetDepthWriteEnable
[nvn] proc nvnDepthStencilStateSetDepthFunc
[nvn] proc nvnDepthStencilStateSetStencilTestEnable
[nvn] proc nvnDepthStencilStateSetStencilFunc
[nvn] proc nvnDepthStencilStateSetStencilOp
[nvn] proc nvnDepthStencilStateGetDepthTestEnable
[nvn] proc nvnDepthStencilStateGetDepthWriteEnable
[nvn] proc nvnDepthStencilStateGetDepthFunc
[nvn] proc nvnDepthStencilStateGetStencilTestEnable
[nvn] proc nvnDepthStencilStateGetStencilFunc
[nvn] proc nvnDepthStencilStateGetStencilOp
[nvn] proc nvnVertexAttribStateSetDefaults
[nvn] proc nvnVertexAttribStateSetFormat
[nvn] proc nvnVertexAttribStateSetStreamIndex
[nvn] proc nvnVertexAttribStateGetFormat
[nvn] proc nvnVertexAttribStateGetStreamIndex
[nvn] proc nvnVertexStreamStateSetDefaults
[nvn] proc nvnVertexStreamStateSetStride
[nvn] proc nvnVertexStreamStateSetDivisor
[nvn] proc nvnVertexStreamStateGetStride
[nvn] proc nvnVertexStreamStateGetDivisor
[nvn] proc nvnCommandBufferInitialize
[nvn] proc nvnCommandBufferFinalize
[nvn] proc nvnCommandBufferSetDebugLabel
[nvn] proc nvnCommandBufferSetMemoryCallback
[nvn] proc nvnCommandBufferSetMemoryCallbackData
[nvn] proc nvnCommandBufferSetCommandMemoryCallbackEnabled
[nvn] proc nvnCommandBufferAddCommandMemory
[nvn] proc nvnCommandBufferAddControlMemory
[nvn] proc nvnCommandBufferGetCommandMemorySize
[nvn] proc nvnCommandBufferGetCommandMemoryUsed
[nvn] proc nvnCommandBufferGetCommandMemoryFree
[nvn] proc nvnCommandBufferGetControlMemorySize
[nvn] proc nvnCommandBufferGetControlMemoryUsed
[nvn] proc nvnCommandBufferGetControlMemoryFree
[nvn] proc nvnCommandBufferBeginRecording
[nvn] proc nvnCommandBufferEndRecording
[nvn] proc nvnCommandBufferCallCommands
[nvn] proc nvnCommandBufferCopyCommands
[nvn] proc nvnCommandBufferBindBlendState
[nvn] proc nvnCommandBufferBindChannelMaskState
[nvn] proc nvnCommandBufferBindColorState
[nvn] proc nvnCommandBufferBindMultisampleState
[nvn] proc nvnCommandBufferBindPolygonState
[nvn] proc nvnCommandBufferBindDepthStencilState
[nvn] proc nvnCommandBufferBindVertexAttribState
[nvn] proc nvnCommandBufferBindVertexStreamState
[nvn] proc nvnCommandBufferBindProgram
[nvn] proc nvnCommandBufferBindVertexBuffer
[nvn] proc nvnCommandBufferBindVertexBuffers
[nvn] proc nvnCommandBufferBindUniformBuffer
[nvn] proc nvnCommandBufferBindUniformBuffers
[nvn] proc nvnCommandBufferBindTransformFeedbackBuffer
[nvn] proc nvnCommandBufferBindTransformFeedbackBuffers
[nvn] proc nvnCommandBufferBindStorageBuffer
[nvn] proc nvnCommandBufferBindStorageBuffers
[nvn] proc nvnCommandBufferBindTexture
[nvn] proc nvnCommandBufferBindTextures
[nvn] proc nvnCommandBufferBindImage
[nvn] proc nvnCommandBufferBindImages
[nvn] proc nvnCommandBufferSetPatchSize
[nvn] proc nvnCommandBufferSetInnerTessellationLevels
[nvn] proc nvnCommandBufferSetOuterTessellationLevels
[nvn] proc nvnCommandBufferSetPrimitiveRestart
[nvn] proc nvnCommandBufferBeginTransformFeedback
[nvn] proc nvnCommandBufferEndTransformFeedback
[nvn] proc nvnCommandBufferPauseTransformFeedback
[nvn] proc nvnCommandBufferResumeTransformFeedback
[nvn] proc nvnCommandBufferDrawTransformFeedback
[nvn] proc nvnCommandBufferDrawArrays
[nvn] proc nvnCommandBufferDrawElements
[nvn] proc nvnCommandBufferDrawElementsBaseVertex
[nvn] proc nvnCommandBufferDrawArraysInstanced
[nvn] proc nvnCommandBufferDrawElementsInstanced
[nvn] proc nvnCommandBufferDrawArraysIndirect
[nvn] proc nvnCommandBufferDrawElementsIndirect
[nvn] proc nvnCommandBufferMultiDrawArraysIndirectCount
[nvn] proc nvnCommandBufferMultiDrawElementsIndirectCount
[nvn] proc nvnCommandBufferClearColor
[nvn] proc nvnCommandBufferClearColori
[nvn] proc nvnCommandBufferClearColorui
[nvn] proc nvnCommandBufferClearDepthStencil
[nvn] proc nvnCommandBufferDispatchCompute
[nvn] proc nvnCommandBufferDispatchComputeIndirect
[nvn] proc nvnCommandBufferSetViewport
[nvn] proc nvnCommandBufferSetViewports
[nvn] proc nvnCommandBufferSetViewportSwizzles
[nvn] proc nvnCommandBufferSetScissor
[nvn] proc nvnCommandBufferSetScissors
[nvn] proc nvnCommandBufferSetDepthRange
[nvn] proc nvnCommandBufferSetDepthBounds
[nvn] proc nvnCommandBufferSetDepthRanges
[nvn] proc nvnCommandBufferSetTiledCacheAction
[nvn] proc nvnCommandBufferSetTiledCacheTileSize
[nvn] proc nvnCommandBufferBindSeparateTexture
[nvn] proc nvnCommandBufferBindSeparateSampler
[nvn] proc nvnCommandBufferBindSeparateTextures
[nvn] proc nvnCommandBufferBindSeparateSamplers
[nvn] proc nvnCommandBufferSetStencilValueMask
[nvn] proc nvnCommandBufferSetStencilMask
[nvn] proc nvnCommandBufferSetStencilRef
[nvn] proc nvnCommandBufferSetBlendColor
[nvn] proc nvnCommandBufferSetPointSize
[nvn] proc nvnCommandBufferSetLineWidth
[nvn] proc nvnCommandBufferSetPolygonOffsetClamp
[nvn] proc nvnCommandBufferSetAlphaRef
[nvn] proc nvnCommandBufferSetSampleMask
[nvn] proc nvnCommandBufferSetRasterizerDiscard
[nvn] proc nvnCommandBufferSetDepthClamp
[nvn] proc nvnCommandBufferSetConservativeRasterEnable
[nvn] proc nvnCommandBufferSetConservativeRasterDilate
[nvn] proc nvnCommandBufferSetSubpixelPrecisionBias
[nvn] proc nvnCommandBufferCopyBufferToTexture
[nvn] proc nvnCommandBufferCopyTextureToBuffer
[nvn] proc nvnCommandBufferCopyTextureToTexture
[nvn] proc nvnCommandBufferCopyBufferToBuffer
[nvn] proc nvnCommandBufferClearBuffer
[nvn] proc nvnCommandBufferClearTexture
[nvn] proc nvnCommandBufferClearTexturei
[nvn] proc nvnCommandBufferClearTextureui
[nvn] proc nvnCommandBufferUpdateUniformBuffer
[nvn] proc nvnCommandBufferReportCounter
[nvn] proc nvnCommandBufferResetCounter
[nvn] proc nvnCommandBufferReportValue
[nvn] proc nvnCommandBufferSetRenderEnable
[nvn] proc nvnCommandBufferSetRenderEnableConditional
[nvn] proc nvnCommandBufferSetRenderTargets
[nvn] proc nvnCommandBufferDiscardColor
[nvn] proc nvnCommandBufferDiscardDepthStencil
[nvn] proc nvnCommandBufferDownsample
[nvn] proc nvnCommandBufferTiledDownsample
[nvn] proc nvnCommandBufferDownsampleTextureView
[nvn] proc nvnCommandBufferTiledDownsampleTextureView
[nvn] proc nvnCommandBufferBarrier
[nvn] proc nvnCommandBufferWaitSync
[nvn] proc nvnCommandBufferFenceSync
[nvn] proc nvnCommandBufferSetTexturePool
[nvn] proc nvnCommandBufferSetSamplerPool
[nvn] proc nvnCommandBufferSetShaderScratchMemory
[nvn] proc nvnCommandBufferSaveZCullData
[nvn] proc nvnCommandBufferRestoreZCullData
[nvn] proc nvnCommandBufferSetCopyRowStride
[nvn] proc nvnCommandBufferSetCopyImageStride
[nvn] proc nvnCommandBufferGetCopyRowStride
[nvn] proc nvnCommandBufferGetCopyImageStride
[nvn] proc nvnCommandBufferDrawTexture
[nvn] proc nvnProgramSetSubroutineLinkage
[nvn] proc nvnCommandBufferSetProgramSubroutines
[nvn] proc nvnCommandBufferBindCoverageModulationTable
[nvn] proc nvnCommandBufferResolveDepthBuffer
[nvn] proc nvnCommandBufferSetColorReductionEnable
[nvn] proc nvnCommandBufferSetColorReductionThresholds
[nvn] proc nvnCommandBufferPushDebugGroupStatic
[nvn] proc nvnCommandBufferPushDebugGroupDynamic
[nvn] proc nvnCommandBufferPushDebugGroup
[nvn] proc nvnCommandBufferPopDebugGroup
[nvn] proc nvnCommandBufferPopDebugGroupId
[nvn] proc nvnCommandBufferInsertDebugMarkerStatic
[nvn] proc nvnCommandBufferInsertDebugMarkerDynamic
[nvn] proc nvnCommandBufferInsertDebugMarker
[nvn] proc nvnCommandBufferGetMemoryCallback
[nvn] proc nvnCommandBufferGetMemoryCallbackData
[nvn] proc nvnCommandBufferIsRecording
[nvn] proc nvnSyncInitialize
[nvn] proc nvnSyncFinalize
[nvn] proc nvnSyncSetDebugLabel
[nvn] proc nvnQueueFenceSync
[nvn] proc nvnSyncWait
[nvn] proc nvnQueueWaitSync
[nvn] proc nvnSyncInitializeFromFencedGLSync
[nvn] proc nvnSyncCreateGLSync
[nvn] proc nvnEventBuilderSetDefaults
[nvn] proc nvnEventBuilderSetStorage
[nvn] proc nvnEventBuilderGetStorage
[nvn] proc nvnEventInitialize
[nvn] proc nvnEventFinalize
[nvn] proc nvnEventGetValue
[nvn] proc nvnEventSignal
[nvn] proc nvnCommandBufferWaitEvent
[nvn] proc nvnCommandBufferSignalEvent
[nvn] proc nvnCommandBufferSetStencilCullCriteria
[as] AllocateSpace size=0x10000 -> 0x6008000
[svc] first #0x4 pc=0x437ea14 x0=0x6008000 x1=0x11006000 x2=0x10000 x3=0x10000
[sync] svc0x4 MapMemory dst=0x6008000 src=0x11006000 size=0x10000 tid=0x1f57380
[svc] first #0x8 pc=0x437ea48 x0=0x9effb58 x1=0x432e240 x2=0x11016020 x3=0x6017fe0
[svc] first #0x9 pc=0x437ea5c x0=0x1000 x1=0x11016020 x2=0x8 x3=0x6017fe0
[gt] pthread_create h=0x1000 rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x6017fe0 arg=0x11016020 tls=0xe001000
[svc] first #0x1c pc=0x437eb3c x0=0x11005d08 x1=0x11005d10 x2=0x1000 x3=0xffffffffffffffff
[svc] first #0xb pc=0x437ea6c x0=0x989680 x1=0x2ee00 x2=0x1 x3=0x110183a0
[as] AllocateSpace size=0x1000 -> 0x6020000
[sync] svc0x4 MapMemory dst=0x6020000 src=0x11022000 size=0x1000 tid=0xd6c44418
[gt] pthread_create h=0x1001 rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x6020fe0 arg=0x110213d0 tls=0xe002000
[nvn] unimplemented nvnCommandBufferReportCounter(x0=0 x1=0x10 x2=0 x3=0x30000)
[nvn] unimplemented nvnCommandBufferSetShaderScratchMemory(x0=0 x1=0 x2=0 x3=0)
[as] AllocateSpace size=0x2000 -> 0x6029000
[sync] svc0x4 MapMemory dst=0x6029000 src=0x11024000 size=0x2000 tid=0x1f57380
[gt] pthread_create h=0x1002 rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x602afe0 arg=0x11023df8 tls=0xe003000
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"set\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] set type=6 cmd=5 data=4 special=0 handles=0/0
[ipc] resp out0=00000000 out1=0000000b @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"set\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] set type=6 cmd=2 data=12 special=0 handles=0/0
[ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=0000616a 00000000
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"set\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] set type=6 cmd=2 data=12 special=0 handles=0/0
[ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=552d6e65 00000053
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"set\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] set type=6 cmd=2 data=12 special=0 handles=0/0
[ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=0000616a 00000000
[ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0
[ipc] sm: GetServiceHandle(\"set\")
[ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000
[ipc] set type=6 cmd=2 data=12 special=0 handles=0/0
[ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=552d6e65 00000053
[svc] first #0xa pc=0x437ea64 x0=0x11023fa0 x1=0xffffffff x2=0x226dc70 x3=0x8
[gt] ExitThread tid=0xd6e49578
[gt] thread returned entry=0x432e240
[svc] first #0x18 pc=0x437eb10 x0=0x9eff69c x1=0x9eff698 x2=0x1 x3=0xffffffffffffffff
[sync] WaitSynchronization tid=0x1f57380 handle=0x9eff698 timeout=0x1
[svc] first #0x5 pc=0x437ea1c x0=0x6029000 x1=0x11024000 x2=0x2000 x3=0x2000
[sync] svc0x5 MapMemory dst=0x6029000 src=0x11024000 size=0x2000 tid=0x1f57380
[sync] WaitSynchronization tid=0x1f57380 handle=0x9eff668 timeout=0x1
[as] AllocateSpace size=0x100000 -> 0x6033000
[sync] svc0x4 MapMemory dst=0x6033000 src=0x14469000 size=0x100000 tid=0x1f57380
[as] AllocateSpace size=0x100000 -> 0x613b000
[sync] svc0x4 MapMemory dst=0x613b000 src=0x1456a000 size=0x100000 tid=0x1f57380
[gt] pthread_create h=0x1004 rc=0 entry=0x432e240
[as] AllocateSpace size=0x100000 -> 0x6243000
[sync] svc0x4 MapMemory dst=0x6243000 src=0x1466b000 size=0x100000 tid=0x1f57380
[gt] start entry=0x432e240 sp=0x623afe0 arg=0x14468d30 tls=0xe004000
[gt] pthread_create h=0x1005 rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x6342fe0 arg=0x145692e8 tls=0xe005000
[as] AllocateSpace size=0x14000 -> 0x634b000
[sync] svc0x4 MapMemory dst=0x634b000 src=0x1aaf0000 size=0x14000 tid=0x1f57380
[gt] pthread_create h=0x1006 rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x635efe0 arg=0x1aaef618 tls=0xe006000
[as] AllocateSpace size=0x1000 -> 0x6367000
[sync] svc0x4 MapMemory dst=0x6367000 src=0 size=0x1000 tid=0x1f57380
[gt] pthread_create h=0x1007 rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x6367fe0 arg=0x1ab044b0 tls=0xe007000
[as] AllocateSpace size=0x140e6 -> 0x6370000
[sync] svc0x4 MapMemory dst=0x6370000 src=0x759c9000 size=0x140e6 tid=0x1f57380
[gt] pthread_create h=0x1008 rc=0 entry=0x432e240
[as] AllocateSpace size=0x14000 -> 0x638d000
[sync] svc0x4 MapMemory dst=0x638d000 src=0x759de000 size=0x14000 tid=0x1f57380
[gt] start entry=0x432e240 sp=0x63840c6 arg=0x759c8030 tls=0xe008000
[gt] pthread_create h=0x1009 rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x63a0fe0 arg=0x759c8798 tls=0xe009000
[as] AllocateSpace size=0x14000 -> 0x63a9000
[sync] svc0x4 MapMemory dst=0x63a9000 src=0x759f3000 size=0x14000 tid=0x1f57380
[gt] pthread_create h=0x100a rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x63bcfe0 arg=0x759dd228 tls=0xe00a000
[as] AllocateSpace size=0xa000 -> 0x63c5000
[sync] svc0x4 MapMemory dst=0x63c5000 src=0x75a08000 size=0xa000 tid=0x1f57380
[gt] pthread_create h=0x100b rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x63cefe0 arg=0x759ddd28 tls=0xe00b000
[as] AllocateSpace size=0x4000 -> 0x63d7000
[sync] svc0x4 MapMemory dst=0x63d7000 src=0x96ca0000 size=0x4000 tid=0x1f57380
[gt] pthread_create h=0x100c rc=0 entry=0x432e240
[gt] start entry=0x432e240 sp=0x63dafe0 arg=0x96c9f7f8 tls=0xe00c000
[svc] first #0x34 pc=0x437ec34 x0=0x759f26a0 x1=0x2 x2=0x1 x3=0xffffffffffffffff
[svc] first #0x35 pc=0x437ec3c x0=0x759f26a0 x1=0x1 x2=0x1 x3=0xffffffff
[svc] first #0x1a pc=0x437eb2c x0=0x1 x1=0x759c8a40 x2=0x1009 x3=0x14
[svc] first #0x1b pc=0x437eb34 x0=0x759c8a40 x1=0x1 x2=0x1 x3=0x9eff400
[ipc] aoc:u type=6 cmd=3 data=32 special=1 handles=0/0
[ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=0011f000 01007ef0
[nx] guest memory fault: unlifted target addr=0 size=0 pc=0x2c8b078
[nx] regs x0=0x32208a50 x1=0x32208a50 x19=0x32208a50 x20=0 x21=0x1 x22=0x32208a5c lr=0x2c4c8c8
[nx] x21 obj=0x1 vtable=0x130000000003bebf vt+0x60=0
[nx]   frame[0] fp=0x63bce50 ret=0x2c4c8c8
[nx]   frame[1] fp=0x63bce70 ret=0x2c4aed8
[nx]   frame[2] fp=0x63bcf30 ret=0x226db78
[nx]   frame[3] fp=0x63bcf60 ret=0x226cf74
[nx]   frame[4] fp=0x63bcf80 ret=0x4329e88
[nx]   frame[5] fp=0x63bcfb0 ret=0x432e294
[nx]   frame[6] fp=0x63bcfd0 ret=0
ABORT: native code called abort()
Aborted(native code called abort())
worker: onmessage() captured an uncaught exception: RuntimeError: Aborted(native code called abort())
RuntimeError: Aborted(native code called abort())
    at abort (http://127.0.0.1:8080/build/wasm/botw_main.js:689:9)
    at __abort_js (http://127.0.0.1:8080/build/wasm/botw_main.js:4498:24)
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[831018]:0x237a63bf
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[830815]:0x23796c4d
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[830813]:0x23796732
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[611326]:0x17641171
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[502048]:0x13a43d92
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[248937]:0xb778692
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[350118]:0xe8c11ee
    at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[350118]:0xe8c1304
Pthread 0x01f57380 sent an error! http://127.0.0.1:8080/build/wasm/botw_main.js:689: Uncaught RuntimeError: Aborted(native code called abort())"
```

# Page snapshot

```yaml
- generic [active] [ref=e1]:
  - heading "NxWeb — Breath of the Wild bring-up" [level=1] [ref=e2]
  - generic [ref=e3]: "WORKER ERROR: Uncaught RuntimeError: Aborted(native code called abort())"
  - generic [ref=e4]: "phase: instantiated [boot] data=/data [ipc] server ready (sm:) [romfs] index: 41052 files, 2782154 bytes [loader] unresolved import __rel_dyn_end -> stub 0x9000000 [loader] unresolved import __rel_dyn_start -> stub 0x9000010 [loader] unresolved import __rel_plt_end -> stub 0x9000020 [loader] unresolved import __rel_plt_start -> stub 0x9000030 [loader] unresolved import glslcCompile -> stub 0x9000040 [loader] unresolved import glslcCompilePreSpecialized -> stub 0x9000050 [loader] unresolved import glslcCompileSpecialized -> stub 0x9000060 [loader] unresolved import glslcFinalize -> stub 0x9000070 [loader] unresolved import glslcGetDefaultOptions -> stub 0x9000080 [loader] unresolved import glslcGetVersion -> stub 0x9000090 [loader] unresolved import glslcInitialize -> stub 0x90000a0 [loader] unresolved import glslcSetAllocator -> stub 0x90000b0 [loader] unresolved import __rel_dyn_end -> stub 0x9000000 [loader] unresolved import __rel_dyn_start -> stub 0x9000010 [loader] unresolved import __rel_plt_end -> stub 0x9000020 [loader] unresolved import __rel_plt_start -> stub 0x9000030 [loader] unresolved import __rel_dyn_end -> stub 0x9000000 [loader] unresolved import __rel_dyn_start -> stub 0x9000010 [loader] unresolved import __rel_plt_end -> stub 0x9000020 [loader] unresolved import __rel_plt_start -> stub 0x9000030 [loader] entry _ZN2nn4init5StartEmmPFvvES2_ at 0x4296c50; relocated 262781 (cross 7953), unresolved 22 [loader] main base=0x01000000 size=0x2e0e988 text_end=0x2129ba4 syms=480 relocs=211961 (cross 1402, unresolved 12) [loader] subsdk0 base=0x05000000 size=0x79d498 text_end=0x3732b0 syms=11520 relocs=19175 (cross 6541, unresolved 4) [loader] sdk base=0x04000000 size=0xd4fdc0 text_end=0x52d880 syms=25091 relocs=31667 (cross 10, unresolved 6) [boot] entering _ZN2nn4init5StartEmmPFvvES2_ at 0x4296c50 sp=0x9f00000 [svc] first #0x29 pc=0x437ebc0 x0=0x9effe90 x1=0xb x2=0 x3=0x2 [svc] first #0x6 pc=0x437ea28 x0=0x9effe48 x1=0x9effe78 x2=0x9effe90 x3=0x4000 [sync] QueryMemory stack addr=0x9effe90 state=0 base=0x6000000 size=0x3f00000 [svc] first #0xc pc=0x437ea78 x0=0x9effe7c x1=0x1 x2=0x9effe78 x3=0x4000 [svc] first #0x25 pc=0x437eb90 x0=0x9effe40 x1=0x1 x2=0x1c0 x3=0x6000000 [hle] unresolved stub called: 0x90000c0 (pc=0x452472c) [init] sdk: 106 entries at 0x4c13648 [init] sdk[0] -> 0x4004ad0 [init] sdk[1] -> 0x4004bf0 [init] sdk[2] -> 0x4004c40 [init] sdk[3] -> 0x4004d00 [init] sdk[4] -> 0x4012420 [svc] first #0x1d pc=0x437eb44 x0=0x4bee55c x1=0xffffffff x2=0x4490d48 x3=0x7 [init] subsdk0: 44 entries at 0x5600338 [init] subsdk0[0] -> 0x5000570 [init] subsdk0[1] -> 0x5000ec0 [init] subsdk0[2] -> 0x5001020 [init] subsdk0[3] -> 0x50015b0 [init] subsdk0[4] -> 0x5003020 [ipc] ConnectToNamedPort(\"sm:\") [ipc] sm: type=6 cmd=0 data=12 special=1 handles=0/0 [ipc] sm: Initialize [ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"lm\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] lm type=6 cmd=0 data=12 special=1 handles=0/0 [ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [svc] first #0x2c pc=0x437ebdc x0=0xf0000000 x1=0x1000 x2=0x10000000 x3=0 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"aoc:u\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [svc] first #0x1 pc=0x437e9f0 x0=0x9efff68 x1=0xc3000000 x2=0xc3000000 x3=0x8 [init] main: 1009 entries at 0x3c87de0 [init] main[0] -> 0x1012890 [init] main[1] -> 0x1012b60 [init] main[2] -> 0x1012d50 [init] main[3] -> 0x1012d90 [init] main[4] -> 0x1012de0 [boot] nnMain reached (guest pc=0x451ee4c) [svc] first #0xd pc=0x437ea8c x0=0x1 x1=0x2c x2=0x10 x3=0 [svc] first #0xf pc=0x437eab4 x0=0x1 x1=0xffffffff x2=0x1 x3=0x1 [svc] first #0x10 pc=0x437eabc x0=0x4ca5bb8 x1=0xc000310 x2=0x1 x3=0x1 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"nvdrv\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] nvdrv type=6 cmd=3 data=8 special=0 handles=2/0 [ipc] nvdrv cmd 3 type 6 data 8 (generic success) [ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] nvdrv type=7 cmd=4 data=12 special=0 handles=0/0 [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] nvdrv type=6 cmd=8 data=12 special=1 handles=0/0 [ipc] nvdrv cmd 8 type 6 data 12 (generic success) [ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] nvdrv type=6 cmd=13 data=16 special=0 handles=0/0 [ipc] nvdrv cmd 13 type 6 data 16 (generic success) [ipc] resp out0=00000000 out1=0000000a @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [nvn] proc nvnDeviceInitialize [nvn] proc nvnDeviceGetProcAddress [nvn] proc nvnDeviceBuilderSetDefaults [nvn] proc nvnDeviceBuilderSetFlags [nvn] proc nvnDeviceBuilderGetFlags [nvn] proc nvnDeviceFinalize [nvn] proc nvnDeviceSetDebugLabel [nvn] proc nvnDeviceGetInteger [nvn] proc nvnDeviceGetCurrentTimestampInNanoseconds [nvn] proc nvnDeviceSetIntermediateShaderCache [nvn] proc nvnDeviceGetTextureHandle [nvn] proc nvnDeviceGetTexelFetchHandle [nvn] proc nvnDeviceGetImageHandle [nvn] proc nvnDeviceInstallDebugCallback [nvn] proc nvnDeviceGenerateDebugDomainId [nvn] proc nvnDeviceSetWindowOriginMode [nvn] proc nvnDeviceSetDepthMode [nvn] proc nvnDeviceRegisterFastClearColor [nvn] proc nvnDeviceRegisterFastClearColori [nvn] proc nvnDeviceRegisterFastClearColorui [nvn] proc nvnDeviceRegisterFastClearDepth [nvn] proc nvnDeviceGetWindowOriginMode [nvn] proc nvnDeviceGetDepthMode [nvn] proc nvnDeviceGetTimestampInNanoseconds [nvn] proc nvnDeviceApplyDeferredFinalizes [nvn] proc nvnDeviceFinalizeCommandHandle [nvn] proc nvnDeviceWalkDebugDatabase [nvn] proc nvnDeviceGetSeparateTextureHandle [nvn] proc nvnDeviceGetSeparateSamplerHandle [nvn] proc nvnDeviceIsExternalDebuggerAttached [nvn] proc nvnQueueGetError [nvn] proc nvnQueueGetTotalCommandMemoryUsed [nvn] proc nvnQueueGetTotalControlMemoryUsed [nvn] proc nvnQueueGetTotalComputeMemoryUsed [nvn] proc nvnQueueResetMemoryUsageCounts [nvn] proc nvnQueueBuilderSetDevice [nvn] proc nvnQueueBuilderSetDefaults [nvn] proc nvnQueueBuilderSetFlags [nvn] proc nvnQueueBuilderSetCommandMemorySize [nvn] proc nvnQueueBuilderSetComputeMemorySize [nvn] proc nvnQueueBuilderSetControlMemorySize [nvn] proc nvnQueueBuilderGetQueueMemorySize [nvn] proc nvnQueueBuilderSetQueueMemory [nvn] proc nvnQueueBuilderSetCommandFlushThreshold [nvn] proc nvnQueueBuilderSetQueuePriority [nvn] proc nvnQueueBuilderGetQueuePriority [nvn] proc nvnQueueBuilderGetDevice [nvn] proc nvnQueueBuilderGetFlags [nvn] proc nvnQueueBuilderGetCommandMemorySize [nvn] proc nvnQueueBuilderGetComputeMemorySize [nvn] proc nvnQueueBuilderGetControlMemorySize [nvn] proc nvnQueueBuilderGetCommandFlushThreshold [nvn] proc nvnQueueBuilderGetMemorySize [nvn] proc nvnQueueBuilderGetMemory [nvn] proc nvnQueueInitialize [nvn] proc nvnQueueFinalize [nvn] proc nvnQueueSetDebugLabel [nvn] proc nvnQueueSubmitCommands [nvn] proc nvnQueueFlush [nvn] proc nvnQueueFinish [nvn] proc nvnQueuePresentTexture [nvn] proc nvnQueueAcquireTexture [nvn] proc nvnWindowBuilderSetDevice [nvn] proc nvnWindowBuilderSetDefaults [nvn] proc nvnWindowBuilderSetNativeWindow [nvn] proc nvnWindowBuilderSetTextures [nvn] proc nvnWindowBuilderSetPresentInterval [nvn] proc nvnWindowBuilderSetNumActiveTextures [nvn] proc nvnWindowBuilderGetDevice [nvn] proc nvnWindowBuilderGetNumTextures [nvn] proc nvnWindowBuilderGetTexture [nvn] proc nvnWindowBuilderGetNativeWindow [nvn] proc nvnWindowBuilderGetPresentInterval [nvn] proc nvnWindowBuilderGetNumActiveTextures [nvn] proc nvnWindowInitialize [nvn] proc nvnWindowFinalize [nvn] proc nvnWindowSetDebugLabel [nvn] proc nvnWindowAcquireTexture [nvn] proc nvnWindowGetNativeWindow [nvn] proc nvnWindowGetPresentInterval [nvn] proc nvnWindowSetPresentInterval [nvn] proc nvnWindowSetCrop [nvn] proc nvnWindowGetCrop [nvn] proc nvnWindowSetNumActiveTextures [nvn] proc nvnWindowGetNumActiveTextures [nvn] proc nvnWindowGetNumTextures [nvn] proc nvnProgramInitialize [nvn] proc nvnProgramFinalize [nvn] proc nvnProgramSetDebugLabel [nvn] proc nvnProgramSetShaders [nvn] proc nvnProgramSetShadersExt [nvn] proc nvnProgramSetSampleShading [nvn] proc nvnMemoryPoolBuilderSetDevice [nvn] proc nvnMemoryPoolBuilderSetDefaults [nvn] proc nvnMemoryPoolBuilderSetStorage [nvn] proc nvnMemoryPoolBuilderSetFlags [nvn] proc nvnMemoryPoolBuilderGetDevice [nvn] proc nvnMemoryPoolBuilderGetMemory [nvn] proc nvnMemoryPoolBuilderGetSize [nvn] proc nvnMemoryPoolBuilderGetFlags [nvn] proc nvnMemoryPoolInitialize [nvn] proc nvnMemoryPoolSetDebugLabel [nvn] proc nvnMemoryPoolFinalize [nvn] proc nvnMemoryPoolMap [nvn] proc nvnMemoryPoolFlushMappedRange [nvn] proc nvnMemoryPoolInvalidateMappedRange [nvn] proc nvnMemoryPoolGetBufferAddress [nvn] proc nvnMemoryPoolMapVirtual [nvn] proc nvnMemoryPoolGetSize [nvn] proc nvnMemoryPoolGetFlags [nvn] proc nvnTexturePoolInitialize [nvn] proc nvnTexturePoolSetDebugLabel [nvn] proc nvnTexturePoolFinalize [nvn] proc nvnTexturePoolRegisterTexture [nvn] proc nvnTexturePoolRegisterImage [nvn] proc nvnTexturePoolGetMemoryPool [nvn] proc nvnTexturePoolGetMemoryOffset [nvn] proc nvnTexturePoolGetSize [nvn] proc nvnSamplerPoolInitialize [nvn] proc nvnSamplerPoolSetDebugLabel [nvn] proc nvnSamplerPoolFinalize [nvn] proc nvnSamplerPoolRegisterSampler [nvn] proc nvnSamplerPoolRegisterSamplerBuilder [nvn] proc nvnSamplerPoolGetMemoryPool [nvn] proc nvnSamplerPoolGetMemoryOffset [nvn] proc nvnSamplerPoolGetSize [nvn] proc nvnBufferBuilderSetDevice [nvn] proc nvnBufferBuilderSetDefaults [nvn] proc nvnBufferBuilderSetStorage [nvn] proc nvnBufferBuilderGetDevice [nvn] proc nvnBufferBuilderGetMemoryPool [nvn] proc nvnBufferBuilderGetMemoryOffset [nvn] proc nvnBufferBuilderGetSize [nvn] proc nvnBufferInitialize [nvn] proc nvnBufferSetDebugLabel [nvn] proc nvnBufferFinalize [nvn] proc nvnBufferMap [nvn] proc nvnBufferGetAddress [nvn] proc nvnBufferFlushMappedRange [nvn] proc nvnBufferInvalidateMappedRange [nvn] proc nvnBufferGetMemoryPool [nvn] proc nvnBufferGetMemoryOffset [nvn] proc nvnBufferGetSize [nvn] proc nvnBufferGetDebugID [nvn] proc nvnTextureBuilderSetDevice [nvn] proc nvnTextureBuilderSetDefaults [nvn] proc nvnTextureBuilderSetFlags [nvn] proc nvnTextureBuilderSetTarget [nvn] proc nvnTextureBuilderSetWidth [nvn] proc nvnTextureBuilderSetHeight [nvn] proc nvnTextureBuilderSetDepth [nvn] proc nvnTextureBuilderSetSize1D [nvn] proc nvnTextureBuilderSetSize2D [nvn] proc nvnTextureBuilderSetSize3D [nvn] proc nvnTextureBuilderSetLevels [nvn] proc nvnTextureBuilderSetFormat [nvn] proc nvnTextureBuilderSetSamples [nvn] proc nvnTextureBuilderSetSwizzle [nvn] proc nvnTextureBuilderSetDepthStencilMode [nvn] proc nvnTextureBuilderGetStorageSize [nvn] proc nvnTextureBuilderGetStorageAlignment [nvn] proc nvnTextureBuilderSetStorage [nvn] proc nvnTextureBuilderSetPackagedTextureData [nvn] proc nvnTextureBuilderSetPackagedTextureLayout [nvn] proc nvnTextureBuilderSetStride [nvn] proc nvnTextureBuilderSetGLTextureName [nvn] proc nvnTextureBuilderGetStorageClass [nvn] proc nvnTextureBuilderGetDevice [nvn] proc nvnTextureBuilderGetFlags [nvn] proc nvnTextureBuilderGetTarget [nvn] proc nvnTextureBuilderGetWidth [nvn] proc nvnTextureBuilderGetHeight [nvn] proc nvnTextureBuilderGetDepth [nvn] proc nvnTextureBuilderGetLevels [nvn] proc nvnTextureBuilderGetFormat [nvn] proc nvnTextureBuilderGetSamples [nvn] proc nvnTextureBuilderGetSwizzle [nvn] proc nvnTextureBuilderGetDepthStencilMode [nvn] proc nvnTextureBuilderGetPackagedTextureData [nvn] proc nvnTextureBuilderGetPackagedTextureLayout [nvn] proc nvnTextureBuilderGetStride [nvn] proc nvnTextureBuilderGetSparseTileLayout [nvn] proc nvnTextureBuilderGetGLTextureName [nvn] proc nvnTextureBuilderGetZCullStorageSize [nvn] proc nvnTextureBuilderGetMemoryPool [nvn] proc nvnTextureBuilderGetMemoryOffset [nvn] proc nvnTextureBuilderGetRawStorageClass [nvn] proc nvnTextureViewSetDefaults [nvn] proc nvnTextureViewSetLevels [nvn] proc nvnTextureViewSetLayers [nvn] proc nvnTextureViewSetFormat [nvn] proc nvnTextureViewSetSwizzle [nvn] proc nvnTextureViewSetDepthStencilMode [nvn] proc nvnTextureViewSetTarget [nvn] proc nvnTextureViewGetLevels [nvn] proc nvnTextureViewGetLayers [nvn] proc nvnTextureViewGetFormat [nvn] proc nvnTextureViewGetSwizzle [nvn] proc nvnTextureViewGetDepthStencilMode [nvn] proc nvnTextureViewGetTarget [nvn] proc nvnTextureViewCompare [nvn] proc nvnTextureInitialize [nvn] proc nvnTextureGetZCullStorageSize [nvn] proc nvnTextureFinalize [nvn] proc nvnTextureSetDebugLabel [nvn] proc nvnTextureGetStorageClass [nvn] proc nvnTextureGetViewOffset [nvn] proc nvnTextureGetFlags [nvn] proc nvnTextureGetTarget [nvn] proc nvnTextureGetWidth [nvn] proc nvnTextureGetHeight [nvn] proc nvnTextureGetDepth [nvn] proc nvnTextureGetLevels [nvn] proc nvnTextureGetFormat [nvn] proc nvnTextureGetSamples [nvn] proc nvnTextureGetSwizzle [nvn] proc nvnTextureGetDepthStencilMode [nvn] proc nvnTextureGetStride [nvn] proc nvnTextureGetTextureAddress [nvn] proc nvnTextureGetSparseTileLayout [nvn] proc nvnTextureWriteTexels [nvn] proc nvnTextureWriteTexelsStrided [nvn] proc nvnTextureReadTexels [nvn] proc nvnTextureReadTexelsStrided [nvn] proc nvnTextureFlushTexels [nvn] proc nvnTextureInvalidateTexels [nvn] proc nvnTextureGetMemoryPool [nvn] proc nvnTextureGetMemoryOffset [nvn] proc nvnTextureGetStorageSize [nvn] proc nvnTextureCompare [nvn] proc nvnTextureGetDebugID [nvn] proc nvnTextureGetRawStorageClass [nvn] proc nvnSamplerBuilderSetDevice [nvn] proc nvnSamplerBuilderSetDefaults [nvn] proc nvnSamplerBuilderSetMinMagFilter [nvn] proc nvnSamplerBuilderSetWrapMode [nvn] proc nvnSamplerBuilderSetLodClamp [nvn] proc nvnSamplerBuilderSetLodBias [nvn] proc nvnSamplerBuilderSetCompare [nvn] proc nvnSamplerBuilderSetBorderColor [nvn] proc nvnSamplerBuilderSetBorderColori [nvn] proc nvnSamplerBuilderSetBorderColorui [nvn] proc nvnSamplerBuilderSetMaxAnisotropy [nvn] proc nvnSamplerBuilderSetReductionFilter [nvn] proc nvnSamplerBuilderSetLodSnap [nvn] proc nvnSamplerBuilderGetDevice [nvn] proc nvnSamplerBuilderGetMinMagFilter [nvn] proc nvnSamplerBuilderGetWrapMode [nvn] proc nvnSamplerBuilderGetLodClamp [nvn] proc nvnSamplerBuilderGetLodBias [nvn] proc nvnSamplerBuilderGetCompare [nvn] proc nvnSamplerBuilderGetBorderColor [nvn] proc nvnSamplerBuilderGetBorderColori [nvn] proc nvnSamplerBuilderGetBorderColorui [nvn] proc nvnSamplerBuilderGetMaxAnisotropy [nvn] proc nvnSamplerBuilderGetReductionFilter [nvn] proc nvnSamplerBuilderGetLodSnap [nvn] proc nvnSamplerInitialize [nvn] proc nvnSamplerFinalize [nvn] proc nvnSamplerSetDebugLabel [nvn] proc nvnSamplerGetMinMagFilter [nvn] proc nvnSamplerGetWrapMode [nvn] proc nvnSamplerGetLodClamp [nvn] proc nvnSamplerGetLodBias [nvn] proc nvnSamplerGetCompare [nvn] proc nvnSamplerGetBorderColor [nvn] proc nvnSamplerGetBorderColori [nvn] proc nvnSamplerGetBorderColorui [nvn] proc nvnSamplerGetMaxAnisotropy [nvn] proc nvnSamplerGetReductionFilter [nvn] proc nvnSamplerCompare [nvn] proc nvnSamplerGetDebugID [nvn] proc nvnBlendStateSetDefaults [nvn] proc nvnBlendStateSetBlendTarget [nvn] proc nvnBlendStateSetBlendFunc [nvn] proc nvnBlendStateSetBlendEquation [nvn] proc nvnBlendStateSetAdvancedMode [nvn] proc nvnBlendStateSetAdvancedOverlap [nvn] proc nvnBlendStateSetAdvancedPremultipliedSrc [nvn] proc nvnBlendStateSetAdvancedNormalizedDst [nvn] proc nvnBlendStateGetBlendTarget [nvn] proc nvnBlendStateGetBlendFunc [nvn] proc nvnBlendStateGetBlendEquation [nvn] proc nvnBlendStateGetAdvancedMode [nvn] proc nvnBlendStateGetAdvancedOverlap [nvn] proc nvnBlendStateGetAdvancedPremultipliedSrc [nvn] proc nvnBlendStateGetAdvancedNormalizedDst [nvn] proc nvnColorStateSetDefaults [nvn] proc nvnColorStateSetBlendEnable [nvn] proc nvnColorStateSetLogicOp [nvn] proc nvnColorStateSetAlphaTest [nvn] proc nvnColorStateGetBlendEnable [nvn] proc nvnColorStateGetLogicOp [nvn] proc nvnColorStateGetAlphaTest [nvn] proc nvnChannelMaskStateSetDefaults [nvn] proc nvnChannelMaskStateSetChannelMask [nvn] proc nvnChannelMaskStateGetChannelMask [nvn] proc nvnMultisampleStateSetDefaults [nvn] proc nvnMultisampleStateSetMultisampleEnable [nvn] proc nvnMultisampleStateSetSamples [nvn] proc nvnMultisampleStateSetAlphaToCoverageEnable [nvn] proc nvnMultisampleStateSetAlphaToCoverageDither [nvn] proc nvnMultisampleStateGetMultisampleEnable [nvn] proc nvnMultisampleStateGetSamples [nvn] proc nvnMultisampleStateGetAlphaToCoverageEnable [nvn] proc nvnMultisampleStateGetAlphaToCoverageDither [nvn] proc nvnMultisampleStateSetRasterSamples [nvn] proc nvnMultisampleStateGetRasterSamples [nvn] proc nvnMultisampleStateSetCoverageModulationMode [nvn] proc nvnMultisampleStateGetCoverageModulationMode [nvn] proc nvnMultisampleStateSetCoverageToColorEnable [nvn] proc nvnMultisampleStateGetCoverageToColorEnable [nvn] proc nvnMultisampleStateSetCoverageToColorOutput [nvn] proc nvnMultisampleStateGetCoverageToColorOutput [nvn] proc nvnMultisampleStateSetSampleLocationsEnable [nvn] proc nvnMultisampleStateGetSampleLocationsEnable [nvn] proc nvnMultisampleStateGetSampleLocationsGrid [nvn] proc nvnMultisampleStateSetSampleLocationsGridEnable [nvn] proc nvnMultisampleStateGetSampleLocationsGridEnable [nvn] proc nvnMultisampleStateSetSampleLocations [nvn] proc nvnPolygonStateSetDefaults [nvn] proc nvnPolygonStateSetCullFace [nvn] proc nvnPolygonStateSetFrontFace [nvn] proc nvnPolygonStateSetPolygonMode [nvn] proc nvnPolygonStateSetPolygonOffsetEnables [nvn] proc nvnPolygonStateGetCullFace [nvn] proc nvnPolygonStateGetFrontFace [nvn] proc nvnPolygonStateGetPolygonMode [nvn] proc nvnPolygonStateGetPolygonOffsetEnables [nvn] proc nvnDepthStencilStateSetDefaults [nvn] proc nvnDepthStencilStateSetDepthTestEnable [nvn] proc nvnDepthStencilStateSetDepthWriteEnable [nvn] proc nvnDepthStencilStateSetDepthFunc [nvn] proc nvnDepthStencilStateSetStencilTestEnable [nvn] proc nvnDepthStencilStateSetStencilFunc [nvn] proc nvnDepthStencilStateSetStencilOp [nvn] proc nvnDepthStencilStateGetDepthTestEnable [nvn] proc nvnDepthStencilStateGetDepthWriteEnable [nvn] proc nvnDepthStencilStateGetDepthFunc [nvn] proc nvnDepthStencilStateGetStencilTestEnable [nvn] proc nvnDepthStencilStateGetStencilFunc [nvn] proc nvnDepthStencilStateGetStencilOp [nvn] proc nvnVertexAttribStateSetDefaults [nvn] proc nvnVertexAttribStateSetFormat [nvn] proc nvnVertexAttribStateSetStreamIndex [nvn] proc nvnVertexAttribStateGetFormat [nvn] proc nvnVertexAttribStateGetStreamIndex [nvn] proc nvnVertexStreamStateSetDefaults [nvn] proc nvnVertexStreamStateSetStride [nvn] proc nvnVertexStreamStateSetDivisor [nvn] proc nvnVertexStreamStateGetStride [nvn] proc nvnVertexStreamStateGetDivisor [nvn] proc nvnCommandBufferInitialize [nvn] proc nvnCommandBufferFinalize [nvn] proc nvnCommandBufferSetDebugLabel [nvn] proc nvnCommandBufferSetMemoryCallback [nvn] proc nvnCommandBufferSetMemoryCallbackData [nvn] proc nvnCommandBufferSetCommandMemoryCallbackEnabled [nvn] proc nvnCommandBufferAddCommandMemory [nvn] proc nvnCommandBufferAddControlMemory [nvn] proc nvnCommandBufferGetCommandMemorySize [nvn] proc nvnCommandBufferGetCommandMemoryUsed [nvn] proc nvnCommandBufferGetCommandMemoryFree [nvn] proc nvnCommandBufferGetControlMemorySize [nvn] proc nvnCommandBufferGetControlMemoryUsed [nvn] proc nvnCommandBufferGetControlMemoryFree [nvn] proc nvnCommandBufferBeginRecording [nvn] proc nvnCommandBufferEndRecording [nvn] proc nvnCommandBufferCallCommands [nvn] proc nvnCommandBufferCopyCommands [nvn] proc nvnCommandBufferBindBlendState [nvn] proc nvnCommandBufferBindChannelMaskState [nvn] proc nvnCommandBufferBindColorState [nvn] proc nvnCommandBufferBindMultisampleState [nvn] proc nvnCommandBufferBindPolygonState [nvn] proc nvnCommandBufferBindDepthStencilState [nvn] proc nvnCommandBufferBindVertexAttribState [nvn] proc nvnCommandBufferBindVertexStreamState [nvn] proc nvnCommandBufferBindProgram [nvn] proc nvnCommandBufferBindVertexBuffer [nvn] proc nvnCommandBufferBindVertexBuffers [nvn] proc nvnCommandBufferBindUniformBuffer [nvn] proc nvnCommandBufferBindUniformBuffers [nvn] proc nvnCommandBufferBindTransformFeedbackBuffer [nvn] proc nvnCommandBufferBindTransformFeedbackBuffers [nvn] proc nvnCommandBufferBindStorageBuffer [nvn] proc nvnCommandBufferBindStorageBuffers [nvn] proc nvnCommandBufferBindTexture [nvn] proc nvnCommandBufferBindTextures [nvn] proc nvnCommandBufferBindImage [nvn] proc nvnCommandBufferBindImages [nvn] proc nvnCommandBufferSetPatchSize [nvn] proc nvnCommandBufferSetInnerTessellationLevels [nvn] proc nvnCommandBufferSetOuterTessellationLevels [nvn] proc nvnCommandBufferSetPrimitiveRestart [nvn] proc nvnCommandBufferBeginTransformFeedback [nvn] proc nvnCommandBufferEndTransformFeedback [nvn] proc nvnCommandBufferPauseTransformFeedback [nvn] proc nvnCommandBufferResumeTransformFeedback [nvn] proc nvnCommandBufferDrawTransformFeedback [nvn] proc nvnCommandBufferDrawArrays [nvn] proc nvnCommandBufferDrawElements [nvn] proc nvnCommandBufferDrawElementsBaseVertex [nvn] proc nvnCommandBufferDrawArraysInstanced [nvn] proc nvnCommandBufferDrawElementsInstanced [nvn] proc nvnCommandBufferDrawArraysIndirect [nvn] proc nvnCommandBufferDrawElementsIndirect [nvn] proc nvnCommandBufferMultiDrawArraysIndirectCount [nvn] proc nvnCommandBufferMultiDrawElementsIndirectCount [nvn] proc nvnCommandBufferClearColor [nvn] proc nvnCommandBufferClearColori [nvn] proc nvnCommandBufferClearColorui [nvn] proc nvnCommandBufferClearDepthStencil [nvn] proc nvnCommandBufferDispatchCompute [nvn] proc nvnCommandBufferDispatchComputeIndirect [nvn] proc nvnCommandBufferSetViewport [nvn] proc nvnCommandBufferSetViewports [nvn] proc nvnCommandBufferSetViewportSwizzles [nvn] proc nvnCommandBufferSetScissor [nvn] proc nvnCommandBufferSetScissors [nvn] proc nvnCommandBufferSetDepthRange [nvn] proc nvnCommandBufferSetDepthBounds [nvn] proc nvnCommandBufferSetDepthRanges [nvn] proc nvnCommandBufferSetTiledCacheAction [nvn] proc nvnCommandBufferSetTiledCacheTileSize [nvn] proc nvnCommandBufferBindSeparateTexture [nvn] proc nvnCommandBufferBindSeparateSampler [nvn] proc nvnCommandBufferBindSeparateTextures [nvn] proc nvnCommandBufferBindSeparateSamplers [nvn] proc nvnCommandBufferSetStencilValueMask [nvn] proc nvnCommandBufferSetStencilMask [nvn] proc nvnCommandBufferSetStencilRef [nvn] proc nvnCommandBufferSetBlendColor [nvn] proc nvnCommandBufferSetPointSize [nvn] proc nvnCommandBufferSetLineWidth [nvn] proc nvnCommandBufferSetPolygonOffsetClamp [nvn] proc nvnCommandBufferSetAlphaRef [nvn] proc nvnCommandBufferSetSampleMask [nvn] proc nvnCommandBufferSetRasterizerDiscard [nvn] proc nvnCommandBufferSetDepthClamp [nvn] proc nvnCommandBufferSetConservativeRasterEnable [nvn] proc nvnCommandBufferSetConservativeRasterDilate [nvn] proc nvnCommandBufferSetSubpixelPrecisionBias [nvn] proc nvnCommandBufferCopyBufferToTexture [nvn] proc nvnCommandBufferCopyTextureToBuffer [nvn] proc nvnCommandBufferCopyTextureToTexture [nvn] proc nvnCommandBufferCopyBufferToBuffer [nvn] proc nvnCommandBufferClearBuffer [nvn] proc nvnCommandBufferClearTexture [nvn] proc nvnCommandBufferClearTexturei [nvn] proc nvnCommandBufferClearTextureui [nvn] proc nvnCommandBufferUpdateUniformBuffer [nvn] proc nvnCommandBufferReportCounter [nvn] proc nvnCommandBufferResetCounter [nvn] proc nvnCommandBufferReportValue [nvn] proc nvnCommandBufferSetRenderEnable [nvn] proc nvnCommandBufferSetRenderEnableConditional [nvn] proc nvnCommandBufferSetRenderTargets [nvn] proc nvnCommandBufferDiscardColor [nvn] proc nvnCommandBufferDiscardDepthStencil [nvn] proc nvnCommandBufferDownsample [nvn] proc nvnCommandBufferTiledDownsample [nvn] proc nvnCommandBufferDownsampleTextureView [nvn] proc nvnCommandBufferTiledDownsampleTextureView [nvn] proc nvnCommandBufferBarrier [nvn] proc nvnCommandBufferWaitSync [nvn] proc nvnCommandBufferFenceSync [nvn] proc nvnCommandBufferSetTexturePool [nvn] proc nvnCommandBufferSetSamplerPool [nvn] proc nvnCommandBufferSetShaderScratchMemory [nvn] proc nvnCommandBufferSaveZCullData [nvn] proc nvnCommandBufferRestoreZCullData [nvn] proc nvnCommandBufferSetCopyRowStride [nvn] proc nvnCommandBufferSetCopyImageStride [nvn] proc nvnCommandBufferGetCopyRowStride [nvn] proc nvnCommandBufferGetCopyImageStride [nvn] proc nvnCommandBufferDrawTexture [nvn] proc nvnProgramSetSubroutineLinkage [nvn] proc nvnCommandBufferSetProgramSubroutines [nvn] proc nvnCommandBufferBindCoverageModulationTable [nvn] proc nvnCommandBufferResolveDepthBuffer [nvn] proc nvnCommandBufferSetColorReductionEnable [nvn] proc nvnCommandBufferSetColorReductionThresholds [nvn] proc nvnCommandBufferPushDebugGroupStatic [nvn] proc nvnCommandBufferPushDebugGroupDynamic [nvn] proc nvnCommandBufferPushDebugGroup [nvn] proc nvnCommandBufferPopDebugGroup [nvn] proc nvnCommandBufferPopDebugGroupId [nvn] proc nvnCommandBufferInsertDebugMarkerStatic [nvn] proc nvnCommandBufferInsertDebugMarkerDynamic [nvn] proc nvnCommandBufferInsertDebugMarker [nvn] proc nvnCommandBufferGetMemoryCallback [nvn] proc nvnCommandBufferGetMemoryCallbackData [nvn] proc nvnCommandBufferIsRecording [nvn] proc nvnSyncInitialize [nvn] proc nvnSyncFinalize [nvn] proc nvnSyncSetDebugLabel [nvn] proc nvnQueueFenceSync [nvn] proc nvnSyncWait [nvn] proc nvnQueueWaitSync [nvn] proc nvnSyncInitializeFromFencedGLSync [nvn] proc nvnSyncCreateGLSync [nvn] proc nvnEventBuilderSetDefaults [nvn] proc nvnEventBuilderSetStorage [nvn] proc nvnEventBuilderGetStorage [nvn] proc nvnEventInitialize [nvn] proc nvnEventFinalize [nvn] proc nvnEventGetValue [nvn] proc nvnEventSignal [nvn] proc nvnCommandBufferWaitEvent [nvn] proc nvnCommandBufferSignalEvent [nvn] proc nvnCommandBufferSetStencilCullCriteria [as] AllocateSpace size=0x10000 -> 0x6008000 [svc] first #0x4 pc=0x437ea14 x0=0x6008000 x1=0x11006000 x2=0x10000 x3=0x10000 [sync] svc0x4 MapMemory dst=0x6008000 src=0x11006000 size=0x10000 tid=0x1f57380 [svc] first #0x8 pc=0x437ea48 x0=0x9effb58 x1=0x432e240 x2=0x11016020 x3=0x6017fe0 [svc] first #0x9 pc=0x437ea5c x0=0x1000 x1=0x11016020 x2=0x8 x3=0x6017fe0 [gt] pthread_create h=0x1000 rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x6017fe0 arg=0x11016020 tls=0xe001000 [svc] first #0x1c pc=0x437eb3c x0=0x11005d08 x1=0x11005d10 x2=0x1000 x3=0xffffffffffffffff [svc] first #0xb pc=0x437ea6c x0=0x989680 x1=0x2ee00 x2=0x1 x3=0x110183a0 [as] AllocateSpace size=0x1000 -> 0x6020000 [sync] svc0x4 MapMemory dst=0x6020000 src=0x11022000 size=0x1000 tid=0xd6c44418 [gt] pthread_create h=0x1001 rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x6020fe0 arg=0x110213d0 tls=0xe002000 [nvn] unimplemented nvnCommandBufferReportCounter(x0=0 x1=0x10 x2=0 x3=0x30000) [nvn] unimplemented nvnCommandBufferSetShaderScratchMemory(x0=0 x1=0 x2=0 x3=0) [as] AllocateSpace size=0x2000 -> 0x6029000 [sync] svc0x4 MapMemory dst=0x6029000 src=0x11024000 size=0x2000 tid=0x1f57380 [gt] pthread_create h=0x1002 rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x602afe0 arg=0x11023df8 tls=0xe003000 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"set\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] set type=6 cmd=5 data=4 special=0 handles=0/0 [ipc] resp out0=00000000 out1=0000000b @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"set\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] set type=6 cmd=2 data=12 special=0 handles=0/0 [ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=0000616a 00000000 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"set\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] set type=6 cmd=2 data=12 special=0 handles=0/0 [ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=552d6e65 00000053 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"set\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] set type=6 cmd=2 data=12 special=0 handles=0/0 [ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=0000616a 00000000 [ipc] sm: type=6 cmd=1 data=16 special=0 handles=0/0 [ipc] sm: GetServiceHandle(\"set\") [ipc] resp out0=00000000 out1=80000008 @10=4f434653 00000000 00000000 00000000 @20=00000000 00000000 [ipc] set type=6 cmd=2 data=12 special=0 handles=0/0 [ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=552d6e65 00000053 [svc] first #0xa pc=0x437ea64 x0=0x11023fa0 x1=0xffffffff x2=0x226dc70 x3=0x8 [gt] ExitThread tid=0xd6e49578 [gt] thread returned entry=0x432e240 [svc] first #0x18 pc=0x437eb10 x0=0x9eff69c x1=0x9eff698 x2=0x1 x3=0xffffffffffffffff [sync] WaitSynchronization tid=0x1f57380 handle=0x9eff698 timeout=0x1 [svc] first #0x5 pc=0x437ea1c x0=0x6029000 x1=0x11024000 x2=0x2000 x3=0x2000 [sync] svc0x5 MapMemory dst=0x6029000 src=0x11024000 size=0x2000 tid=0x1f57380 [sync] WaitSynchronization tid=0x1f57380 handle=0x9eff668 timeout=0x1 [as] AllocateSpace size=0x100000 -> 0x6033000 [sync] svc0x4 MapMemory dst=0x6033000 src=0x14469000 size=0x100000 tid=0x1f57380 [as] AllocateSpace size=0x100000 -> 0x613b000 [sync] svc0x4 MapMemory dst=0x613b000 src=0x1456a000 size=0x100000 tid=0x1f57380 [gt] pthread_create h=0x1004 rc=0 entry=0x432e240 [as] AllocateSpace size=0x100000 -> 0x6243000 [sync] svc0x4 MapMemory dst=0x6243000 src=0x1466b000 size=0x100000 tid=0x1f57380 [gt] start entry=0x432e240 sp=0x623afe0 arg=0x14468d30 tls=0xe004000 [gt] pthread_create h=0x1005 rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x6342fe0 arg=0x145692e8 tls=0xe005000 [as] AllocateSpace size=0x14000 -> 0x634b000 [sync] svc0x4 MapMemory dst=0x634b000 src=0x1aaf0000 size=0x14000 tid=0x1f57380 [gt] pthread_create h=0x1006 rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x635efe0 arg=0x1aaef618 tls=0xe006000 [as] AllocateSpace size=0x1000 -> 0x6367000 [sync] svc0x4 MapMemory dst=0x6367000 src=0 size=0x1000 tid=0x1f57380 [gt] pthread_create h=0x1007 rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x6367fe0 arg=0x1ab044b0 tls=0xe007000 [as] AllocateSpace size=0x140e6 -> 0x6370000 [sync] svc0x4 MapMemory dst=0x6370000 src=0x759c9000 size=0x140e6 tid=0x1f57380 [gt] pthread_create h=0x1008 rc=0 entry=0x432e240 [as] AllocateSpace size=0x14000 -> 0x638d000 [sync] svc0x4 MapMemory dst=0x638d000 src=0x759de000 size=0x14000 tid=0x1f57380 [gt] start entry=0x432e240 sp=0x63840c6 arg=0x759c8030 tls=0xe008000 [gt] pthread_create h=0x1009 rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x63a0fe0 arg=0x759c8798 tls=0xe009000 [as] AllocateSpace size=0x14000 -> 0x63a9000 [sync] svc0x4 MapMemory dst=0x63a9000 src=0x759f3000 size=0x14000 tid=0x1f57380 [gt] pthread_create h=0x100a rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x63bcfe0 arg=0x759dd228 tls=0xe00a000 [as] AllocateSpace size=0xa000 -> 0x63c5000 [sync] svc0x4 MapMemory dst=0x63c5000 src=0x75a08000 size=0xa000 tid=0x1f57380 [gt] pthread_create h=0x100b rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x63cefe0 arg=0x759ddd28 tls=0xe00b000 [as] AllocateSpace size=0x4000 -> 0x63d7000 [sync] svc0x4 MapMemory dst=0x63d7000 src=0x96ca0000 size=0x4000 tid=0x1f57380 [gt] pthread_create h=0x100c rc=0 entry=0x432e240 [gt] start entry=0x432e240 sp=0x63dafe0 arg=0x96c9f7f8 tls=0xe00c000 [svc] first #0x34 pc=0x437ec34 x0=0x759f26a0 x1=0x2 x2=0x1 x3=0xffffffffffffffff [svc] first #0x35 pc=0x437ec3c x0=0x759f26a0 x1=0x1 x2=0x1 x3=0xffffffff [svc] first #0x1a pc=0x437eb2c x0=0x1 x1=0x759c8a40 x2=0x1009 x3=0x14 [svc] first #0x1b pc=0x437eb34 x0=0x759c8a40 x1=0x1 x2=0x1 x3=0x9eff400 [ipc] aoc:u type=6 cmd=3 data=32 special=1 handles=0/0 [ipc] resp out0=00000000 out1=0000000c @10=4f434653 00000000 00000000 00000000 @20=0011f000 01007ef0 [nx] guest memory fault: unlifted target addr=0 size=0 pc=0x2c8b078 [nx] regs x0=0x32208a50 x1=0x32208a50 x19=0x32208a50 x20=0 x21=0x1 x22=0x32208a5c lr=0x2c4c8c8 [nx] x21 obj=0x1 vtable=0x130000000003bebf vt+0x60=0 [nx] frame[0] fp=0x63bce50 ret=0x2c4c8c8 [nx] frame[1] fp=0x63bce70 ret=0x2c4aed8 [nx] frame[2] fp=0x63bcf30 ret=0x226db78 [nx] frame[3] fp=0x63bcf60 ret=0x226cf74 [nx] frame[4] fp=0x63bcf80 ret=0x4329e88 [nx] frame[5] fp=0x63bcfb0 ret=0x432e294 [nx] frame[6] fp=0x63bcfd0 ret=0 ABORT: native code called abort() Aborted(native code called abort()) worker: onmessage() captured an uncaught exception: RuntimeError: Aborted(native code called abort()) RuntimeError: Aborted(native code called abort()) at abort (http://127.0.0.1:8080/build/wasm/botw_main.js:689:9) at __abort_js (http://127.0.0.1:8080/build/wasm/botw_main.js:4498:24) at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[831018]:0x237a63bf at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[830815]:0x23796c4d at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[830813]:0x23796732 at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[611326]:0x17641171 at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[502048]:0x13a43d92 at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[248937]:0xb778692 at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[350118]:0xe8c11ee at http://127.0.0.1:8080/build/wasm/botw_main.wasm:wasm-function[350118]:0xe8c1304 Pthread 0x01f57380 sent an error! http://127.0.0.1:8080/build/wasm/botw_main.js:689: Uncaught RuntimeError: Aborted(native code called abort())"
```

# Test source

```ts
  1  | import { test, expect } from '@playwright/test';
  2  | 
  3  | // R4 milestone: the SDK boot completes service/HID/display bring-up, resolves the
  4  | // NVN interface through the host bootstrap, and runs the guest thread manager.
  5  | // The run is allowed to still be executing when the harness reports: this spec
  6  | // asserts the reached milestones, not the absence of a next blocker.
  7  | test('R4: BOTW reaches NVN init and runs guest threads', async ({ page }) => {
  8  |   test.setTimeout(120_000);
  9  |   page.on('console', (m) => console.log('PAGE', m.type(), m.text()));
  10 |   page.on('pageerror', (e) => console.log('PAGEERROR', String(e)));
  11 |   await page.goto('/runtime/web/botw.html');
  12 |   await page.waitForFunction(() => window.__botwDone === true, null, { timeout: 110_000 });
  13 |   const r = await page.evaluate(() => window.__botw);
  14 |   const logs = (r.logs || []).join('\n');
  15 |   console.log('botw:', JSON.stringify({ rc: r.rc, status: r.status, running: r.running, error: r.error }));
  16 | 
  17 |   expect(logs).toContain('[boot] nnMain reached');
  18 |   // The service manager, display and input bring-up are host HLE now.
  19 |   expect(logs).toContain('sm: Initialize');
  20 |   // NVN is taken over: the sdk driver never runs, the game resolves its procs.
  21 |   expect(logs).toContain('[nvn] proc nvnDeviceInitialize');
  22 |   expect(logs).toContain('[nvn] proc nvnDeviceGetProcAddress');
  23 |   expect(logs).toContain('[nvn] proc nvnWindowInitialize');
  24 |   expect(logs).toContain('[nvn] proc nvnQueueInitialize');
  25 |   // Guest threads are created, given alias stacks and TLS.
  26 |   expect(logs).toContain('[gt] pthread_create');
  27 |   expect(logs).toContain('MapMemory dst=');
  28 |   // No lifter holes: a case label or indirect target must never be missing.
> 29 |   expect(logs).not.toContain('unlifted target');
     |                    ^ Error: expect(received).not.toContain(expected) // indexOf
  30 | });
  31 | 
```