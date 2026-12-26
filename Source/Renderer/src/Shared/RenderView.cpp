#include <Renderer/Shared/RenderView.h>
#include <Renderer/Shared/Utility/RenderAPIAbstractionUtility.h>

namespace YAPT
{

	RenderView::RenderView(GfxApiHandle gfx)
		:m_gfx(gfx)
	{

	}

	void RenderView::setView(const mat4& view)
	{
		m_viewEngine = view;
		refreshInternal();
	}
	const mat4& RenderView::getView() const
	{
		return m_viewEngine;
	}

	void RenderView::setProjection(const mat4& proj)
	{
		m_projectionEngine = proj;
		refreshInternal();
	}
	const mat4& RenderView::getProjection() const
	{
		return m_projectionEngine;
	}

	const mat4& RenderView::getViewProjectionEngine() const
	{
		return m_viewProjEngine;
	}
	const mat4& RenderView::getViewProjectionPlatform() const
	{
		return m_viewProjPlatform;
	}

	const mat4& RenderView::getProjectionPlatform() const
	{
		return m_projectionPlatform;
	}

	const mat4& RenderView::getViewProjectionRaster() const
	{
		return m_viewProjRaster;
	}

	void RenderView::setNearFar(const vec2& nearFar)
	{
		m_nearFar = nearFar;
	}
	const vec2& RenderView::getNearFar() const
	{
		return m_nearFar;
	}

	void RenderView::refreshInternal()
	{
		m_viewProjEngine = m_projectionEngine * m_viewEngine;

		m_projectionPlatform = fromCommonNDCtoPlatformSpecificNDC(m_gfx) * m_projectionEngine;
		m_viewProjPlatform = fromCommonNDCtoPlatformSpecificNDC(m_gfx) * m_viewProjEngine;
		m_viewProjRaster = fromCommonNDCtoPlatformReversedZNDC(m_gfx) * m_viewProjEngine;

	}
}
