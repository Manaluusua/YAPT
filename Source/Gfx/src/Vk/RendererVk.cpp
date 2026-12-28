#include <Gfx/Vk/RendererVk.h>
#include <Gfx/Vk/AccelerationStructureBuilderVk.h>
#include <Common/Profiler.h>
#include <Gfx/Vk/ResourceManagerVk.h>
#include <Common/Logger.h>
#include <Common/CommonUtilities.h>
#include <Gfx/Vk/SwapChainVk.h>
#include <string.h>

#define ENABLE_VK_DEBUG_LAYERS
#define PRINT_AVAILABLE_INSTANCE_EXTENSIONS
#define PRINT_AVAILABLE_INSTANCE_LAYERS
#define PRINT_QUEUE_FAMILY_PROPERTIES



#ifdef ENABLE_VK_DEBUG_LAYERS
VkDebugReportCallbackEXT s_debugCallback = NULL;
#endif

VKAPI_ATTR VkBool32 VKAPI_CALL dbgCallback(
	VkDebugReportFlagsEXT       flags,
	VkDebugReportObjectTypeEXT  objectType,
	uint64_t                    object,
	size_t                      location,
	int32_t                     messageCode,
	const char* pLayerPrefix,
	const char* pMessage,
	void* pUserData)
{
	YAPT_LOG_DEBUG("%s\n", pMessage);
	return VK_FALSE;  
}

namespace YAPT
{
	RendererVk::RendererVk(const GfxApiInitConfig& config)
		:m_gfxConfig(config),
		m_instance(VK_NULL_HANDLE),
		m_device(VK_NULL_HANDLE),
		m_surface(VK_NULL_HANDLE),
		m_resourceManager(nullptr),
		m_pendingDownloadSemaphore(VK_NULL_HANDLE),
		m_selectedPhysicalDeviceIndex(-1),
		m_timestampQueryPool(VK_NULL_HANDLE),
		m_calibratedTimestampsExtension(nullptr),
		m_qpcCalibrationSupported(false),
		m_debugUtilsEnabled(false)
	{

	}
	RendererVk::~RendererVk()
	{
		deinitialize();
	}

	

	void RendererVk::deinitialize()
	{
		m_submissionThread.deinitialize();

		if (m_resourceManager)
		{
			delete m_resourceManager;
			m_resourceManager = nullptr;
		}

		m_syncUtility.deinitialize();
		m_downloadSyncUtility.deinitialize();

		if (m_timestampQueryPool != VK_NULL_HANDLE)
		{
			vkDestroyQueryPool(m_device, m_timestampQueryPool, VK_ALLOC_CB);
			m_timestampQueryPool = VK_NULL_HANDLE;
		}

		if (m_device != VK_NULL_HANDLE)
		{
			vkDestroyDevice(m_device, nullptr);
			m_device = VK_NULL_HANDLE;
		}

		if (m_surface != VK_NULL_HANDLE)
		{
			vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
			m_surface = VK_NULL_HANDLE;
		}

#ifdef ENABLE_VK_DEBUG_LAYERS
		if (s_debugCallback != VK_NULL_HANDLE)
		{
			getVkExtFuncs().vkDestroyDebugReportCallbackEXT(m_instance, s_debugCallback, VK_ALLOC_CB);
		}
#endif

		if (m_instance != VK_NULL_HANDLE)
		{
			vkDestroyInstance(m_instance, nullptr);
			m_instance = VK_NULL_HANDLE;
		}

		
	}

	void RendererVk::prepare()
	{
		
		m_resourceManager->prepare();

	}
	void RendererVk::renderBegin()
	{
		YAPT_PROFILE_FUNCTION();
		VkSemaphore s = VK_NULL_HANDLE;
		if (m_syncUtility.getFrameCount() > 0)
		{
			size_t frameToSync = m_syncUtility.getFrameCount() - 1;
			s = m_syncUtility.getSemaphoreForFrameNumber(frameToSync);
		}

		m_resourceManager->flushPreFrameUploads(s);
		//Since our swapchain submit is currently a bit naive, we need to wait here to make sure that the submit thread has processed the request before we might be getting new calls to present swapchain
		while(m_submissionThread.isPending(m_lastSubmitId))
		{
			std::this_thread::sleep_for(std::chrono::microseconds(1));
		}
	}
	void RendererVk::executeBegin()
	{
		YAPT_PROFILE_FUNCTION();
		m_resourceManager->flushFrameUploads();
		m_resourceManager->prepareDownloads();
		m_syncUtility.waitForNextFrame();
		m_resourceManager->getAccelerationStructureBuilder()->startFrame();

		if (m_gpuTimers.isInitialized())
		{
			collectGpuTimers();
		}
	}
	void RendererVk::executeEnd()
	{
		YAPT_PROFILE_FUNCTION();
		//issue waits for uploads and swapchains before the commandlist submit
		//TODO: here we are making all commands wait for swapchain images being free. In reality, they are usually only needed at the very end. Should make the rendergraph somehow handle/detect this and break the submission so that the swapchain waits are only for before commandbuffers that need it. Need a mechanism to communicate this tho
		//also should maybe directly just submit to submitthread or call this differently to emphasize that these are just deferred commandlists to be submitted at the end of RG execution

		{
			auto addSemaphoreIfNotNull = [](Vector<VkSemaphore>& l, VkSemaphore sem)
			{
				if (sem != VK_NULL_HANDLE)
				{
					l.push_back(sem);
				}
			};

			addSemaphoreIfNotNull(m_semaphoresToSignal, m_syncUtility.getSemaphoreForThisFrame());
			

			for (size_t i = 0; i < m_swapChainsToPresent.size(); ++i)
			{
				addSemaphoreIfNotNull(m_semaphoresToWait, m_swapChainsToPresent[i]->getBeforeUsageSemaphoreCurrentFrame());
				addSemaphoreIfNotNull(m_semaphoresToSignal, m_swapChainsToPresent[i]->getAfterUsageSemaphoreCurrentFrame());
			}
			
			addSemaphoreIfNotNull(m_semaphoresToWait, m_resourceManager->getLastSignaledSemaphore());

			//nothing else consumes what the readback copies signal, so the next submit picks it up
			addSemaphoreIfNotNull(m_semaphoresToWait, m_pendingDownloadSemaphore);
			m_pendingDownloadSemaphore = VK_NULL_HANDLE;

			//the readbacks copy what this submit renders, so they get a signal of their own to wait on
			VkSemaphore downloadWaitSemaphore = VK_NULL_HANDLE;
			if (m_resourceManager->hasPendingDownloads())
			{
				downloadWaitSemaphore = m_downloadSyncUtility.getSemaphoreForThisFrame();
				addSemaphoreIfNotNull(m_semaphoresToSignal, downloadWaitSemaphore);
			}

			SubmissionThreadVk::Submission submission{};
			submission.commandLists = m_submittedCommandBuffers.data();
			submission.commandListsCount = m_submittedCommandBuffers.size();
			submission.semaphoresToWait = m_semaphoresToWait.data();
			submission.semaphoresToWaitCount = m_semaphoresToWait.size();
			submission.semaphoresToSignal = m_semaphoresToSignal.data();
			submission.semaphoresToSignalCount = m_semaphoresToSignal.size();
			submission.fenceToSignal = m_syncUtility.getFenceForThisFrame();

			m_submissionThread.submit(COMMANDQUEUETYPE_GRAPHICS, 0, submission);

			m_semaphoresToWait.clear();
			m_semaphoresToSignal.clear();
			m_submittedCommandBuffers.clear();

			m_resourceManager->clearLastSignaledSemaphore();

			if (downloadWaitSemaphore != VK_NULL_HANDLE)
			{
				VkSemaphore signaledSemaphore = VK_NULL_HANDLE;
				if (m_resourceManager->flushDownloads(&downloadWaitSemaphore, 1, signaledSemaphore))
				{
					m_pendingDownloadSemaphore = signaledSemaphore;
				}
			}
		}

		//quick and dirty present. Should in reality handle presents just like commandbuffers: add them to some sequential commandlist and process it with submits. 
		
		auto cb = [](void* ptr)
		{
			SubmittedSwapChains* sw = static_cast<SubmittedSwapChains*>(ptr);
			VkQueue presentQueue = sw->presentQueue;
			for (size_t i = 0; i < sw->numberOfSwapchains; ++i)
			{
				sw->swapchainsToPresent[i]->present(presentQueue);
			}
		};

		m_submittedSwapChainPresents.numberOfSwapchains = m_swapChainsToPresent.size();
		m_submittedSwapChainPresents.swapchainsToPresent = m_swapChainsToPresent.data();
		m_submittedSwapChainPresents.presentQueue = getGraphicsQueue().queue;

		m_lastSubmitId = m_submissionThread.issueCallback(cb, &m_submittedSwapChainPresents);
		
		m_swapChainsToPresent.clear();
		m_syncUtility.markThisFrameSyncDataIssued();
		m_syncUtility.nextFrame();
		m_downloadSyncUtility.nextFrame();
	}


	void RendererVk::waitForAllFramesDone()
	{
		auto lastSubmit = m_submissionThread.getLastSubmittedWorkId();
		while (m_submissionThread.isPending(lastSubmit)); 
		vkDeviceWaitIdle(getDevice());
	}


	void RendererVk::submitCommandLists(const VkCommandBuffer* buffers, size_t numberOfBuffers)
	{
		m_submittedCommandBuffers.reserve(m_submittedCommandBuffers.size() + numberOfBuffers);
		for (size_t i = 0; i < numberOfBuffers; ++i)
		{
			m_submittedCommandBuffers.push_back(buffers[i]);
		}
	}

	SwapChainVk* RendererVk::createSwapChain(const WindowSurfaceDefinition& windowSurface)
	{
		SwapChainVk* sc = SwapChainVk::createSwapChain(this, m_selectedSwapChainFormat, windowSurface.width, windowSurface.height, getFramePipelineLength(), m_surface);
		assert(sc && "Failed to create swapchain");
		return sc;
	}
	void RendererVk::destroySwapChain(SwapChainVk* swapChain)
	{
		delete swapChain;
	}
	void RendererVk::present(SwapChainVk* swapChain)
	{
		m_swapChainsToPresent.push_back(swapChain);
	}

	bool RendererVk::initialize()
	{
		bool success = false;
		if (createInstance())
		{
			if (m_gfxConfig.renderSurfaceHandle != YAPT_NULL_HANDLE)
			{
				m_surface = SwapChainVk::createVkSurface(m_instance, m_gfxConfig.renderSurfaceHandle);
			}

			queryPhysicalDeviceInfos();

			SelectedDeviceConfiguration config;
			selectPhysicalDevice(config);

			if (config.selectedPhysicalDeviceIndex != uint32_t(-1))
			{
				success = createDevice(config);
				m_selectedPhysicalDeviceIndex = config.selectedPhysicalDeviceIndex;
			}

		}

		if (success)
		{
			loadExtensionFuncsDevice();
			setupCalibratedTimestamps();

			SubmissionThreadVk::Configuration submitThreadConfig;
			Vector<VkQueue> queues[COMMANDQUEUETYPE_COUNT];
			Vector<uint32_t> queueFamilies[COMMANDQUEUETYPE_COUNT];
			queues[COMMANDQUEUETYPE_GRAPHICS].push_back(m_graphicsQueue.queue);
			queues[COMMANDQUEUETYPE_COMPUTE].push_back(m_computeQueue.queue);
			queues[COMMANDQUEUETYPE_COPY].push_back(m_copyQueue.queue);

			queueFamilies[COMMANDQUEUETYPE_GRAPHICS].push_back(m_graphicsQueue.queueFamilyIndex);
			queueFamilies[COMMANDQUEUETYPE_COMPUTE].push_back(m_computeQueue.queueFamilyIndex);
			queueFamilies[COMMANDQUEUETYPE_COPY].push_back(m_copyQueue.queueFamilyIndex);


			for (size_t i = 0; i < COMMANDQUEUETYPE_COUNT; ++i)
			{
				submitThreadConfig.numberOfQueues[i] = queues[i].size();
				submitThreadConfig.queues[i] = queues[i].data();
				submitThreadConfig.queueFamily[i] = queueFamilies[i].data();
			}
			//TODO: fill
			m_submissionThread.initialize(submitThreadConfig);

			m_resourceManager = new ResourceManagerVk(m_physicalDeviceInfos.devices[m_selectedPhysicalDeviceIndex], m_instance, getVkExtFuncs(), m_submissionThread, m_copyQueue,  m_device, m_gfxConfig.pipelineLength);
			m_syncUtility.initialize(m_device, m_gfxConfig.pipelineLength, true, true);
			m_downloadSyncUtility.initialize(m_device, m_gfxConfig.pipelineLength, false, true);
			m_pendingDownloadSemaphore = VK_NULL_HANDLE;
		}

		if (success)
		{
			m_selectedSwapChainFormat =  SwapChainVk::getPreferredSurfaceFormat(this, m_surface);
		}

		return success;
	}


	void RendererVk::fetchInstanceExtensions(Vector<VkExtensionProperties>& extensions)
	{
		uint32_t extCount = 0;
		VkResult res = vkEnumerateInstanceExtensionProperties(NULL, &extCount, NULL);
		checkForVkError(res);

		extensions.resize(extCount);

		res = vkEnumerateInstanceExtensionProperties(NULL, &extCount, extensions.data());
		checkForVkError(res);
	}

	void RendererVk::fetchInstanceLayers(Vector<VkLayerProperties>& layers)
	{
		uint32_t layerCount = 0;
		VkResult res = vkEnumerateInstanceLayerProperties(&layerCount, NULL);
		checkForVkError(res);

		layers.resize(layerCount);

		res = vkEnumerateInstanceLayerProperties(&layerCount, layers.data());
		checkForVkError(res);
	}

	bool RendererVk::createInstance()
	{
		Vector<VkExtensionProperties> availableExtensions;
		fetchInstanceExtensions(availableExtensions);

		Vector<VkLayerProperties> availableLayers;
		fetchInstanceLayers(availableLayers);

#ifdef PRINT_AVAILABLE_INSTANCE_EXTENSIONS
		{
			for (size_t i = 0; i < availableExtensions.size(); i++) 
			{
				YAPT_LOG_DEBUG("Instance extension %s found", availableExtensions[i].extensionName);
			}
		}
#endif

#ifdef PRINT_AVAILABLE_INSTANCE_LAYERS
		{
			for (size_t i = 0; i < availableLayers.size(); i++)
			{
				YAPT_LOG_DEBUG("Instance layer %s found", availableLayers[i].layerName);
			}
		}
#endif

		VkApplicationInfo appInfo = {};
		appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
		appInfo.pApplicationName = "YAPT";
		appInfo.engineVersion = 1;
		appInfo.apiVersion = VK_API_VERSION_1_2;

		Vector<const char*> instanceExtensions = 
		{
	#ifdef ENABLE_VK_DEBUG_LAYERS
			VK_EXT_DEBUG_REPORT_EXTENSION_NAME,
	#endif        
			VK_KHR_SURFACE_EXTENSION_NAME,
			VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
		};

		//debug labels around the render graph nodes
		m_debugUtilsEnabled = false;
		for (const VkExtensionProperties& extension : availableExtensions)
		{
			if (strcmp(extension.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
			{
				instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
				m_debugUtilsEnabled = true;
				break;
			}
		}


		Vector <const char*>instanceLayers =
		{
#ifdef ENABLE_VK_DEBUG_LAYERS    
			"VK_LAYER_KHRONOS_validation"
#endif
		};

		VkInstanceCreateInfo instanceInfo = {};
		instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
		instanceInfo.pApplicationInfo = &appInfo;
  
		instanceInfo.enabledLayerCount = (uint32_t)instanceLayers.size();
		instanceInfo.ppEnabledLayerNames = instanceLayers.data();

		instanceInfo.enabledExtensionCount = (uint32_t)instanceExtensions.size();
		instanceInfo.ppEnabledExtensionNames = instanceExtensions.data();

		VkResult res = vkCreateInstance(&instanceInfo, NULL, &m_instance);
		checkForVkError(res);

		loadExtensionFuncsInstance();

#ifdef ENABLE_VK_DEBUG_LAYERS

		VkDebugReportCallbackCreateInfoEXT callbackCreateInfo;
		callbackCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_REPORT_CREATE_INFO_EXT;
		callbackCreateInfo.pNext = NULL;
		callbackCreateInfo.flags = VK_DEBUG_REPORT_ERROR_BIT_EXT | VK_DEBUG_REPORT_WARNING_BIT_EXT | VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT;
		callbackCreateInfo.pfnCallback = &dbgCallback;
		callbackCreateInfo.pUserData = NULL;

		res = m_extensionFuncs.vkCreateDebugReportCallbackEXT(m_instance, &callbackCreateInfo, NULL, &s_debugCallback);
		checkForVkError(res);
#endif    
		return true;
	}

	void RendererVk::queryPhysicalDeviceInfos()
	{
		uint32_t deviceCount = 0;

		VkResult res = vkEnumeratePhysicalDevices(m_instance, &deviceCount, NULL);
		checkForVkError(res);

		m_physicalDeviceInfos.devices.resize(deviceCount);
		m_physicalDeviceInfos.features.resize(deviceCount);
		m_physicalDeviceInfos.queueFamilyProperties.resize(deviceCount);
		m_physicalDeviceInfos.supportsPresent.resize(deviceCount);
		

		res = vkEnumeratePhysicalDevices(m_instance, &deviceCount, m_physicalDeviceInfos.devices.data());
		checkForVkError(res);


		for (uint32_t deviceIndex = 0; deviceIndex < deviceCount; deviceIndex++) {

			uint32_t queueFamilyCount;

			const VkPhysicalDevice& physicalDevice = m_physicalDeviceInfos.devices[deviceIndex];
			vkGetPhysicalDeviceProperties2(physicalDevice, &m_physicalDeviceInfos.features[deviceIndex].deviceProperties2);
			vkGetPhysicalDeviceFeatures2(physicalDevice, &m_physicalDeviceInfos.features[deviceIndex].baseFeatures);
			
			vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, NULL);


			Vector<VkQueueFamilyProperties>& queueFamilyProps = m_physicalDeviceInfos.queueFamilyProperties[deviceIndex];
			queueFamilyProps.resize(queueFamilyCount);
			vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, queueFamilyProps.data());


			//check for present support
			Vector<VkBool32>& queueFamilyPresentSupport = m_physicalDeviceInfos.supportsPresent[deviceIndex];
			queueFamilyPresentSupport.resize(queueFamilyCount, VK_FALSE);
			if (m_surface != VK_NULL_HANDLE)
			{
				for (uint32_t queueFamilyIndex = 0; queueFamilyIndex < queueFamilyCount; queueFamilyIndex++)
				{
					res = vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, queueFamilyIndex, m_surface, &(queueFamilyPresentSupport[queueFamilyIndex]));
					checkForVkError(res);
				}
			}
		}
	}

	

	void RendererVk::selectPhysicalDevice(SelectedDeviceConfiguration& config)
	{
#ifdef PRINT_QUEUE_FAMILY_PROPERTIES
		printQueueFamilyCapabilities();
#endif
		
		bool needPresent = m_surface != VK_NULL_HANDLE;

		auto findQueueFamilyIndex = [this](uint32_t deviceIndex, const size_t* reservedQueues, VkFlags queueFlags, VkFlags flagsIgnoredInExactMatch, bool needsExactFlagsMatch, bool needsToSupportPresent) -> size_t
		{
			for (size_t queueFamilyIndex = 0; queueFamilyIndex < m_physicalDeviceInfos.queueFamilyProperties[deviceIndex].size(); ++queueFamilyIndex)
			{
				const VkQueueFamilyProperties& prop = m_physicalDeviceInfos.queueFamilyProperties[deviceIndex][queueFamilyIndex];
				VkQueueFlags flags = prop.queueFlags;

				if (needsToSupportPresent)
				{
					if (!m_physicalDeviceInfos.supportsPresent[deviceIndex][queueFamilyIndex])
					{
						continue;
					}
				}

				if (needsExactFlagsMatch)
				{
					VkFlags f = flags & (~flagsIgnoredInExactMatch);

					if (f == queueFlags)
					{
						if (reservedQueues[queueFamilyIndex] < prop.queueCount)
						{
							return queueFamilyIndex;
						}
					}
				}
				else
				{
					if ((flags & queueFlags) == queueFlags)
					{
						if (reservedQueues[queueFamilyIndex] < prop.queueCount)
						{
							return queueFamilyIndex;
						}
					}
				}
			}

			return ~0;
		};

		Vector<size_t> reservedQueues;
		config.selectedPhysicalDeviceIndex = uint32_t(-1);
		for (uint32_t deviceIndex = 0; deviceIndex < m_physicalDeviceInfos.devices.size(); ++deviceIndex) 
		{
			//check for device features support
			if (!hasRequiredPhysicalDeviceFeatures(m_physicalDeviceInfos.features[deviceIndex]))
			{
				continue;
			}

			//check for RT support (implies support for descriptorIndexing and bufferDeviceAddress )
			reservedQueues.clear();
			reservedQueues.resize(m_physicalDeviceInfos.queueFamilyProperties[deviceIndex].size(), 0);

			//graphics, one for now
			size_t graphicsQueueFamilyIndex = findQueueFamilyIndex(deviceIndex, reservedQueues.data(), VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT, VK_QUEUE_SPARSE_BINDING_BIT, false, needPresent);
			if (graphicsQueueFamilyIndex == ~0)
			{
				continue;
			}
			reservedQueues[graphicsQueueFamilyIndex] += 1;
			
			//compute
			size_t computeQueueFamilyIndex = findQueueFamilyIndex(deviceIndex, reservedQueues.data(), VK_QUEUE_COMPUTE_BIT, VK_QUEUE_SPARSE_BINDING_BIT, true, false);

			if (computeQueueFamilyIndex == ~0)
			{
				computeQueueFamilyIndex = findQueueFamilyIndex(deviceIndex, reservedQueues.data(), VK_QUEUE_COMPUTE_BIT, VK_QUEUE_SPARSE_BINDING_BIT, false, false);
				if (computeQueueFamilyIndex == ~0)
				{
					continue;
				}
			}
			reservedQueues[computeQueueFamilyIndex] += 1;

			//copy
			size_t copyQueueFamilyIndex = findQueueFamilyIndex(deviceIndex, reservedQueues.data(), VK_QUEUE_TRANSFER_BIT, VK_QUEUE_SPARSE_BINDING_BIT, true, false);

			if (copyQueueFamilyIndex == ~0)
			{
				copyQueueFamilyIndex = findQueueFamilyIndex(deviceIndex, reservedQueues.data(), VK_QUEUE_TRANSFER_BIT, VK_QUEUE_SPARSE_BINDING_BIT, false, false);
				if (copyQueueFamilyIndex == ~0)
				{
					continue;
				}
			}
			reservedQueues[copyQueueFamilyIndex] += 1;

			config.graphicsQueueFamilyIndex = (uint32_t)graphicsQueueFamilyIndex;
			config.computeQueueFamilyIndex = (uint32_t)computeQueueFamilyIndex;
			config.transferQueueFamilyIndex = (uint32_t)copyQueueFamilyIndex;

			config.selectedPhysicalDeviceIndex = (uint32_t)deviceIndex;
			break;
		}

#ifdef PRINT_QUEUE_FAMILY_PROPERTIES
		if (config.selectedPhysicalDeviceIndex != uint32_t(-1))
		{
			YAPT_LOG_DEBUG("Selected device %d", config.selectedPhysicalDeviceIndex);
		}
		else
		{
			YAPT_LOG_DEBUG("Failed to find suitable VkPhysicalDevice");
		}
#endif

	}

	void RendererVk::printQueueFamilyCapabilities()
	{
		for (size_t deviceIndex = 0; deviceIndex < m_physicalDeviceInfos.devices.size(); ++deviceIndex)
		{
			YAPT_LOG_DEBUG("Found device %s with %d queue families", m_physicalDeviceInfos.features[deviceIndex].deviceProperties2.properties.deviceName, m_physicalDeviceInfos.queueFamilyProperties[deviceIndex].size());
			for (size_t queueFamilyIndex = 0; queueFamilyIndex < m_physicalDeviceInfos.queueFamilyProperties[deviceIndex].size(); ++queueFamilyIndex)
			{
				VkQueueFamilyProperties& prop = m_physicalDeviceInfos.queueFamilyProperties[deviceIndex][queueFamilyIndex];
				
				VkQueueFlags flags = prop.queueFlags;

				YAPT_LOG_DEBUG("Queue family index %d has %d queues and supports: %s%s%s%s",
					queueFamilyIndex, prop.queueCount,
					(flags & VK_QUEUE_GRAPHICS_BIT) ? "Graphics " : " ",
					(flags & VK_QUEUE_COMPUTE_BIT) ? "Compute " : " ",
					(flags & VK_QUEUE_TRANSFER_BIT) ? "Transfer " : " ",
					(flags & VK_QUEUE_SPARSE_BINDING_BIT) ? "Sparse binding " : " ");

	
			}

		}
	}

	void RendererVk::loadExtensionFuncsInstance()
	{
		m_extensionFuncs.loadExtensionFuncsInstance(m_instance, m_debugUtilsEnabled);
	}

	void RendererVk::loadExtensionFuncsDevice()
	{
		m_extensionFuncs.loadExtensionFuncsDevice(m_device);
	}

	bool RendererVk::createDevice(const SelectedDeviceConfiguration& config)
	{
		bool needsSwapChain = m_surface != VK_NULL_HANDLE;

		float queuePriorities[3] = { 1.f, 1.f, 1.f };

		Vector<VkDeviceQueueCreateInfo> queueInfo;
		uint32_t graphicsQueueIndex = 0;
		uint32_t computeQueueIndex = 0;
		uint32_t copyQueueIndex = 0;


		{
			VkDeviceQueueCreateInfo info{};

			info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
			info.queueFamilyIndex = config.graphicsQueueFamilyIndex;
			info.queueCount = 1;
			info.pQueuePriorities = queuePriorities;

			if (config.graphicsQueueFamilyIndex == config.computeQueueFamilyIndex)
			{
				computeQueueIndex = info.queueCount;
				++info.queueCount;
			}

			if (config.graphicsQueueFamilyIndex == config.transferQueueFamilyIndex)
			{
				copyQueueIndex = info.queueCount;
				++info.queueCount;
			}

			queueInfo.push_back(info);
		}

		
		if (config.graphicsQueueFamilyIndex != config.computeQueueFamilyIndex)
		{
			VkDeviceQueueCreateInfo info{};

			info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
			info.queueFamilyIndex = config.computeQueueFamilyIndex;
			info.queueCount = 1;
			info.pQueuePriorities = queuePriorities;

			if (config.computeQueueFamilyIndex == config.transferQueueFamilyIndex)
			{
				copyQueueIndex = info.queueCount;
				++info.queueCount;
			}
			queueInfo.push_back(info);
		}

		if (config.graphicsQueueFamilyIndex != config.transferQueueFamilyIndex && config.computeQueueFamilyIndex != config.transferQueueFamilyIndex)
		{
			VkDeviceQueueCreateInfo info{};

			info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
			info.queueFamilyIndex = config.transferQueueFamilyIndex;
			info.queueCount = 1;
			info.pQueuePriorities = queuePriorities;

			queueInfo.push_back(info);
		}


		Vector<const char*> extensions
		{
			VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
			VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME,
			VK_KHR_RAY_QUERY_EXTENSION_NAME, //need this because DXC handles acceleration structures as needing rayquery instead of raytracing pipeline like before (and this extension is not present with emulation).
			VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
			VK_KHR_SPIRV_1_4_EXTENSION_NAME,
			VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME

		};

		Vector<const char*> layers
		{
			
		};

		if (needsSwapChain)
		{
			extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
		}

		//optional, lets the GPU timers be put on the CPU timeline
		{
			VkPhysicalDevice physicalDevice = m_physicalDeviceInfos.devices[config.selectedPhysicalDeviceIndex];
			uint32_t availableCount = 0;
			vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &availableCount, nullptr);
			Vector<VkExtensionProperties> available(availableCount);
			vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &availableCount, available.data());

			auto isAvailable = [&available](const char* name)
			{
				for (const VkExtensionProperties& p : available)
				{
					if (strcmp(p.extensionName, name) == 0)
					{
						return true;
					}
				}
				return false;
			};

			if (isAvailable(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))
			{
				m_calibratedTimestampsExtension = VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
			}
			else if (isAvailable(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))
			{
				m_calibratedTimestampsExtension = VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
			}
			if (m_calibratedTimestampsExtension)
			{
				extensions.push_back(m_calibratedTimestampsExtension);
			}
		}

		VkDeviceCreateInfo devInfo = {};
		devInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
		devInfo.enabledExtensionCount = (uint32_t)extensions.size();
		devInfo.ppEnabledExtensionNames = extensions.data();
		devInfo.enabledLayerCount = (uint32_t)layers.size();
		devInfo.ppEnabledLayerNames = layers.data();
		devInfo.queueCreateInfoCount = (uint32_t)queueInfo.size();
		devInfo.pQueueCreateInfos = queueInfo.data();
		
		//TODO: enable required features
		devInfo.pNext = getRequiredPhysicalDeviceFeatures();


		VkResult res = vkCreateDevice(m_physicalDeviceInfos.devices[config.selectedPhysicalDeviceIndex], &devInfo, NULL, &m_device);
		bool success = res == VK_SUCCESS;
		if (success)
		{
			m_copyQueue.queueFamilyIndex = config.transferQueueFamilyIndex;
			m_graphicsQueue.queueFamilyIndex = config.graphicsQueueFamilyIndex;
			m_computeQueue.queueFamilyIndex = config.computeQueueFamilyIndex;

			m_copyQueue.queueIndex = copyQueueIndex;
			m_graphicsQueue.queueIndex = graphicsQueueIndex;
			m_computeQueue.queueIndex = computeQueueIndex;

			m_copyQueue.props = m_physicalDeviceInfos.queueFamilyProperties[config.selectedPhysicalDeviceIndex][m_copyQueue.queueFamilyIndex];
			m_graphicsQueue.props = m_physicalDeviceInfos.queueFamilyProperties[config.selectedPhysicalDeviceIndex][m_graphicsQueue.queueFamilyIndex];
			m_computeQueue.props = m_physicalDeviceInfos.queueFamilyProperties[config.selectedPhysicalDeviceIndex][m_computeQueue.queueFamilyIndex];

			vkGetDeviceQueue(m_device, m_copyQueue.queueFamilyIndex, m_copyQueue.queueIndex, &m_copyQueue.queue);
			vkGetDeviceQueue(m_device, m_graphicsQueue.queueFamilyIndex, m_graphicsQueue.queueIndex, &m_graphicsQueue.queue);
			vkGetDeviceQueue(m_device, m_computeQueue.queueFamilyIndex, m_computeQueue.queueIndex, &m_computeQueue.queue);
		}
		return checkForVkError(res);
	}

	const RendererVk::PhysicalDeviceInfo* RendererVk::getRequiredPhysicalDeviceFeatures()
	{
		static PhysicalDeviceInfo f;


		//vanilla vulkan features
		f.baseFeatures.features.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
		f.baseFeatures.features.shaderStorageBufferArrayDynamicIndexing = VK_TRUE;
		f.baseFeatures.features.shaderStorageImageArrayDynamicIndexing = VK_TRUE;
		f.baseFeatures.features.shaderUniformBufferArrayDynamicIndexing = VK_TRUE;
		f.baseFeatures.features.shaderStorageImageReadWithoutFormat = VK_TRUE;
		f.baseFeatures.features.shaderFloat64 = VK_TRUE;
		f.baseFeatures.features.shaderInt64 = VK_TRUE;
		f.baseFeatures.features.multiDrawIndirect = VK_TRUE;
		f.baseFeatures.features.drawIndirectFirstInstance = VK_TRUE;
		//shadow pages clip their draws to the page with SV_ClipDistance
		f.baseFeatures.features.shaderClipDistance = VK_TRUE;
		f.baseFeatures.features.samplerAnisotropy = VK_TRUE;



		//Vk 1.1 features: BaseInstance/BaseVertex (SV_StartInstanceLocation/SV_StartVertexLocation)
		f.physicalDeviceVk11Features.shaderDrawParameters = VK_TRUE;

		//Vk 1.2 features
		f.physicalDeviceVk12Features.bufferDeviceAddress = VK_TRUE;
		f.physicalDeviceVk12Features.drawIndirectCount = VK_TRUE;
		f.physicalDeviceVk12Features.shaderInputAttachmentArrayDynamicIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderUniformTexelBufferArrayDynamicIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderStorageTexelBufferArrayDynamicIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderUniformBufferArrayNonUniformIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderInputAttachmentArrayNonUniformIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderUniformTexelBufferArrayNonUniformIndexing = VK_TRUE;
		f.physicalDeviceVk12Features.shaderStorageTexelBufferArrayNonUniformIndexing = VK_TRUE;
		//f.descIndexingFeatures.descriptorBindingUniformBufferUpdateAfterBind = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingStorageBufferUpdateAfterBind = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingUniformTexelBufferUpdateAfterBind = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingStorageTexelBufferUpdateAfterBind = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingPartiallyBound = VK_TRUE;
		f.physicalDeviceVk12Features.descriptorBindingVariableDescriptorCount = VK_TRUE;
		f.physicalDeviceVk12Features.runtimeDescriptorArray = VK_TRUE;
		//GPU timer queries are reset on the host
		f.physicalDeviceVk12Features.hostQueryReset = VK_TRUE;

		//accstruct
		f.accelerationStructureFeatures.accelerationStructure = VK_TRUE;
		f.accelerationStructureFeatures.accelerationStructureCaptureReplay = m_gfxConfig.enableGPUDebugCapture ? VK_TRUE : VK_FALSE;
		
		//rt pipeline features
		f.rayTracePipelineFeatures.rayTracingPipeline = VK_TRUE;
		f.rayTracePipelineFeatures.rayTracingPipelineShaderGroupHandleCaptureReplay = m_gfxConfig.enableGPUDebugCapture ? VK_TRUE : VK_FALSE;
		f.rayQueryFeatures.rayQuery = VK_TRUE;

		
		return &f;
	}

	bool RendererVk::hasRequiredPhysicalDeviceFeatures(const RendererVk::PhysicalDeviceInfo& features)
	{
		//TODO: actually check all the required elements
		bool gpuCaptureEnabled = m_gfxConfig.enableGPUDebugCapture;
		if (
			features.baseFeatures.features.shaderSampledImageArrayDynamicIndexing &&
			features.baseFeatures.features.shaderStorageBufferArrayDynamicIndexing &&
			features.baseFeatures.features.shaderStorageImageArrayDynamicIndexing &&
			features.baseFeatures.features.shaderUniformBufferArrayDynamicIndexing &&
			features.baseFeatures.features.shaderStorageImageReadWithoutFormat &&
			features.baseFeatures.features.multiDrawIndirect &&
			features.baseFeatures.features.drawIndirectFirstInstance &&
			features.baseFeatures.features.shaderClipDistance &&
			features.baseFeatures.features.samplerAnisotropy &&
			features.physicalDeviceVk11Features.shaderDrawParameters &&
			features.physicalDeviceVk12Features.drawIndirectCount &&
			features.rayQueryFeatures.rayQuery &&
			features.rayTracePipelineFeatures.rayTracingPipeline &&
			features.physicalDeviceVk12Features.bufferDeviceAddress &&
			features.physicalDeviceVk12Features.hostQueryReset &&
			(features.rayTracePipelineFeatures.rayTracingPipelineShaderGroupHandleCaptureReplay || !gpuCaptureEnabled)
			)
		{
			return true;
		}
		return false;

	}

	void RendererVk::setupCalibratedTimestamps()
	{
		m_qpcCalibrationSupported = false;
		if (!m_calibratedTimestampsExtension)
		{
			return;
		}

		bool khr = strcmp(m_calibratedTimestampsExtension, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) == 0;
		m_extensionFuncs.loadCalibratedTimestampFuncs(m_instance, m_device, khr);
		if (!m_extensionFuncs.vkGetPhysicalDeviceCalibrateableTimeDomains || !m_extensionFuncs.vkGetCalibratedTimestamps)
		{
			return;
		}

		uint32_t domainCount = 0;
		m_extensionFuncs.vkGetPhysicalDeviceCalibrateableTimeDomains(getPhysicalDevice(), &domainCount, nullptr);
		Vector<VkTimeDomainKHR> domains(domainCount);
		m_extensionFuncs.vkGetPhysicalDeviceCalibrateableTimeDomains(getPhysicalDevice(), &domainCount, domains.data());

		bool hasDevice = false;
		bool hasQpc = false;
		for (VkTimeDomainKHR domain : domains)
		{
			hasDevice |= domain == VK_TIME_DOMAIN_DEVICE_KHR;
			hasQpc |= domain == VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR;
		}
		m_qpcCalibrationSupported = hasDevice && hasQpc;
	}

	uint64_t RendererVk::getTimestampMask() const
	{
		uint32_t validBits = m_graphicsQueue.props.timestampValidBits;
		return validBits >= 64 ? ~uint64_t(0) : (uint64_t(1) << validBits) - 1;
	}

	double RendererVk::getGpuNanosecondsPerTick() const
	{
		return (double)getPhysicalDeviceInfo().deviceProperties2.properties.limits.timestampPeriod;
	}

	bool RendererVk::createGpuTimerResources()
	{
		if (m_graphicsQueue.props.timestampValidBits == 0)
		{
			YAPT_LOG_WARNING("The graphics queue does not support timestamps, GPU timers stay disabled");
			return false;
		}

		uint32_t slotCount = (uint32_t)m_gfxConfig.pipelineLength;
		uint32_t queryCount = slotCount * GpuTimerFrameStore::QUERIES_PER_FRAME;

		VkQueryPoolCreateInfo info{};
		info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
		info.queryType = VK_QUERY_TYPE_TIMESTAMP;
		info.queryCount = queryCount;
		if (vkCreateQueryPool(m_device, &info, VK_ALLOC_CB, &m_timestampQueryPool) != VK_SUCCESS)
		{
			YAPT_LOG_ERROR("Failed to create the GPU timer query pool, GPU timers stay disabled");
			m_timestampQueryPool = VK_NULL_HANDLE;
			return false;
		}
		vkResetQueryPool(m_device, m_timestampQueryPool, 0, queryCount);

		m_gpuTimers.initialize(slotCount);
		return true;
	}

	void RendererVk::setGpuTimersEnabled(bool enabled)
	{
		if (enabled && !m_gpuTimers.isInitialized() && !createGpuTimerResources())
		{
			return;
		}
		m_gpuTimers.setEnabled(enabled);
	}

	//bottom of pipe for both, so the timers of consecutive work do not overlap
	GpuTimerId RendererVk::beginGpuTimer(VkCommandBuffer buff, const char* name)
	{
		uint32_t query;
		GpuTimerId timer = m_gpuTimers.beginTimer(name, query);
		if (timer != INVALID_GPU_TIMER)
		{
			vkCmdWriteTimestamp(buff, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_timestampQueryPool, query);
		}
		return timer;
	}

	void RendererVk::endGpuTimer(VkCommandBuffer buff, GpuTimerId timer)
	{
		uint32_t query;
		if (m_gpuTimers.endTimer(timer, query))
		{
			vkCmdWriteTimestamp(buff, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_timestampQueryPool, query);
		}
	}

	bool RendererVk::getGpuClockCalibration(GpuClockCalibration& calibration)
	{
		if (!m_qpcCalibrationSupported)
		{
			return false;
		}

		VkCalibratedTimestampInfoKHR infos[2]{};
		infos[0].sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR;
		infos[0].timeDomain = VK_TIME_DOMAIN_DEVICE_KHR;
		infos[1].sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR;
		infos[1].timeDomain = VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR;
		uint64_t timestamps[2] = {};
		uint64_t maxDeviation = 0;
		if (m_extensionFuncs.vkGetCalibratedTimestamps(m_device, 2, infos, timestamps, &maxDeviation) != VK_SUCCESS)
		{
			return false;
		}

		calibration.gpuTicks = timestamps[0] & getTimestampMask();
		calibration.cpuQpcTicks = timestamps[1];
		calibration.nanosecondsPerTick = getGpuNanosecondsPerTick();
		return true;
	}

	void RendererVk::collectGpuTimers()
	{
		//the frame that used this slot before was waited for when the previous frame ended
		size_t frameNumber = m_syncUtility.getFrameCount();
		uint32_t slot = (uint32_t)(frameNumber % m_gpuTimers.getSlotCount());
		uint32_t queryCount = m_gpuTimers.getTimerCount(slot) * 2;

		const uint64_t* timestamps = nullptr;
		if (queryCount > 0)
		{
			uint32_t firstQuery = m_gpuTimers.getFirstQuery(slot);
			m_timestampResults.resize(queryCount * 2);
			VkResult res = vkGetQueryPoolResults(m_device, m_timestampQueryPool, firstQuery, queryCount, m_timestampResults.size() * sizeof(uint64_t), m_timestampResults.data(),
				2 * sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);

			if (res == VK_SUCCESS || res == VK_NOT_READY)
			{
				uint64_t mask = getTimestampMask();
				m_timestamps.resize(queryCount);
				m_timestampAvailability.resize(queryCount);
				for (uint32_t i = 0; i < queryCount; ++i)
				{
					m_timestamps[i] = m_timestampResults[i * 2] & mask;
					m_timestampAvailability[i] = m_timestampResults[i * 2 + 1] != 0 ? 1 : 0;
				}
				timestamps = m_timestamps.data();
			}
			vkResetQueryPool(m_device, m_timestampQueryPool, firstQuery, queryCount);
		}

		m_gpuTimers.collect(slot, timestamps, m_timestampAvailability.data(), getGpuNanosecondsPerTick());
		m_gpuTimers.beginFrame(slot, frameNumber);
	}

}