#ifndef YAPT_SHARED_GROWABLEGRAPHBUFFER_H
#define YAPT_SHARED_GROWABLEGRAPHBUFFER_H

#include <Gfx/GfxApi.h>
#include <Gfx/RenderGraph/RenderGraph.h>
#include <Common/CommonUtilities.h>
#include <stdio.h>

namespace YAPT
{
	//a buffer bound to a render graph resource whose element count is only known per frame: header + capacity * elementSize,
	//grown by doubling and rebound to the graph. Created with the graph's merged usage, so it is recreated after every compile.
	class GrowableGraphBuffer
	{
	public:
		void init(GfxApiHandle gfx, const char* name, size_t headerSizeInBytes, size_t elementSizeInBytes, uint32_t minCapacity)
		{
			m_gfx = gfx;
			snprintf(m_name, sizeof(m_name), "%s", name);
			m_headerSize = headerSizeInBytes;
			m_elementSize = elementSizeInBytes;
			m_minCapacity = minCapacity;
		}

		//from onRenderGraphCompiled, after any markExtraUsageFlagsForResource on the resource
		void onRenderGraphCompiled(RenderGraph* graph, RenderGraphResourceId id)
		{
			m_graph = graph;
			m_resourceId = id;
			release();
			ensureCapacity(m_requestedCapacity);
		}

		void ensureCapacity(uint32_t count)
		{
			m_requestedCapacity = max(m_requestedCapacity, count);
			if (m_buffer != YAPT_NULL_HANDLE && count <= m_capacity)
			{
				return;
			}
			release();

			uint32_t capacity = max(m_capacity, m_minCapacity);
			while (capacity < count)
			{
				capacity *= 2;
			}

			BufferDesc desc(m_graph->getRenderGraphResourceDescription(m_resourceId).resourceUsage, m_headerSize + size_t(capacity) * m_elementSize);
			m_buffer = Gfx::createBuffer(m_gfx, desc, ResourceStateDescription::defaultInitialResourceState(), m_name);
			m_capacity = capacity;
			m_graph->setRenderGraphResourceBuffer(m_resourceId, m_buffer);
		}

		//destruction is deferred by Gfx until the frames using the buffer are done
		void release()
		{
			if (m_buffer != YAPT_NULL_HANDLE)
			{
				Gfx::destroyBuffer(m_gfx, m_buffer);
				m_buffer = YAPT_NULL_HANDLE;
			}
		}

		BufferHandle getBuffer() const { return m_buffer; }
		uint32_t getCapacity() const { return m_capacity; }

	private:
		GfxApiHandle m_gfx = YAPT_NULL_HANDLE;
		RenderGraph* m_graph = nullptr;
		RenderGraphResourceId m_resourceId = {};
		BufferHandle m_buffer = YAPT_NULL_HANDLE;
		size_t m_headerSize = 0;
		size_t m_elementSize = 0;
		uint32_t m_minCapacity = 1;
		uint32_t m_capacity = 0;
		uint32_t m_requestedCapacity = 0;
		char m_name[96] = {};
	};
}
#endif
