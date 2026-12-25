#pragma once

#include <Gfx/GfxTypes.h>
#include <Gfx/Vk/PlatformtypesVk.h>
#include <Gfx/Vk/VkExtensions.h>

#include <Gfx/Vk/SubmissionThreadVk.h>
#include <Gfx/Vk/SyncUtilities.h>
#include <Gfx/Common/GpuTimerFrameStore.h>

#include <thread>
#include <condition_variable>
#include <mutex>
#include <vector>
#include <memory>


namespace YAPT
{
	class ResourceManagerVk;
	class RendererVk
	{
	public:

		struct PhysicalDeviceInfo
		{
			PhysicalDeviceInfo()
				:baseFeatures{},
				rayTracePipelineFeatures{},
				rayQueryFeatures{},
				physicalDeviceVk11Features{},
				physicalDeviceVk12Features{},
				accelerationStructureFeatures{},
				deviceProperties2{},
				raytracePipelineProperties{}
				
			{
				baseFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
				rayTracePipelineFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR;
				rayQueryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
				physicalDeviceVk11Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
				physicalDeviceVk12Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
				accelerationStructureFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;

				deviceProperties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
				raytracePipelineProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR;

				//features
				baseFeatures.pNext = &rayTracePipelineFeatures;
				rayTracePipelineFeatures.pNext = &rayQueryFeatures;
				rayQueryFeatures.pNext = &physicalDeviceVk11Features;
				physicalDeviceVk11Features.pNext = &physicalDeviceVk12Features;
				physicalDeviceVk12Features.pNext = &accelerationStructureFeatures;

				//properties
				deviceProperties2.pNext = &raytracePipelineProperties;

			}

			VkPhysicalDeviceFeatures2 baseFeatures;
			VkPhysicalDeviceVulkan11Features physicalDeviceVk11Features;
			VkPhysicalDeviceVulkan12Features  physicalDeviceVk12Features;
			VkPhysicalDeviceRayTracingPipelineFeaturesKHR rayTracePipelineFeatures;
			VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures;
			VkPhysicalDeviceAccelerationStructureFeaturesKHR accelerationStructureFeatures;

			VkPhysicalDeviceProperties2 deviceProperties2;
			VkPhysicalDeviceRayTracingPipelinePropertiesKHR  raytracePipelineProperties;
		};

		RendererVk(const GfxApiInitConfig& config);
		~RendererVk();
		
		bool initialize();

		void prepare();
		void renderBegin();
		void executeBegin();
		void executeEnd();

		void waitForAllFramesDone();

		ResourceManagerVk* getResourceManager() { return m_resourceManager; }

		VkDevice getDevice() const { return m_device; }
		VkPhysicalDevice getPhysicalDevice() const { return m_physicalDeviceInfos.devices[m_selectedPhysicalDeviceIndex]; }
		const PhysicalDeviceInfo& getPhysicalDeviceInfo() const { return m_physicalDeviceInfos.features[m_selectedPhysicalDeviceIndex]; }


		SwapChainVk* createSwapChain(const WindowSurfaceDefinition& windowSurface);
		void destroySwapChain(SwapChainVk* swapChain);
		void present(SwapChainVk* swapChain);

		void submitCommandLists(const VkCommandBuffer* buffers, size_t numberOfBuffers);

		const QueueDefinitionVk& getGraphicsQueue() const { return m_graphicsQueue; }
		const QueueDefinitionVk& getComputeQueue() const { return m_computeQueue; }
		const QueueDefinitionVk& getCopyQueue() const { return m_copyQueue; }

		SubmissionThreadVk& getSubmissionThread() { return m_submissionThread; }
		

		size_t getFrameNumber() const { return m_syncUtility.getFrameCount(); }
		size_t getFramePipelineIndex() const { return m_syncUtility.getFrameIndex(); }
		size_t getFramePipelineLength() const { return m_syncUtility.getFramesInFlight(); }
		ResourceFormat getSwapChainFormat() const { return m_selectedSwapChainFormat;}

		VkExtensions& getVkExtFuncs() { return m_extensionFuncs; }
		bool isGPUCaptureEnabled() const { return m_gfxConfig.enableGPUDebugCapture; }

		void setGpuTimersEnabled(bool enabled);
		GpuTimerId beginGpuTimer(VkCommandBuffer buff, const char* name);
		void endGpuTimer(VkCommandBuffer buff, GpuTimerId timer);
		bool getCompletedGpuTimers(GpuTimerFrameResults& results) const { return m_gpuTimers.getResults(results); }
		bool getGpuClockCalibration(GpuClockCalibration& calibration);

	private:

		bool createGpuTimerResources();
		void collectGpuTimers();
		uint64_t getTimestampMask() const;
		double getGpuNanosecondsPerTick() const;
		void setupCalibratedTimestamps();

		

		struct PhysicalDeviceInfos
		{
			std::vector<VkPhysicalDevice> devices;
			std::vector<PhysicalDeviceInfo> features;
			std::vector<std::vector<VkQueueFamilyProperties> > queueFamilyProperties;
			std::vector<std::vector<VkBool32>> supportsPresent;
		};


		struct SelectedDeviceConfiguration
		{
			uint32_t selectedPhysicalDeviceIndex;
			uint32_t graphicsQueueFamilyIndex;
			uint32_t computeQueueFamilyIndex;
			uint32_t transferQueueFamilyIndex;
		};

		void fetchInstanceExtensions(std::vector<VkExtensionProperties>& extensions);
		void fetchInstanceLayers(std::vector<VkLayerProperties>& layers);
		bool createInstance();
		void queryPhysicalDeviceInfos();
		void queryPresentInfosForSurface(VkSurfaceKHR surface);
		void selectPhysicalDevice(SelectedDeviceConfiguration& config);
		void loadExtensionFuncsInstance();
		void loadExtensionFuncsDevice();
		void printQueueFamilyCapabilities();

		bool createDevice(const SelectedDeviceConfiguration& config);

		const PhysicalDeviceInfo* getRequiredPhysicalDeviceFeatures();
		bool hasRequiredPhysicalDeviceFeatures(const PhysicalDeviceInfo& features);

		void deinitialize();

		GfxApiInitConfig m_gfxConfig;
		VkInstance m_instance;
		VkDevice m_device;
		VkSurfaceKHR m_surface;
		PhysicalDeviceInfos m_physicalDeviceInfos;
		uint32_t m_selectedPhysicalDeviceIndex;
		SubmissionThreadVk m_submissionThread;
		SubmissionThreadVk::SubmissionId m_lastSubmitId;
		VkExtensions m_extensionFuncs;

		QueueDefinitionVk m_copyQueue;
		QueueDefinitionVk m_computeQueue;
		QueueDefinitionVk m_graphicsQueue;

		ResourceManagerVk* m_resourceManager;
		RingSyncUtility m_syncUtility;

		//signaled by the frame's render submit for the readback copies to wait on, and the semaphore those copies
		//signal in turn, which the next frame's submit picks up so it does not stay dangling
		RingSyncUtility m_downloadSyncUtility;
		VkSemaphore m_pendingDownloadSemaphore;

		ResourceFormat m_selectedSwapChainFormat;

		GpuTimerFrameStore m_gpuTimers;
		VkQueryPool m_timestampQueryPool;
		std::vector<uint64_t> m_timestampResults;
		std::vector<uint64_t> m_timestamps;
		std::vector<uint8_t> m_timestampAvailability;
		//the calibrated timestamps extension the device was created with, nullptr without one
		const char* m_calibratedTimestampsExtension;
		bool m_qpcCalibrationSupported;
		bool m_debugUtilsEnabled;

		std::vector<VkCommandBuffer> m_submittedCommandBuffers;
		std::vector<SwapChainVk*> m_swapChainsToPresent;
		std::vector<VkSemaphore> m_semaphoresToSignal;
		std::vector<VkSemaphore> m_semaphoresToWait;
		struct SubmittedSwapChains 
		{
			SwapChainVk** swapchainsToPresent;
			size_t numberOfSwapchains;
			VkQueue presentQueue;
		} m_submittedSwapChainPresents;
	};



}
