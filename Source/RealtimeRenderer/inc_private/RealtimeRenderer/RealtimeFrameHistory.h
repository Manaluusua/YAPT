#pragma once

#include <Math/Math.h>

namespace YAPT
{
	class RenderView;

	//whether the realtime pipeline rendered the previous frame, and the camera it had there. Read in shaders with realtime/reprojection.hlsl
	class RealtimeFrameHistory
	{
	public:

		struct View
		{
			mat4 worldToClip; //raster (reversed-Z) view projection
			vec4 nearFar; //see RealtimeViewConstants
			vec3 cameraPosition;
			vec3 viewRays[3]; //see RealtimeViewConstants::prevViewRays
		};

		RealtimeFrameHistory();

		//the first step of RealtimeSceneResources::update, in every frame this pipeline renders.
		//keepsPixelSurfaces: RealtimeSurfaceStage::isUsed
		void beginFrame(uint64_t frameIndex, uvec2 renderResolution, const RenderView& view, bool keepsPixelSurfaces);

		//false: nothing from the previous frame may be used, and the previous view is the current one
		bool isValid() const { return m_invalidReason == nullptr; }
		const char* getInvalidReason() const { return m_invalidReason; }
		//false: distances and normals of the previous frame's pixels may not be read, also if the rest of the history is valid
		bool hasPixelSurfaces() const { return m_hasPixelSurfaces; }

		//false: every surface is where it was in the previous frame, all displacements are 0. Known after RealtimeSceneResources::update
		bool haveSurfacesMoved() const { return m_surfacesMoved; }
		void setSurfacesMoved(bool moved) { m_surfacesMoved = moved; }

		const View& getView() const { return m_view; }
		const View& getPreviousView() const { return m_previousView; }
		//exactly the identity while the camera stands still
		const mat4p& getClipToPreviousClip() const { return m_clipToPreviousClip; }

	private:

		const char* findInvalidReason(uint64_t frameIndex, uvec2 renderResolution) const;

		View m_view;
		View m_previousView;
		mat4p m_clipToPreviousClip;
		const char* m_invalidReason;
		uvec2 m_renderResolution;
		uint64_t m_frameIndex;
		bool m_hasRendered;
		bool m_surfacesMoved;
		bool m_keepsPixelSurfaces;
		bool m_hasPixelSurfaces;
	};
}
