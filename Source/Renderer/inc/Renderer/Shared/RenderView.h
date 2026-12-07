#pragma once

#include <Gfx/GfxApi.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>
#include <Math/Math.h>
#include <Common/JobSystem.h>
#include <vector>

namespace YAPT
{
	class RenderObjectManager;
	class RenderView
	{
	public:

		RenderView(GfxApiHandle gfx);

		void setView(const mat4& view);
		RENDERER_MODULE_INTERFACE const mat4& getView() const;

		void setProjection(const mat4& proj);
		RENDERER_MODULE_INTERFACE const mat4& getProjection() const;

		RENDERER_MODULE_INTERFACE const mat4& getViewProjectionEngine() const;
		//platform clip space with standard depth (near 0, far 1), for uv space math such as the path tracer's camera rays
		RENDERER_MODULE_INTERFACE const mat4& getViewProjectionPlatform() const;
		RENDERER_MODULE_INTERFACE const mat4& getProjectionPlatform() const;
		//platform clip space with reversed-Z depth (near DEPTH_NEAR, far DEPTH_FAR), what the raster depth buffers store
		RENDERER_MODULE_INTERFACE const mat4& getViewProjectionRaster() const;

		void setNearFar(const vec2& nearFar);
		RENDERER_MODULE_INTERFACE const vec2& getNearFar() const;

		JobHandle issueViewDependantRenderObjectJobs(JobSystem& jobSystem, JobHandle dep, RenderObjectManager& renderObjectManager);

		void updatePerPerViewObjectGPUData();

		RENDERER_MODULE_INTERFACE BufferViewHandle getMVPBufferView() const;
		RENDERER_MODULE_INTERFACE size_t getMVPBufferPerEntrySize() const;

	private:

		struct CalculateMVPWorkItem
		{
			mat4 viewProj;
			mat4* mvpArray;
			mat4* worldMatrixArray;
			size_t count;
			
		};

		struct PerObjectPerViewGPUData
		{
			mat4 mvpMatrix;
		};

		void refreshInternal();

		GfxApiHandle m_gfx;

		mat4 m_viewEngine;
		mat4 m_projectionEngine;
		mat4 m_viewProjEngine;
		mat4 m_projectionPlatform;
		mat4 m_viewProjPlatform;
		mat4 m_viewProjRaster;
		vec2 m_nearFar;
		DynamicSizeGpuBufferHelper<PerObjectPerViewGPUData> m_gpuData;
		std::vector<mat4> m_renderObjectMVPs;
		std::vector<CalculateMVPWorkItem> m_calculateMVPWorkItems;
	};
}