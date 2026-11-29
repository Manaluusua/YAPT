#include <Renderer/Shared/Utility/RenderUtility.h>
#include <assert.h>
#include <vector>
#include <algorithm>
namespace YAPT
{
	struct MeshToVertexInputLayoutMappingUtility::Impl
	{
		std::vector<size_t> m_vertexBufferDefinitionToBufferIndexMapping;
		std::vector<VertexBufferDefinition> m_vertexBufferDefs;
		std::vector<VertexInputAttribute> m_attributes;
	};

	MeshToVertexInputLayoutMappingUtility::MeshToVertexInputLayoutMappingUtility()
		:m_impl(new Impl)
	{
	}
	MeshToVertexInputLayoutMappingUtility::~MeshToVertexInputLayoutMappingUtility()
	{
	}

	MeshToVertexInputLayoutMappingUtility::MeshToVertexInputLayoutMappingUtility(MeshToVertexInputLayoutMappingUtility&&) noexcept = default;
	MeshToVertexInputLayoutMappingUtility& MeshToVertexInputLayoutMappingUtility::operator=(MeshToVertexInputLayoutMappingUtility&&) noexcept = default;

	const VertexBufferDefinition* MeshToVertexInputLayoutMappingUtility::getVertexBufferDefinitions() const
	{
		return m_impl->m_vertexBufferDefs.data();
	}
	size_t MeshToVertexInputLayoutMappingUtility::getNumberOfVertexBufferDefinitions() const
	{
		return m_impl->m_vertexBufferDefs.size();
	}
	size_t MeshToVertexInputLayoutMappingUtility::getBufferIndexForDefinitionAtIndex(size_t index) const
	{
		assert(index < m_impl->m_vertexBufferDefinitionToBufferIndexMapping.size());
		return m_impl->m_vertexBufferDefinitionToBufferIndexMapping[index];
	}

	//MeshToVertexInputLayoutMappingUtility Impl
	bool MeshToVertexInputLayoutMappingUtility::generateMapping(const MeshLayoutInfo& info, AttributeSemantic* attributesToMap, size_t numberOfAttributes)
	{
		struct FoundMapping
		{
			size_t bufferIndex;
			size_t attributeIndex;
		};

		std::vector<FoundMapping> mappings;
		mappings.reserve(numberOfAttributes);

		for (size_t attributeIndex = 0; attributeIndex < numberOfAttributes; ++attributeIndex)
		{
			bool matchFound = false;
			for (size_t configIndex = 0; (configIndex < info.vertexBufferConfigurations.size()) && !matchFound; ++configIndex)
			{
				const VertexBufferConfiguration& config = info.vertexBufferConfigurations[configIndex];
				for (size_t i = 0; (i < config.attributes.size()) && !matchFound; ++i)
				{
					if (attributesToMap[attributeIndex] == config.attributes[i].semantic)
					{
						mappings.push_back({ configIndex, i});
						matchFound = true;
					}
				}
			}
		}

		if (mappings.size() != numberOfAttributes) return false;

		std::sort(mappings.data(), mappings.data() + mappings.size(), [](const FoundMapping& a, const FoundMapping& b)
		{
			if (a.bufferIndex == b.bufferIndex)
			{
				return a.attributeIndex < b.attributeIndex;
			}
			else
			{
				return a.bufferIndex < b.bufferIndex;
			}
		});
		

		m_impl->m_attributes.resize(numberOfAttributes);
		m_impl->m_vertexBufferDefs.reserve(info.vertexBufferConfigurations.size());

		size_t currentBufferIndex = size_t(-1);
		//m_impl->m_vertexBufferDefs[0].attributes = m_impl->m_attributes.data();
		for (size_t i = 0; i < mappings.size(); ++i)
		{
			const FoundMapping& mapping = mappings[i];
			if (mapping.bufferIndex != currentBufferIndex)
			{
				VertexBufferDefinition def;
				def.numberOfVertexAttributes = 0;
				def.vertexInputRate = 0;
				def.stride = info.vertexBufferConfigurations[mapping.bufferIndex].stride;
				def.attributes = &m_impl->m_attributes[i];
				m_impl->m_vertexBufferDefs.push_back(def);
				m_impl->m_vertexBufferDefinitionToBufferIndexMapping.push_back(mapping.bufferIndex);

				currentBufferIndex = mapping.bufferIndex;
			}
			
			m_impl->m_vertexBufferDefs.back().numberOfVertexAttributes += 1;
			VertexInputAttribute& attrib = m_impl->m_attributes[i];
			attrib.format = info.vertexBufferConfigurations[mapping.bufferIndex].attributes[mapping.attributeIndex].format;
			attrib.perVertexOffset = info.vertexBufferConfigurations[mapping.bufferIndex].offsetFromVertexStart[mapping.attributeIndex];
			attrib.shaderInputSlot = info.vertexBufferConfigurations[mapping.bufferIndex].attributes[mapping.attributeIndex].semantic;
		}

		return true;
	}
}