#pragma once

#include <Gfx/GfxTypes.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/MeshInternal.h>
#include <Common/ImplPtr.h>
namespace YAPT
{
	class MeshToVertexInputLayoutMappingUtility
	{
	public:
		RENDERER_MODULE_INTERFACE MeshToVertexInputLayoutMappingUtility();
		RENDERER_MODULE_INTERFACE ~MeshToVertexInputLayoutMappingUtility();
		RENDERER_MODULE_INTERFACE MeshToVertexInputLayoutMappingUtility(MeshToVertexInputLayoutMappingUtility&&) noexcept;
		RENDERER_MODULE_INTERFACE MeshToVertexInputLayoutMappingUtility& operator=(MeshToVertexInputLayoutMappingUtility&&) noexcept;

		RENDERER_MODULE_INTERFACE bool generateMapping(const MeshLayoutInfo& info, AttributeSemantic* attributesToMap, size_t numberOfAttributes);

		RENDERER_MODULE_INTERFACE const VertexBufferDefinition* getVertexBufferDefinitions() const;
		RENDERER_MODULE_INTERFACE size_t getNumberOfVertexBufferDefinitions() const;
		RENDERER_MODULE_INTERFACE size_t getBufferIndexForDefinitionAtIndex(size_t index) const;

	private:
		struct Impl;
		ImplPtr<Impl> m_impl;
	};

}
