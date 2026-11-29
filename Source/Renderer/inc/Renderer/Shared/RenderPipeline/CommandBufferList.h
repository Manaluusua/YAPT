#pragma once

#include <Gfx/GfxHandles.h>
#include <Common/Logger.h>
#include <assert.h>
#include <stdint.h>

namespace YAPT
{
	//view over caller owned storage, filled while recording a frame
	struct CommandBufferList
	{
		CommandBufferHandle* data = nullptr;
		uint32_t count = 0;
		uint32_t capacity = 0;

		void push(CommandBufferHandle buffer)
		{
			append(&buffer, 1);
		}

		void append(const CommandBufferHandle* buffers, size_t bufferCount)
		{
			assert(count + bufferCount <= capacity);
			if (count + bufferCount > capacity)
			{
				YAPT_LOG_ERROR("CommandBufferList is full, dropping command buffers");
				bufferCount = capacity - count;
			}
			for (size_t i = 0; i < bufferCount; ++i)
			{
				data[count++] = buffers[i];
			}
		}
	};
}
