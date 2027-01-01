#ifndef YAPT_DX12_RENDERERDX12_H
#define YAPT_DX12_RENDERERDX12_H


#include <Gfx/GfxTypes.h>
#include <Gfx/Dx12/PlatformtypesDx12.h>
#include <Gfx/Dx12/Dx12CommonIncludes.h>
#include <Gfx/Dx12/FenceHelperDx12.h>
#include <Gfx/Dx12/SubmissionThreadDx12.h>
#include <Gfx/Common/GpuTimerFrameStore.h>
#include <thread>
#include <condition_variable>
#include <mutex>
#include <shared_mutex>
#include <Common/Vector.h>
#include <memory>
#include <unordered_map>


struct IDXGIFactory4;
struct IDXGISwapChain3;
struct IDXGIAdapter;

namespace YAPT
{
	class SwapChainDx12;
	class ResourceManagerDx12;
	class AccelerationStructureBuilder;
	class RenderPipeline;
	class RendererDx12
	{
	public:
		RendererDx12(const GfxApiInitConfig& config);
		~RendererDx12();
		
		bool initialize();

		void prepare();
		void renderBegin();
		void executeBegin();
		void executeEnd();

		void waitForAllFramesDone();

		

		SwapChainDx12* createSwapChain(const WindowSurfaceDefinition& windowSurface);
		void destroySwapChain(SwapChainDx12* swapChain);
		void present(SwapChainDx12* swapChain);

		CommandListPoolerDx12* createCommandListPooler();
		void destroyCommandListPooler(CommandListPoolerDx12* pooler);

		void submitCommandLists(CommandBufferHandleDx12* const* buffers, size_t numberOfBuffers);

		ResourceManagerDx12& getResourceManager() const { return *m_resourceManager; }
		AccelerationStructureBuilder& getAccelerationStructureBuilder() const { return *m_accStructureBuilder; }

		ID3D12CommandSignature* getDrawCommandSignature(bool indexed, uint32_t strideInBytes);
		ID3D12CommandSignature* getDispatchCommandSignature() const { return m_dispatchCommandSignature.get(); }

		void setGpuTimersEnabled(bool enabled);
		GpuTimerId beginGpuTimer(CommandBufferHandleDx12* buff, const char* name);
		void endGpuTimer(CommandBufferHandleDx12* buff, GpuTimerId timer);
		bool getCompletedGpuTimers(GpuTimerFrameResults& results) const { return m_gpuTimers.getResults(results); }
		bool getGpuClockCalibration(GpuClockCalibration& calibration);
		bool isInlineRaytracingSupported() const { return m_inlineRaytracingSupported; }
	private:

		bool createGpuTimerResources();
		void collectGpuTimers();
		void resolveGpuTimers();
		double getGpuNanosecondsPerTick();

		bool createDevice();
		bool createCoreResources();
		RCPtr<ID3D12CommandSignature> createCommandSignature(D3D12_INDIRECT_ARGUMENT_TYPE type, uint32_t strideInBytes);

		void deinitialize();

		FrameCycleFenceHelper m_fenceHelper;
		SubmissionThreadDx12 m_submitThread;

		RCPtr<IDXGIFactory4> m_factory;
		RCPtr<ID3D12Device5> m_device;
		RCPtr<IDXGIAdapter> m_adapter;
		RCPtr<ID3D12CommandQueue> m_mainGraphicsQueue;
		RCPtr<ID3D12CommandQueue> m_copyQueue;
		

		std::unique_ptr<ResourceManagerDx12> m_resourceManager;
		std::unique_ptr<AccelerationStructureBuilder> m_accStructureBuilder;
		

		Vector<CommandListPoolerDx12*> m_commandListPoolers;
		Vector<ID3D12CommandList*> m_submittedCommandLists;

		Vector<SwapChainDx12*> m_swapChainsToPresentAfterFrameEnd;

		RCPtr<ID3D12CommandSignature> m_defaultDrawCommandSignature;
		RCPtr<ID3D12CommandSignature> m_defaultDrawIndexedCommandSignature;
		RCPtr<ID3D12CommandSignature> m_dispatchCommandSignature;

		std::shared_mutex m_customStrideCommandSignatureMutex;
		std::unordered_map<uint64_t, RCPtr<ID3D12CommandSignature>> m_customStrideCommandSignatures;

		GpuTimerFrameStore m_gpuTimers;
		RCPtr<ID3D12QueryHeap> m_timestampQueryHeap;
		RCPtr<ID3D12Resource> m_timestampReadback;
		const uint64_t* m_mappedTimestamps;
		Vector<RCPtr<ID3D12CommandAllocator>> m_timestampResolveAllocators;
		Vector<RCPtr<GraphicsCommandListDx12>> m_timestampResolveLists;

		SubmissionThreadDx12::SubmissionId m_lastSubmitId;
		GfxApiInitConfig m_config;
		bool m_inlineRaytracingSupported;

	};



}



#endif