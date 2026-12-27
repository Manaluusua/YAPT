#pragma once

#include <Gfx/Vk/ResourceHandlesVk.h>
#include <Gfx/Vk/SyncUtilities.h>
#include <Common/Vector.h>

namespace YAPT
{
	class RendererVk;

	class SwapChainVk
	{
	public:
		static VkSurfaceKHR createVkSurface(VkInstance instance, YaptRenderSurfaceHandle handle);
		static SwapChainVk* createSwapChain(RendererVk* rendererVk, ResourceFormat format, size_t width, size_t height, size_t numberOfImages, VkSurfaceKHR surface);
		static ResourceFormat getPreferredSurfaceFormat(RendererVk* rendererVk, VkSurfaceKHR surface);

		~SwapChainVk();

		void acquireNextFrame();
		VkSemaphore getBeforeUsageSemaphoreCurrentFrame() const;
		VkSemaphore getAfterUsageSemaphoreCurrentFrame() const;
		TextureHandleVk* getTextureHandleCurrentFrame() const;
		ResourceFormat getSelectedFormat() const { return m_yaptFormat; }

		void present(VkQueue presentQueue);

	private:
		SwapChainVk(RendererVk* rendererVk, VkSurfaceFormatKHR surfaceFormat, ResourceFormat yaptFormat, VkPresentModeKHR presentMode, uint32_t width, uint32_t height, VkSwapchainKHR swapChain);

		Vector<VkImage> m_swapChainImages;
		Vector<TextureHandleVk*> m_textureHandles;
		RingSyncUtility m_beforeUsageSemaphores;
		RingSyncUtility m_afterUsageSemaphores;
		VkDevice m_device;
		VkSurfaceFormatKHR m_surfaceFormat;
		VkPresentModeKHR m_presentMode;
		VkSwapchainKHR m_swapChain;
		uint32_t m_width;
		uint32_t m_height;
		uint32_t m_currentImageIndex;
		ResourceFormat m_yaptFormat;
		bool m_imageAcquired;
	};

	



}