//every Gfx API function, expanded by GfxApi.h into GfxApiTable and the Gfx:: wrappers and by each backend into its table.
//GFX_API_FUNCTION(returnType, name, (parameters), (arguments)) gets a generated wrapper with the same name,
//GFX_API_FUNCTION_CUSTOM entries (overloads, default arguments) have hand written wrappers in GfxApi.h.
//the first parameter is always the GfxApiHandle the call is dispatched through.
#ifndef GFX_API_FUNCTION_CUSTOM
#define GFX_API_FUNCTION_CUSTOM GFX_API_FUNCTION
#define GFX_API_FUNCTION_CUSTOM_DEFINED_HERE
#endif

GFX_API_FUNCTION(void, destroyGfxApiHandle, (GfxApiHandle h), (h))
GFX_API_FUNCTION(void, prepare, (GfxApiHandle h), (h))
GFX_API_FUNCTION(void, renderBegin, (GfxApiHandle h), (h))
GFX_API_FUNCTION(void, executeBegin, (GfxApiHandle h), (h))
GFX_API_FUNCTION(void, executeEnd, (GfxApiHandle h), (h))
GFX_API_FUNCTION(void, waitForDeviceIdle, (GfxApiHandle h), (h))
GFX_API_FUNCTION(GfxApiConventions, getApiConventions, (GfxApiHandle h), (h))
//whether shaders outside of raytracing pipelines can trace rays (RayQuery)
GFX_API_FUNCTION(bool, isInlineRaytracingSupported, (GfxApiHandle h), (h))
//swapchain
GFX_API_FUNCTION(SwapChainHandle, createSwapChain, (GfxApiHandle h, const WindowSurfaceDefinition& windowSurface), (h, windowSurface))
GFX_API_FUNCTION(void, destroySwapChain, (GfxApiHandle h, SwapChainHandle swapChain), (h, swapChain))
GFX_API_FUNCTION(TextureHandle, getTextureHandleToNextBackbuffer, (GfxApiHandle h, SwapChainHandle swapChain), (h, swapChain))
GFX_API_FUNCTION(void, present, (GfxApiHandle h, SwapChainHandle swapChain), (h, swapChain))
GFX_API_FUNCTION(TextureHandle, createTexture, (GfxApiHandle h, const TextureDesc& desc, const ResourceStateDescription& initialState, const char* name), (h, desc, initialState, name))
GFX_API_FUNCTION(BufferHandle, createBuffer, (GfxApiHandle h, const BufferDesc& desc, const ResourceStateDescription& initialState, const char* name), (h, desc, initialState, name))
GFX_API_FUNCTION_CUSTOM(const TextureDesc&, getTextureDesc, (GfxApiHandle h, TextureHandle handle), (h, handle))
GFX_API_FUNCTION_CUSTOM(const BufferDesc&, getBufferDesc, (GfxApiHandle h, BufferHandle handle), (h, handle))
GFX_API_FUNCTION(void, destroyTexture, (GfxApiHandle h, TextureHandle handle), (h, handle))
GFX_API_FUNCTION(void, destroyBuffer, (GfxApiHandle h, BufferHandle handle), (h, handle))
GFX_API_FUNCTION(size_t, getBufferMinimumAlignment, (GfxApiHandle h, ResourceUsage resourceUsage), (h, resourceUsage))
GFX_API_FUNCTION(void, uploadBuffer, (GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, const void* data, GpuUploadStage heapType), (h, handle, offsetInBytes, sizeInBytes, data, heapType))
//data is assumed to be: arraySlice * mipCount ie. all mip levels of first array slice, then all mips of second array slice etc.
GFX_API_FUNCTION_CUSTOM(void, uploadTexture, (GfxApiHandle h, TextureHandle image, uint32_t arraySliceOffset, uint32_t arraySliceCount, uint32_t mipOffset, uint32_t mipCount, const TextureDataDefinition* textureDataDefinitions, GpuUploadStage heapType, const ResourceStateDescription& afterUploadUsage), (h, image, arraySliceOffset, arraySliceCount, mipOffset, mipCount, textureDataDefinitions, heapType, afterUploadUsage))
GFX_API_FUNCTION_CUSTOM(void*, mapBuffer, (GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes), (h, handle, offsetInBytes, sizeInBytes))
GFX_API_FUNCTION_CUSTOM(void, unmapBuffer, (GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes), (h, handle, offsetInBytes, sizeInBytes))
GFX_API_FUNCTION_CUSTOM(void*, mapTexture, (GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset), (h, handle, arraySliceOffset, mipOffset))
GFX_API_FUNCTION_CUSTOM(void, unmapTexture, (GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset), (h, handle, arraySliceOffset, mipOffset))
//layout of the memory map() returns for the given subresource, all zeroes if the texture can not be mapped
GFX_API_FUNCTION(TextureSubresourceLayout, getMappedSubresourceLayout, (GfxApiHandle h, TextureHandle handle, uint32_t arraySliceOffset, uint32_t mipOffset), (h, handle, arraySliceOffset, mipOffset))
GFX_API_FUNCTION(void*, mapFromUploadStage, (GfxApiHandle h, BufferHandle handle, size_t offsetInBytes, size_t sizeInBytes, GpuUploadStage heapType), (h, handle, offsetInBytes, sizeInBytes, heapType))
GFX_API_FUNCTION(void, unmapFromUploadStage, (GfxApiHandle h, BufferHandle handle), (h, handle))
GFX_API_FUNCTION(TextureViewHandle, getTextureView, (GfxApiHandle h, TextureHandle texHandle, const TextureViewDesc& desc), (h, texHandle, desc))
GFX_API_FUNCTION(BufferViewHandle, getBufferView, (GfxApiHandle h, BufferHandle bufHandle, const BufferViewDesc& desc), (h, bufHandle, desc))
GFX_API_FUNCTION(void, allocateBottomLevelAccelerationStructures, (GfxApiHandle h, const BottomLevelAccelerationStructureDefinition* definitions, size_t numberOfDefinitions, BottomLevelAccelerationStructureHandle* blasArrayOut), (h, definitions, numberOfDefinitions, blasArrayOut))
GFX_API_FUNCTION(void, buildBottomLevelAccelerationStructures, (GfxApiHandle h, CommandBufferHandle buff, const BottomLevelAccelerationStructureBuild* builds, size_t numberOfBuilds), (h, buff, builds, numberOfBuilds))
GFX_API_FUNCTION(void, destroyBottomLevelAccelerationStructures, (GfxApiHandle h, BottomLevelAccelerationStructureHandle* structures, size_t numberOfStructures), (h, structures, numberOfStructures))
//keeps its memory and its instances until it is destroyed, maxInstanceCount has to be at least 1
GFX_API_FUNCTION(TopLevelAccelerationStructureHandle, allocateTopLevelAccelerationStructure, (GfxApiHandle h, size_t maxInstanceCount), (h, maxInstanceCount))
//before executeBegin, for the builds of that frame and later ones
GFX_API_FUNCTION(void, setTopLevelAccelerationStructureInstances, (GfxApiHandle h, TopLevelAccelerationStructureHandle tlas, size_t firstInstance, const AccelerationStructureInstanceDefinition* definitions, size_t count), (h, tlas, firstInstance, definitions, count))
//from the first instanceCount instances
GFX_API_FUNCTION(void, buildTopLevelAccelerationStructure, (GfxApiHandle h, CommandBufferHandle buff, TopLevelAccelerationStructureHandle tlas, size_t instanceCount), (h, buff, tlas, instanceCount))
GFX_API_FUNCTION(void, destroyTopLevelAccelerationStructures, (GfxApiHandle h, TopLevelAccelerationStructureHandle* structures, size_t numberOfStructures), (h, structures, numberOfStructures))
GFX_API_FUNCTION(SamplerHandle, createSampler, (GfxApiHandle h, const SamplerDescription& desc), (h, desc))
GFX_API_FUNCTION(void, destroySampler, (GfxApiHandle h, SamplerHandle sampler), (h, sampler))
GFX_API_FUNCTION(ShaderModuleHandle, createShaderModuleFromFile, (GfxApiHandle h, const char* filepath, ShaderModuleType moduleType, const char* entryPoint, const ShaderModuleDefine* defines, size_t defineCount, const ShaderCompileOptions& options), (h, filepath, moduleType, entryPoint, defines, defineCount, options))
GFX_API_FUNCTION(void, destroyShaderModule, (GfxApiHandle h, ShaderModuleHandle m), (h, m))
GFX_API_FUNCTION(DescriptorSetLayoutHandle, createDescriptorSetLayout, (GfxApiHandle h, const DescriptorSetLayoutBinding* bindings, size_t numberOfBindings, DescriptorSetLayoutFlags flags), (h, bindings, numberOfBindings, flags))
GFX_API_FUNCTION(void, destroyDescriptorSetLayout, (GfxApiHandle h, DescriptorSetLayoutHandle layout), (h, layout))
GFX_API_FUNCTION(PipelineLayoutHandle, createPipelineLayout, (GfxApiHandle h, const PipelineLayoutDescription& desc), (h, desc))
GFX_API_FUNCTION(void, destroyPipelineLayout, (GfxApiHandle h, PipelineLayoutHandle layout), (h, layout))
//commandlists
GFX_API_FUNCTION(size_t, getQueueId, (GfxApiHandle h, QueueType type), (h, type))
GFX_API_FUNCTION(CommandBufferPoolHandle, createCommandBufferPool, (GfxApiHandle h, size_t numberOfBuffersPerFrame, size_t queueId, const char* name), (h, numberOfBuffersPerFrame, queueId, name))
GFX_API_FUNCTION(void, destroyCommandBufferPool, (GfxApiHandle h, CommandBufferPoolHandle group), (h, group))
GFX_API_FUNCTION(void, resetCommandPool, (GfxApiHandle h, CommandBufferPoolHandle pool), (h, pool))
GFX_API_FUNCTION(CommandBufferHandle, startRecording, (GfxApiHandle h, CommandBufferPoolHandle pool, size_t bufferIndex), (h, pool, bufferIndex))
GFX_API_FUNCTION(void, stopRecording, (GfxApiHandle h, CommandBufferHandle buff), (h, buff))
GFX_API_FUNCTION(void, submitCommandBuffers, (GfxApiHandle h, CommandBufferHandle* buffers, size_t numberOfBuffers), (h, buffers, numberOfBuffers))
//psoS
GFX_API_FUNCTION(ComputePipelineStateHandle, createComputePipelineState, (GfxApiHandle h, const ComputePipelineStateDesc& desc), (h, desc))
GFX_API_FUNCTION(void, destroyComputePipelineState, (GfxApiHandle h, ComputePipelineStateHandle state), (h, state))
GFX_API_FUNCTION(GraphicsPipelineStateHandle, createGraphicsPipelineState, (GfxApiHandle h, const GraphicsPipelineStateDesc& desc), (h, desc))
GFX_API_FUNCTION(void, destroyGraphicsPipelineState, (GfxApiHandle h, GraphicsPipelineStateHandle state), (h, state))
GFX_API_FUNCTION(RaytracePipelineStateHandle, createRaytracePipelineState, (GfxApiHandle h, const RaytracePipelineStateDesc& desc), (h, desc))
GFX_API_FUNCTION(void, destroyRaytracePipelineState, (GfxApiHandle h, RaytracePipelineStateHandle state), (h, state))
GFX_API_FUNCTION(DescriptorSetPoolHandle, createDescriptorSetPool, (GfxApiHandle h, DescriptorSetLayoutHandle layout, size_t numberOfDescriptorSets), (h, layout, numberOfDescriptorSets))
GFX_API_FUNCTION(void, destroyDescriptorSetPool, (GfxApiHandle h, DescriptorSetPoolHandle pool), (h, pool))
GFX_API_FUNCTION(DescriptorSetHandle, getDescriptorSet, (GfxApiHandle h, DescriptorSetPoolHandle pool, size_t descSetIndex), (h, pool, descSetIndex))
GFX_API_FUNCTION(void, useDescriptorSet, (GfxApiHandle h, DescriptorSetHandle handle), (h, handle))
GFX_API_FUNCTION(void, freeDescriptorSet, (GfxApiHandle h, DescriptorSetHandle handle), (h, handle))
GFX_API_FUNCTION(bool, isDescriptorSetUnused, (GfxApiHandle h, DescriptorSetHandle handle), (h, handle))
GFX_API_FUNCTION(void, updateDescriptorSet, (GfxApiHandle h, DescriptorSetHandle handle, const DescriptorSetUpdate* updates, size_t updateCount), (h, handle, updates, updateCount))
GFX_API_FUNCTION(void, setVertexBuffers, (GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle* vertexBuffers, size_t numberOfBuffers, size_t bindingPointOffset), (h, buff, vertexBuffers, numberOfBuffers, bindingPointOffset))
GFX_API_FUNCTION(void, setIndexBuffer, (GfxApiHandle h, CommandBufferHandle buff, BufferViewHandle indexBuffer), (h, buff, indexBuffer))
GFX_API_FUNCTION(ShaderTableHandle, createShaderTable, (GfxApiHandle h, RaytracePipelineStateHandle pso, size_t numberOfRayGenShaders, size_t numberOfMissShaders, size_t numberOfHitGroups), (h, pso, numberOfRayGenShaders, numberOfMissShaders, numberOfHitGroups))
GFX_API_FUNCTION(void, destroyShaderTable, (GfxApiHandle h, ShaderTableHandle shaderTable), (h, shaderTable))
GFX_API_FUNCTION(void, setShaderTableEntries, (GfxApiHandle h, ShaderTableHandle shaderTable, const ShaderTableEntry* rayGenBindings, size_t numberOfRayGenBindings, const ShaderTableEntry* missBindings, size_t numberOfMissBindings, const ShaderTableEntry* hitGroupBindings, size_t numberOfHitGroupBindings), (h, shaderTable, rayGenBindings, numberOfRayGenBindings, missBindings, numberOfMissBindings, hitGroupBindings, numberOfHitGroupBindings))
GFX_API_FUNCTION(RenderGraph*, createRenderGraph, (GfxApiHandle h), (h))
GFX_API_FUNCTION(void, destroyRenderGraph, (GfxApiHandle h, RenderGraph* graph), (h, graph))
GFX_API_FUNCTION(ShaderPipelineReflection*, createShaderPipelineReflection, (GfxApiHandle h, ShaderModuleHandle* shaderModules, size_t shaderModuleCount), (h, shaderModules, shaderModuleCount))
GFX_API_FUNCTION(void, destroyShaderPipelineReflection, (GfxApiHandle h, ShaderPipelineReflection* refl), (h, refl))
GFX_API_FUNCTION(FenceHandle, acquireFence, (GfxApiHandle h, FenceType type), (h, type))
GFX_API_FUNCTION(FenceState, getFenceState, (GfxApiHandle h, FenceHandle handle), (h, handle))
GFX_API_FUNCTION(void, freeFence, (GfxApiHandle h, FenceHandle handle), (h, handle))
GFX_API_FUNCTION(void, readback, (GfxApiHandle h, ReadbackDefinitions& def, GpuDownloadStage stage, FenceHandle fenceToSignal), (h, def, stage, fenceToSignal))
//GPU timers: a begin and an end timestamp written into a command buffer recorded between executeBegin and executeEnd, from any thread.
//beginGpuTimer copies the name and returns INVALID_GPU_TIMER while timers are disabled or the frame has no free timers left (endGpuTimer ignores it).
//getCompletedGpuTimers gives the frame the last executeBegin waited for, valid until the next executeBegin, false if it had no timers.
//The timers are not ordered (command buffers are recorded in parallel) and a timer that was never ended is left out.
//setGpuTimersEnabled from the thread that calls executeBegin, or while it is idle
GFX_API_FUNCTION(void, setGpuTimersEnabled, (GfxApiHandle h, bool enabled), (h, enabled))
GFX_API_FUNCTION(GpuTimerId, beginGpuTimer, (GfxApiHandle h, CommandBufferHandle buff, const char* name), (h, buff, name))
GFX_API_FUNCTION(void, endGpuTimer, (GfxApiHandle h, CommandBufferHandle buff, GpuTimerId timer), (h, buff, timer))
GFX_API_FUNCTION(bool, getCompletedGpuTimers, (GfxApiHandle h, GpuTimerFrameResults& results), (h, results))
//false when the backend can't correlate the clocks (Vulkan without VK_EXT_calibrated_timestamps)
GFX_API_FUNCTION(bool, getGpuClockCalibration, (GfxApiHandle h, GpuClockCalibration& calibration), (h, calibration))
GFX_API_FUNCTION(void, setGraphicsPipelineState, (GfxApiHandle h, CommandBufferHandle buff, GraphicsPipelineStateHandle pso), (h, buff, pso))
GFX_API_FUNCTION(void, setComputePipelineState, (GfxApiHandle h, CommandBufferHandle buff, ComputePipelineStateHandle pso), (h, buff, pso))
GFX_API_FUNCTION(void, setRaytracePipelineState, (GfxApiHandle h, CommandBufferHandle buff, RaytracePipelineStateHandle pso), (h, buff, pso))
GFX_API_FUNCTION(void, bindDescriptorSets, (GfxApiHandle h, CommandBufferHandle buff, BindingPoint bindingPoint, PipelineLayoutHandle layout, const DescriptorSetHandle* bindings, size_t firstBindingOffset, size_t numberOfBindings, size_t* dynamicOffsets, size_t numberOfDynamicOffsets), (h, buff, bindingPoint, layout, bindings, firstBindingOffset, numberOfBindings, dynamicOffsets, numberOfDynamicOffsets))
//writes bytes [offsetInBytes, offsetInBytes + sizeInBytes) of the layout's push constant block (multiples of 4). Call it after
//binding the pso: DX12 drops them when the root signature changes and every DX12 pso has its own root signature
GFX_API_FUNCTION(void, pushConstants, (GfxApiHandle h, CommandBufferHandle buff, BindingPoint bindingPoint, PipelineLayoutHandle layout, uint32_t offsetInBytes, uint32_t sizeInBytes, const void* data), (h, buff, bindingPoint, layout, offsetInBytes, sizeInBytes, data))
//dynamic pso state (DynamicPipelineStateBits): a state the bound pso declares dynamic has to be set after binding it and before drawing,
//a static one comes from the pso when it's bound. Viewports and scissors are set starting from index 0
GFX_API_FUNCTION(void, setViewports, (GfxApiHandle h, CommandBufferHandle buff, const ViewPort* viewports, uint32_t count), (h, buff, viewports, count))
GFX_API_FUNCTION(void, setScissors, (GfxApiHandle h, CommandBufferHandle buff, const ScissorRect* scissors, uint32_t count), (h, buff, scissors, count))
//4 floats, rgba
GFX_API_FUNCTION(void, setBlendConstants, (GfxApiHandle h, CommandBufferHandle buff, const float* blendConstants), (h, buff, blendConstants))
//for both front and back faces
GFX_API_FUNCTION(void, setStencilReference, (GfxApiHandle h, CommandBufferHandle buff, uint32_t reference), (h, buff, reference))
GFX_API_FUNCTION(void, dispatch, (GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z), (h, buff, x, y, z))
//reads one DispatchIndirectArguments at argumentOffsetInBytes (4 byte aligned)
GFX_API_FUNCTION(void, dispatchIndirect, (GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes), (h, buff, argumentBuffer, argumentOffsetInBytes))
GFX_API_FUNCTION(void, dispatchRays,(GfxApiHandle h, CommandBufferHandle buff, uint32_t x, uint32_t y, uint32_t z, ShaderTableHandle shaderTable), (h, buff, x, y, z, shaderTable))
GFX_API_FUNCTION(void, draw, (GfxApiHandle h, CommandBufferHandle buff, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance), (h, buff, vertexCount, instanceCount, firstVertex, firstInstance))
GFX_API_FUNCTION(void, drawIndexed, (GfxApiHandle h, CommandBufferHandle buff, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance), (h, buff, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance))
//issues maxDrawCount draws, or min(countBuffer value, maxDrawCount) if countBuffer is given
GFX_API_FUNCTION_CUSTOM(void, drawIndirect, (GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount, uint32_t strideInBytes, BufferHandle countBuffer, size_t countOffsetInBytes), (h, buff, argumentBuffer, argumentOffsetInBytes, maxDrawCount, strideInBytes, countBuffer, countOffsetInBytes))
GFX_API_FUNCTION_CUSTOM(void, drawIndexedIndirect, (GfxApiHandle h, CommandBufferHandle buff, BufferHandle argumentBuffer, size_t argumentOffsetInBytes, uint32_t maxDrawCount, uint32_t strideInBytes, BufferHandle countBuffer, size_t countOffsetInBytes), (h, buff, argumentBuffer, argumentOffsetInBytes, maxDrawCount, strideInBytes, countBuffer, countOffsetInBytes))

#ifdef GFX_API_FUNCTION_CUSTOM_DEFINED_HERE
#undef GFX_API_FUNCTION_CUSTOM
#undef GFX_API_FUNCTION_CUSTOM_DEFINED_HERE
#endif
