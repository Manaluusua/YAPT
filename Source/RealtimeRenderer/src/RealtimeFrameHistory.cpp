#include <RealtimeRenderer/RealtimeFrameHistory.h>
#include <Renderer/Shared/RenderView.h>

namespace YAPT
{
	namespace
	{
		RealtimeFrameHistory::View makeView(const RenderView& view, vec2 renderResolution)
		{
			const mat4& projection = view.getProjection();
			const mat4 viewToWorld = glm::inverse(view.getView());
			const vec2& nearFar = view.getNearFar();

			RealtimeFrameHistory::View result;
			result.worldToClip = view.getViewProjectionRaster();
			result.nearFar = vec4(nearFar.x, nearFar.y, 0.5f * renderResolution.x * glm::abs(projection[0][0]), 0.5f * renderResolution.y * glm::abs(projection[1][1]));
			result.cameraPosition = vec3(viewToWorld[3]);

			//at view distance 1 one unit of GL style NDC (y up) is this far
			const vec3 ndcRight = vec3(viewToWorld[0]) / projection[0][0];
			const vec3 ndcUp = vec3(viewToWorld[1]) / projection[1][1];
			result.viewRays[0] = -vec3(viewToWorld[2]) + ndcRight * (projection[2][0] - 1.f) + ndcUp * (projection[2][1] + 1.f);
			result.viewRays[1] = ndcRight * (2.f / renderResolution.x);
			result.viewRays[2] = ndcUp * (-2.f / renderResolution.y);
			return result;
		}
	}

	RealtimeFrameHistory::RealtimeFrameHistory()
		:m_view{},
		m_previousView{},
		m_clipToPreviousClip(1.f),
		m_invalidReason("nothing was rendered"),
		m_renderResolution(0, 0),
		m_frameIndex(0),
		m_hasRendered(false),
		m_surfacesMoved(false),
		m_keepsPixelSurfaces(false),
		m_hasPixelSurfaces(false)
	{

	}

	void RealtimeFrameHistory::beginFrame(uint64_t frameIndex, uvec2 renderResolution, const RenderView& view, bool keepsPixelSurfaces)
	{
		m_invalidReason = findInvalidReason(frameIndex, renderResolution);
		m_hasPixelSurfaces = isValid() && keepsPixelSurfaces && m_keepsPixelSurfaces;
		m_keepsPixelSurfaces = keepsPixelSurfaces;
		m_hasRendered = true;
		m_surfacesMoved = false;
		m_frameIndex = frameIndex;
		m_renderResolution = renderResolution;

		const View current = makeView(view, vec2(renderResolution));
		m_previousView = isValid() ? m_view : current;
		m_view = current;
		//in double precision, because world positions far from the origin cancel out in the product
		m_clipToPreviousClip = m_previousView.worldToClip == m_view.worldToClip ? mat4p(1.f) :
			mat4p(glm::dmat4(m_previousView.worldToClip) * glm::inverse(glm::dmat4(m_view.worldToClip)));
	}

	const char* RealtimeFrameHistory::findInvalidReason(uint64_t frameIndex, uvec2 renderResolution) const
	{
		if (!m_hasRendered) return "first frame of the pipeline";
		if (frameIndex != m_frameIndex + 1) return "the pipeline did not render the previous frame";
		if (renderResolution != m_renderResolution) return "the render resolution changed";
		return nullptr;
	}
}
