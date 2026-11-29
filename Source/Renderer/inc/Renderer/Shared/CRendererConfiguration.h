#pragma once

#include <Renderer/RendererConfiguration.h>
#include <Renderer/CommonDefines.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <vector>
#include <unordered_map>
#include <string>

namespace YAPT
{
	typedef void(*CommitRendererVarChange)(RendererVariable* rendererVar);

	class CRendererConfiguration : public RendererConfiguration
	{
	public:
		struct CommitCallback
		{
			RendererVariable* rendererVar;
			CommitRendererVarChange callback;
		};

		CRendererConfiguration();
		~CRendererConfiguration();

		virtual RendererVariable* getRendererVariable(const char* name) final;
		virtual size_t getNumberOfRendererVariables() const final;
		virtual void queryRendererVariableNamesList(const char** listOut, size_t maxNumberOfEntries) final;

		//register only while the render thread is idle, registering an existing name with the same type returns the existing variable
		RENDERER_MODULE_INTERFACE FloatVarHandle registerFloat(const char* name, uint32_t componentCount, const float* defaultValue, const float* min, const float* max);
		RENDERER_MODULE_INTERFACE IntVarHandle registerInt(const char* name, uint32_t componentCount, const int32_t* defaultValue, const int32_t* min, const int32_t* max);
		RENDERER_MODULE_INTERFACE OptionsVarHandle registerOptions(const char* name, uint32_t defaultOption, const char* const* options, size_t optionCount);
		RENDERER_MODULE_INTERFACE TextureVarHandle registerTexture(const char* name);
		RENDERER_MODULE_INTERFACE BufferVarHandle registerBuffer(const char* name);

		FloatVarHandle registerFloat(const char* name, float defaultValue, float min, float max)
		{
			return registerFloat(name, 1, &defaultValue, &min, &max);
		}
		IntVarHandle registerInt(const char* name, int32_t defaultValue, int32_t min, int32_t max)
		{
			return registerInt(name, 1, &defaultValue, &min, &max);
		}
		template<typename VecType>
		FloatVarHandle registerFloat(const char* name, const VecType& defaultValue, const VecType& min, const VecType& max)
		{
			return registerFloat(name, (uint32_t)VecType::length(), &defaultValue[0], &min[0], &max[0]);
		}
		template<typename VecType>
		IntVarHandle registerInt(const char* name, const VecType& defaultValue, const VecType& min, const VecType& max)
		{
			return registerInt(name, (uint32_t)VecType::length(), &defaultValue[0], &min[0], &max[0]);
		}
		template<size_t N>
		OptionsVarHandle registerOptions(const char* name, uint32_t defaultOption, const char* const (&options)[N])
		{
			return registerOptions(name, defaultOption, options, N);
		}

		//lookups never overlap registration, so stages can cache handles from the render thread
		RENDERER_MODULE_INTERFACE FloatVarHandle getFloatVariable(const char* name) const;
		RENDERER_MODULE_INTERFACE IntVarHandle getIntVariable(const char* name) const;
		RENDERER_MODULE_INTERFACE OptionsVarHandle getOptionsVariable(const char* name) const;
		RENDERER_MODULE_INTERFACE TextureVarHandle getTextureVariable(const char* name) const;
		RENDERER_MODULE_INTERFACE BufferVarHandle getBufferVariable(const char* name) const;

		void clear();

		void commitChanges();

		void addDirtyVariable(const CommitCallback& cb);

	private:
		RendererVariable* findVariable(const char* name) const;
		RendererVariable* findVariable(const char* name, RendererVariableType type) const;
		void addVariable(const char* name, RendererVariable* var);

		std::vector<CommitCallback> m_dirtyVariables;
		std::unordered_map<std::string, RendererVariable*> m_vars;
		std::vector<const char*> m_namesInRegistrationOrder;
	};
}
