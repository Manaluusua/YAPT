include("../../CMakeCommon.txt")

#each backend is its own dll (GfxDx12.dll / GfxVk.dll), the renderer loads the one picked at startup
option(YAPT_GFX_BUILD_DX12 "Build the DirectX 12 backend (GfxDx12.dll)" ON)
option(YAPT_GFX_BUILD_VULKAN "Build the Vulkan backend (GfxVk.dll)" ON)
option(ENABLE_GPU_PERF_MARKERS "Enable GPU perf markers" ON)

if(NOT YAPT_GFX_BUILD_DX12 AND NOT YAPT_GFX_BUILD_VULKAN)
	message(FATAL_ERROR "No graphics backend selected, enable YAPT_GFX_BUILD_DX12 and/or YAPT_GFX_BUILD_VULKAN")
endif()

list(APPEND CMAKE_MODULE_PATH
	"${CMAKE_CURRENT_LIST_DIR}/cmake/"
)

project(Gfx)

set(HEADERS

	inc/Gfx/GfxTypes.h
	inc/Gfx/GfxHandles.h
	inc/Gfx/CommonDefines.h
	inc/Gfx/GfxApi.h
	inc/Gfx/GfxApiFunctions.inl
	inc/Gfx/GfxBasicTypes.h
	inc/Gfx/GfxBasicTypesUtility.h
	inc/Gfx/WindowSurfaceDefinition.h
	inc/Gfx/ShaderPipelineReflection.h
	inc_private/Gfx/ShaderPipelineReflectionImpl.h

	inc_private/Gfx/Common/SyncPrimitiveManager.h
	inc_private/Gfx/Common/HandleCast.h
	inc_private/Gfx/Common/GpuTimerFrameStore.h
	inc_private/Gfx/Common/AccelerationStructureMemory.h

	inc_private/Gfx/Utility/ResourceViewPool.h
	inc_private/Gfx/Utility/ResourceStateTracker.h
	inc_private/Gfx/Utility/DXCUtility.h

	inc/Gfx/RenderGraph/RenderGraph.h
	inc/Gfx/RenderGraph/RenderGraphNode.h
	inc_private/Gfx/RenderGraph/RenderGraphResourceRequirements.h
	inc_private/Gfx/RenderGraph/RenderGraphImpl.h
	inc/Gfx/RenderGraph/RenderGraphCommon.h
	inc/Gfx/RenderGraph/RenderNode.h
	inc/Gfx/RenderGraph/ComputeNode.h
	inc/Gfx/RenderGraph/CustomNode.h
	inc/Gfx/RenderGraph/RaytraceNode.h
	inc/Gfx/RenderGraph/SwapChainNode.h
	inc/Gfx/RenderGraph/GenericExecuteNode.h
)

set(SOURCE

	src/Utility/DXCUtility.cpp

	src/ShaderPipelineReflection.cpp

	src/Common/SyncPrimitiveManager.cpp
	src/Common/GpuTimerFrameStore.cpp

	src/RenderGraph/RenderGraph.cpp
	src/RenderGraph/RenderGraphNode.cpp
	src/RenderGraph/RenderGraphResourceRequirements.cpp
	src/RenderGraph/RenderNode.cpp
	src/RenderGraph/ComputeNode.cpp
	src/RenderGraph/CustomNode.cpp
	src/RenderGraph/RaytraceNode.cpp
	src/RenderGraph/SwapChainNode.cpp
	src/RenderGraph/GenericExecuteNode.cpp

)

generateVSFilters("${HEADERS}" ${CMAKE_CURRENT_SOURCE_DIR})
generateVSFilters("${SOURCE}" ${CMAKE_CURRENT_SOURCE_DIR})

#public headers only, what the backends build against
add_library(GfxHeaders INTERFACE)
target_include_directories(GfxHeaders INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/inc)
target_link_libraries(GfxHeaders INTERFACE Common)

#what the other modules link: the headers, plus a build dependency on every backend dll. Nothing links a backend
add_library(Gfx INTERFACE)
target_link_libraries(Gfx INTERFACE GfxHeaders)

function(add_gfx_backend _target _backendDefine)
	add_library(${_target} SHARED)
	target_sources(${_target} PRIVATE ${SOURCE} ${HEADERS} ${ARGN})
	target_link_libraries(${_target} PRIVATE GfxHeaders)
	target_include_directories(${_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/inc_private)
	target_compile_definitions(${_target} PRIVATE GFX_MODULE ${_backendDefine})
	add_dependencies(Gfx ${_target})
endfunction()

if(YAPT_GFX_BUILD_DX12)
	set(HEADERS_DX12
		inc_private/Gfx/Dx12/RendererDx12.h
		inc_private/Gfx/Dx12/d3dx12.h
		inc_private/Gfx/Dx12/Dx12CommonIncludes.h
		inc_private/Gfx/Dx12/ResourceManagerDx12.h
		inc_private/Gfx/Dx12/DescriptorHeapDx12.h
		inc_private/Gfx/Dx12/DescriptorHeapAllocatorDx12.h
		inc_private/Gfx/Dx12/DescriptorSetPoolDx12.h
		inc_private/Gfx/Dx12/SwapChainDx12.h
		inc_private/Gfx/Dx12/ShaderUtilityDx12.h
		inc_private/Gfx/Dx12/YaptToDx12Conversions.h
		inc_private/Gfx/Dx12/FenceHelperDx12.h
		inc_private/Gfx/Dx12/PlatformTypesDx12.h
		inc_private/Gfx/Dx12/AccelerationStructureBuilderDx12.h
		inc_private/Gfx/Dx12/CommandListPoolerDx12.h
		inc_private/Gfx/Dx12/RenderGraphDx12.h
		inc_private/Gfx/Dx12/RenderNodeDx12.h
		inc_private/Gfx/Dx12/ComputeNodeDx12.h
		inc_private/Gfx/Dx12/RaytraceNodeDx12.h
		inc_private/Gfx/Dx12/Dx12MiscUtils.h
		inc_private/Gfx/Dx12/DescriptorSetLayoutDx12.h
		inc_private/Gfx/Dx12/PipelineLayoutDx12.h
		inc_private/Gfx/Dx12/SubmissionThreadDx12.h
		inc_private/Gfx/Dx12/UploadHeapDx12.h
		inc_private/Gfx/Dx12/UploadHelperDx12.h
		inc_private/Gfx/Dx12/DownloadHelperDx12.h
		inc_private/Gfx/Dx12/PipelineStateUtilityDx12.h
		inc_private/Gfx/Dx12/ComputePipelineStateDx12.h
		inc_private/Gfx/Dx12/GraphicsPipelineStateDx12.h
		inc_private/Gfx/Dx12/RaytracePipelineStateDx12.h
		inc_private/Gfx/Dx12/ShaderPipelineReflectionDx12.h
		inc_private/Gfx/Dx12/ShaderTableDx12.h
		)

	set(SOURCE_DX12
		src/Dx12/RendererDx12.cpp
		src/Dx12/ResourceManagerDx12.cpp
		src/Dx12/DescriptorHeapDx12.cpp
		src/Dx12/DescriptorHeapAllocatorDx12.cpp
		src/Dx12/DescriptorSetPoolDx12.cpp
		src/Dx12/SwapChainDx12.cpp
		src/Dx12/ShaderUtilityDx12.cpp
		src/Dx12/FenceHelperDx12.cpp
		src/Dx12/AccelerationStructureBuilderDx12.cpp
		src/Dx12/GfxApiDx12.cpp
		src/Dx12/CommandListPoolerDx12.cpp
		src/Dx12/RenderGraphDx12.cpp
		src/Dx12/RenderNodeDx12.cpp
		src/Dx12/ComputeNodeDx12.cpp
		src/Dx12/RaytraceNodeDx12.cpp
		src/Dx12/Dx12MiscUtils.cpp
		src/Dx12/DescriptorSetLayoutDx12.cpp
		src/Dx12/PipelineLayoutDx12.cpp
		src/Dx12/SubmissionThreadDx12.cpp
		src/Dx12/UploadHeapDx12.cpp
		src/Dx12/UploadHelperDx12.cpp
		src/Dx12/DownloadHelperDx12.cpp
		src/Dx12/PipelineStateUtilityDx12.cpp
		src/Dx12/ComputePipelineStateDx12.cpp
		src/Dx12/GraphicsPipelineStateDx12.cpp
		src/Dx12/RaytracePipelineStateDx12.cpp
		src/Dx12/ShaderPipelineReflectionDx12.cpp
		src/Dx12/ShaderTableDx12.cpp
		)

	generateVSFilters("${HEADERS_DX12}" ${CMAKE_CURRENT_SOURCE_DIR})
	generateVSFilters("${SOURCE_DX12}" ${CMAKE_CURRENT_SOURCE_DIR})
	add_gfx_backend(GfxDx12 RENDERER_DX12 ${HEADERS_DX12} ${SOURCE_DX12})

	set(WINDOWS10KIT_PATH "C:/Program Files (x86)/Windows Kits/10" CACHE PATH "Path to DirectX dependencies")
	set(WINDOWS10KIT_VERSION ${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION} CACHE PATH "Windowskit version")
	find_package(Dx12 REQUIRED)

	#dxcompiler.dll is loaded at runtime (DXCUtility.cpp), only its headers are needed
	target_link_libraries(GfxDx12 PRIVATE d3d12::d3d12 d3d12::dxgi)

	#add pix perf markers support
	if(${ENABLE_GPU_PERF_MARKERS})
		set(PIX_VERSION 1.0.240308001)
		set(PIX_INSTALL_PATH "")
		install_with_nuget(WinPixEventRuntime ${PIX_VERSION} PIX_INSTALL_PATH)

		target_include_directories(GfxDx12 PRIVATE "${PIX_INSTALL_PATH}/Include/")
		target_link_libraries(GfxDx12 PRIVATE "${PIX_INSTALL_PATH}/bin/${CMAKE_VS_PLATFORM_TOOLSET_HOST_ARCHITECTURE}/WinPixEventRuntime.lib")
		add_custom_command(TARGET GfxDx12 POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PIX_INSTALL_PATH}/bin/${CMAKE_VS_PLATFORM_TOOLSET_HOST_ARCHITECTURE}/WinPixEventRuntime.dll" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/WinPixEventRuntime.dll")

		target_compile_definitions(GfxDx12 PRIVATE USE_PIX)
	endif()

	#dx12 memory allocator
	add_library(Dx12MemoryAllocator STATIC)
	target_sources(Dx12MemoryAllocator PUBLIC "${YAPT_EXTERNALS_PATH}/D3D12MemoryAllocator/src/D3D12MemAlloc.cpp" "${YAPT_EXTERNALS_PATH}/D3D12MemoryAllocator/include/D3D12MemAlloc.h")
	target_include_directories(Dx12MemoryAllocator PUBLIC "${YAPT_EXTERNALS_PATH}/D3D12MemoryAllocator/include/")
	target_link_libraries(GfxDx12 PRIVATE Dx12MemoryAllocator)


	#copy dxil and dxcompiler (Windows SDK)
	add_custom_command(TARGET GfxDx12 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:d3d12::dxc> "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/dxcompiler.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_PROPERTY:d3d12::dxc,DXIL_RUNTIME> "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/dxil.dll")

endif()

if(YAPT_GFX_BUILD_VULKAN)

	set(HEADERS_VK
		inc_private/Gfx/Vk/RendererVk.h
		inc_private/Gfx/Vk/PlatformTypesVk.h
		inc_private/Gfx/Vk/CommonVk.h
		inc_private/Gfx/Vk/SwapChainVk.h
		inc_private/Gfx/Vk/ResourceManagerVk.h
		inc_private/Gfx/Vk/ResourceUtilityVk.h
		inc_private/Gfx/Vk/YaptToVkConversions.h
		inc_private/Gfx/Vk/ResourceHandlesVk.h
		inc_private/Gfx/Vk/UploadHeapVk.h
		inc_private/Gfx/Vk/CopyHelperVk.h
		inc_private/Gfx/Vk/UploadHelperVk.h
		inc_private/Gfx/Vk/DownloadHelperVk.h
		inc_private/Gfx/Vk/SubmissionThreadVk.h
		inc_private/Gfx/Vk/SyncUtilities.h
		inc_private/Gfx/Vk/CommandBufferPoolVk.h
		inc_private/Gfx/Vk/ShaderModuleVk.h
		inc_private/Gfx/Vk/ShaderPipelineReflectionVk.h
		inc_private/Gfx/Vk/RenderGraphVk.h
		inc_private/Gfx/Vk/RenderNodeVk.h
		inc_private/Gfx/Vk/ComputeNodeVk.h
		inc_private/Gfx/Vk/RaytraceNodeVk.h
		inc_private/Gfx/Vk/ComputePipelineStateVk.h
		inc_private/Gfx/Vk/GraphicsPipelineStateVk.h
		inc_private/Gfx/Vk/RaytracePipelineStateVk.h
		inc_private/Gfx/Vk/DescriptorSetLayoutVk.h
		inc_private/Gfx/Vk/DescriptorSetPoolVk.h
		inc_private/Gfx/Vk/DescriptorSetVk.h
		inc_private/Gfx/Vk/QueueTransitionHelperVk.h
		inc_private/Gfx/Vk/ShaderTableVk.h
		inc_private/Gfx/Vk/AccelerationStructureBuilderVk.h
		inc_private/Gfx/Vk/AccelerationStructuresVk.h
		inc_private/Gfx/Vk/VkExtensions.h
		inc_private/Gfx/Vk/SimpleBufferAllocationUtility.h
		)
	set(SOURCE_VK
		src/Vk/RendererVk.cpp
		src/Vk/GfxApiVk.cpp
		src/Vk/SwapChainVk.cpp
		src/Vk/ResourceManagerVk.cpp
		src/Vk/ResourceHandlesVk.cpp
		src/Vk/UploadHeapVk.cpp
		src/Vk/CopyHelperVk.cpp
		src/Vk/UploadHelperVk.cpp
		src/Vk/DownloadHelperVk.cpp
		src/Vk/SubmissionThreadVk.cpp
		src/Vk/SyncUtilities.cpp
		src/Vk/CommandBufferPoolVk.cpp
		src/Vk/ShaderModuleVk.cpp
		src/Vk/ShaderPipelineReflectionVk.cpp
		src/Vk/RenderGraphVk.cpp
		src/Vk/RenderNodeVk.cpp
		src/Vk/ComputeNodeVk.cpp
		src/Vk/RaytraceNodeVk.cpp
		src/Vk/ComputePipelineStateVk.cpp
		src/Vk/GraphicsPipelineStateVk.cpp
		src/Vk/RaytracePipelineStateVk.cpp
		src/Vk/DescriptorSetLayoutVk.cpp
		src/Vk/DescriptorSetPoolVk.cpp
		src/Vk/DescriptorSetVk.cpp
		src/Vk/QueueTransitionHelperVk.cpp
		src/Vk/ShaderTableVk.cpp
		src/Vk/AccelerationStructureBuilderVk.cpp
		src/Vk/AccelerationStructuresVk.cpp
		src/Vk/SimpleBufferAllocationUtility.cpp
		)

	generateVSFilters("${HEADERS_VK}" ${CMAKE_CURRENT_SOURCE_DIR})
	generateVSFilters("${SOURCE_VK}" ${CMAKE_CURRENT_SOURCE_DIR})
	add_gfx_backend(GfxVk RENDERER_VK ${HEADERS_VK} ${SOURCE_VK})

	find_package(Vulkan REQUIRED COMPONENTS dxc)
	target_link_libraries(GfxVk PRIVATE Vulkan::Vulkan)
	#the Vulkan SDK's dxcompiler (with SPIR-V codegen) is loaded at runtime as dxcompiler_vk.dll, so it can sit next to the Windows SDK one
	target_include_directories(GfxVk PRIVATE $<TARGET_PROPERTY:Vulkan::dxc_lib,INTERFACE_INCLUDE_DIRECTORIES>)

	get_filename_component(DXC_BIN_DIR "${Vulkan_dxc_EXECUTABLE}" DIRECTORY)
	add_custom_command(TARGET GfxVk POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${DXC_BIN_DIR}/dxcompiler.dll "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/dxcompiler_vk.dll")

	#spirv-reflect
	target_include_directories(GfxVk PRIVATE "${YAPT_EXTERNALS_PATH}/SPIRV-Reflect/")
	target_sources(GfxVk PRIVATE "${YAPT_EXTERNALS_PATH}/SPIRV-Reflect/spirv_reflect.c")

	#VMA
	target_include_directories(GfxVk PRIVATE "${YAPT_EXTERNALS_PATH}/VulkanMemoryAllocator/include/")
	target_sources(GfxVk PRIVATE "${YAPT_EXTERNALS_PATH}/VulkanMemoryAllocator/include/vk_mem_alloc.h")

endif()
