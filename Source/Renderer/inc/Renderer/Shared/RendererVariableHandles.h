#pragma once

#include <assert.h>
#include <stdint.h>
#include <Common/RCObjectPtr.h>
#include <Renderer/Texture.h>
#include <Renderer/Buffer.h>

namespace YAPT
{
	//handles point at the value committed for the current frame, read them on the render thread
	template<typename T>
	struct NumericVarHandle
	{
		const T* value = nullptr;
		uint32_t componentCount = 0;

		T get() const
		{
			assert(componentCount == 1);
			return value[0];
		}

		template<typename VecType>
		VecType getVec() const
		{
			assert(componentCount == (uint32_t)VecType::length());
			VecType v;
			for (int i = 0; i < (int)VecType::length(); ++i)
			{
				v[i] = (typename VecType::value_type)value[i];
			}
			return v;
		}
	};
	typedef NumericVarHandle<float> FloatVarHandle;
	typedef NumericVarHandle<int32_t> IntVarHandle;

	struct OptionsVarHandle
	{
		const uint32_t* value = nullptr;
		const char* const* options = nullptr;
		uint32_t optionCount = 0;

		uint32_t get() const
		{
			return *value;
		}
	};

	template<typename T>
	struct ResourceVarHandle
	{
		const RCPtr<T>* value = nullptr;

		T* get() const
		{
			return value->get();
		}
	};
	typedef ResourceVarHandle<Texture> TextureVarHandle;
	typedef ResourceVarHandle<Buffer> BufferVarHandle;
}
