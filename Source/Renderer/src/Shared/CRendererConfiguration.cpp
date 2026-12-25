
#include <Renderer/Shared/CRendererConfiguration.h>
#include <Renderer/Shared/SyncPointCheck.h>
#include <Common/Logger.h>
#include <Math/Math.h>
#include <limits>
#include <memory>

namespace YAPT
{
	namespace
	{
		constexpr uint32_t MAX_NUMERIC_COMPONENTS = 4;

		template<typename T, class Interface, RendererVariableType Type>
		class CRendererVariableNumeric final : public Interface
		{
		public:
			CRendererVariableNumeric(CRendererConfiguration& configMngr, uint32_t componentCount, const T* defaultValue, const T* min, const T* max)
				:m_mngr(configMngr),
				m_componentCount(componentCount),
				m_dirty(false)
			{
				for (uint32_t i = 0; i < MAX_NUMERIC_COMPONENTS; ++i)
				{
					m_min[i] = std::numeric_limits<T>::lowest();
					m_max[i] = std::numeric_limits<T>::max();
					m_val[i] = T(0);
					m_newVal[i] = T(0);
				}
				for (uint32_t i = 0; i < m_componentCount; ++i)
				{
					if (min != nullptr && max != nullptr)
					{
						m_min[i] = min[i];
						m_max[i] = max[i];
					}
					if (defaultValue != nullptr)
					{
						m_newVal[i] = defaultValue[i];
						m_val[i] = defaultValue[i];
					}
				}
				setDirty();
			}

			virtual void set(const T* values) final
			{
				YAPT_RENDERER_CALL_SUBMITTING_THREAD();
				for (uint32_t i = 0; i < m_componentCount; ++i)
				{
					m_newVal[i] = glm::clamp(values[i], m_min[i], m_max[i]);
				}
				setDirty();
			}
			virtual const T* get() const final
			{
				return m_newVal;
			}
			virtual bool getLimits(const T*& min, const T*& max) const final
			{
				min = m_min;
				max = m_max;
				return true;
			}
			virtual size_t getComponentCount() const final
			{
				return m_componentCount;
			}
			virtual RendererVariableType getType() const final
			{
				return Type;
			}

			NumericVarHandle<T> makeHandle() const
			{
				NumericVarHandle<T> h;
				h.value = m_val;
				h.componentCount = m_componentCount;
				return h;
			}

		private:
			static void commit(RendererVariable* rvar)
			{
				CRendererVariableNumeric* inst = static_cast<CRendererVariableNumeric*>(rvar);
				for (uint32_t i = 0; i < inst->m_componentCount; ++i)
				{
					inst->m_val[i] = inst->m_newVal[i];
				}
				inst->m_dirty = false;
			}

			void setDirty()
			{
				if (!m_dirty)
				{
					m_mngr.addDirtyVariable({ this, &CRendererVariableNumeric::commit });
				}
				m_dirty = true;
			}

			CRendererConfiguration& m_mngr;
			uint32_t m_componentCount;
			T m_val[MAX_NUMERIC_COMPONENTS];
			T m_newVal[MAX_NUMERIC_COMPONENTS];
			T m_min[MAX_NUMERIC_COMPONENTS];
			T m_max[MAX_NUMERIC_COMPONENTS];
			bool m_dirty;
		};
		typedef CRendererVariableNumeric<float, RenderVariableFloat, RendererVariableType::FLOAT> CRendererVariableFloat;
		typedef CRendererVariableNumeric<int32_t, RenderVariableInt, RendererVariableType::INT> CRendererVariableInt;

		template<typename T, class Interface, RendererVariableType Type>
		class CRendererVariableResource final : public Interface
		{
		public:
			CRendererVariableResource(CRendererConfiguration& configMngr)
				:m_mngr(configMngr),
				m_dirty(false)
			{
			}

			virtual void set(const RCPtr<T>& val) final
			{
				YAPT_RENDERER_CALL_SUBMITTING_THREAD();
				m_newVal = val;
				setDirty();
			}
			virtual const RCPtr<T>& get() const final
			{
				return m_newVal;
			}
			virtual RendererVariableType getType() const final
			{
				return Type;
			}

			ResourceVarHandle<T> makeHandle() const
			{
				ResourceVarHandle<T> h;
				h.value = std::addressof(m_val);
				return h;
			}

		private:
			static void commit(RendererVariable* rvar)
			{
				CRendererVariableResource* inst = static_cast<CRendererVariableResource*>(rvar);
				inst->m_val = inst->m_newVal;
				inst->m_dirty = false;
			}

			void setDirty()
			{
				if (!m_dirty)
				{
					m_mngr.addDirtyVariable({ this, &CRendererVariableResource::commit });
				}
				m_dirty = true;
			}

			CRendererConfiguration& m_mngr;
			RCPtr<T> m_newVal;
			RCPtr<T> m_val;
			bool m_dirty;
		};
		typedef CRendererVariableResource<Texture, RenderVariableTexture, RendererVariableType::TEXTURE> CRendererVariableTexture;
		typedef CRendererVariableResource<Buffer, RenderVariableBuffer, RendererVariableType::BUFFER> CRendererVariableBuffer;

		class CRendererVariableOptions final : public RenderVariableOptions
		{
		public:
			CRendererVariableOptions(CRendererConfiguration& configMngr, uint32_t selectedOption, const char* const* options, size_t optionCount)
				:m_mngr(configMngr),
				m_options(options, options + optionCount),
				m_selection(selectedOption),
				m_newSelection(selectedOption),
				m_dirty(false)
			{
				m_optionsChar.reserve(optionCount);
				for (const std::string& option : m_options)
				{
					m_optionsChar.push_back(option.c_str());
				}
				setDirty();
			}

			virtual void set(const uint32_t val) final
			{
				YAPT_RENDERER_CALL_SUBMITTING_THREAD();
				m_newSelection = val;
				setDirty();
			}
			virtual uint32_t get() const final
			{
				return m_newSelection;
			}
			virtual const char* const* getOptions() const final
			{
				return m_optionsChar.data();
			}
			virtual size_t getOptionsCount() const final
			{
				return m_optionsChar.size();
			}
			virtual RendererVariableType getType() const final
			{
				return RendererVariableType::OPTIONS;
			}

			OptionsVarHandle makeHandle() const
			{
				OptionsVarHandle h;
				h.value = &m_selection;
				h.options = m_optionsChar.data();
				h.optionCount = (uint32_t)m_optionsChar.size();
				return h;
			}

		private:
			static void commit(RendererVariable* rvar)
			{
				CRendererVariableOptions* inst = static_cast<CRendererVariableOptions*>(rvar);
				inst->m_selection = inst->m_newSelection;
				inst->m_dirty = false;
			}

			void setDirty()
			{
				if (!m_dirty)
				{
					m_mngr.addDirtyVariable({ this, &CRendererVariableOptions::commit });
				}
				m_dirty = true;
			}

			CRendererConfiguration& m_mngr;
			std::vector<std::string> m_options;
			std::vector<const char*> m_optionsChar;
			uint32_t m_selection;
			uint32_t m_newSelection;
			bool m_dirty;
		};

		//returned for missing or mismatching variables so a bad lookup reads zeros instead of crashing
		const float s_fallbackFloats[MAX_NUMERIC_COMPONENTS] = {};
		const int32_t s_fallbackInts[MAX_NUMERIC_COMPONENTS] = {};
		const uint32_t s_fallbackOption = 0;
		const RCPtr<Texture> s_fallbackTexture;
		const RCPtr<Buffer> s_fallbackBuffer;

		template<typename T>
		NumericVarHandle<T> fallbackNumeric(const T* storage)
		{
			NumericVarHandle<T> h;
			h.value = storage;
			h.componentCount = 0;
			return h;
		}
		OptionsVarHandle fallbackOptions()
		{
			OptionsVarHandle h;
			h.value = &s_fallbackOption;
			return h;
		}
		template<typename T>
		ResourceVarHandle<T> fallbackResource(const RCPtr<T>& storage)
		{
			ResourceVarHandle<T> h;
			h.value = std::addressof(storage);
			return h;
		}
	}

	CRendererConfiguration::CRendererConfiguration()
	{
	}
	CRendererConfiguration::~CRendererConfiguration()
	{
		clear();
	}

	RendererVariable* CRendererConfiguration::getRendererVariable(const char* name)
	{
		return findVariable(name);
	}

	size_t CRendererConfiguration::getNumberOfRendererVariables() const
	{
		return m_namesInRegistrationOrder.size();
	}

	void CRendererConfiguration::queryRendererVariableNamesList(const char** listOut, size_t maxNumberOfEntries)
	{
		for (size_t i = 0; i < m_namesInRegistrationOrder.size() && i < maxNumberOfEntries; ++i)
		{
			listOut[i] = m_namesInRegistrationOrder[i];
		}
	}

	RendererVariable* CRendererConfiguration::findVariable(const char* name) const
	{
		auto iter = m_vars.find(name);
		return iter != m_vars.end() ? iter->second : nullptr;
	}

	RendererVariable* CRendererConfiguration::findVariable(const char* name, RendererVariableType type) const
	{
		RendererVariable* var = findVariable(name);
		if (var == nullptr)
		{
			YAPT_LOG_ERROR("Renderer variable %s is not registered", name);
			return nullptr;
		}
		if (var->getType() != type)
		{
			YAPT_LOG_ERROR("Renderer variable %s is registered with a different type", name);
			return nullptr;
		}
		return var;
	}

	void CRendererConfiguration::addVariable(const char* name, RendererVariable* var)
	{
		auto inserted = m_vars.emplace(name, var);
		//node based map, the key string stays put
		m_namesInRegistrationOrder.push_back(inserted.first->first.c_str());
	}

	FloatVarHandle CRendererConfiguration::registerFloat(const char* name, uint32_t componentCount, const float* defaultValue, const float* min, const float* max)
	{
		if (componentCount == 0 || componentCount > MAX_NUMERIC_COMPONENTS)
		{
			YAPT_LOG_FATAL_ERROR("Renderer variable %s has unsupported component count %u", name, componentCount);
			return fallbackNumeric(s_fallbackFloats);
		}
		if (RendererVariable* existing = findVariable(name))
		{
			if (existing->getType() != RendererVariableType::FLOAT || static_cast<CRendererVariableFloat*>(existing)->getComponentCount() != componentCount)
			{
				YAPT_LOG_FATAL_ERROR("Renderer variable %s is already registered with a different type", name);
				return fallbackNumeric(s_fallbackFloats);
			}
			return static_cast<CRendererVariableFloat*>(existing)->makeHandle();
		}
		CRendererVariableFloat* var = new CRendererVariableFloat(*this, componentCount, defaultValue, min, max);
		addVariable(name, var);
		return var->makeHandle();
	}

	IntVarHandle CRendererConfiguration::registerInt(const char* name, uint32_t componentCount, const int32_t* defaultValue, const int32_t* min, const int32_t* max)
	{
		if (componentCount == 0 || componentCount > MAX_NUMERIC_COMPONENTS)
		{
			YAPT_LOG_FATAL_ERROR("Renderer variable %s has unsupported component count %u", name, componentCount);
			return fallbackNumeric(s_fallbackInts);
		}
		if (RendererVariable* existing = findVariable(name))
		{
			if (existing->getType() != RendererVariableType::INT || static_cast<CRendererVariableInt*>(existing)->getComponentCount() != componentCount)
			{
				YAPT_LOG_FATAL_ERROR("Renderer variable %s is already registered with a different type", name);
				return fallbackNumeric(s_fallbackInts);
			}
			return static_cast<CRendererVariableInt*>(existing)->makeHandle();
		}
		CRendererVariableInt* var = new CRendererVariableInt(*this, componentCount, defaultValue, min, max);
		addVariable(name, var);
		return var->makeHandle();
	}

	OptionsVarHandle CRendererConfiguration::registerOptions(const char* name, uint32_t defaultOption, const char* const* options, size_t optionCount)
	{
		if (RendererVariable* existing = findVariable(name))
		{
			if (existing->getType() != RendererVariableType::OPTIONS || static_cast<CRendererVariableOptions*>(existing)->getOptionsCount() != optionCount)
			{
				YAPT_LOG_FATAL_ERROR("Renderer variable %s is already registered with a different type or option count", name);
				return fallbackOptions();
			}
			return static_cast<CRendererVariableOptions*>(existing)->makeHandle();
		}
		CRendererVariableOptions* var = new CRendererVariableOptions(*this, defaultOption, options, optionCount);
		addVariable(name, var);
		return var->makeHandle();
	}

	TextureVarHandle CRendererConfiguration::registerTexture(const char* name)
	{
		if (RendererVariable* existing = findVariable(name))
		{
			if (existing->getType() != RendererVariableType::TEXTURE)
			{
				YAPT_LOG_FATAL_ERROR("Renderer variable %s is already registered with a different type", name);
				return fallbackResource(s_fallbackTexture);
			}
			return static_cast<CRendererVariableTexture*>(existing)->makeHandle();
		}
		CRendererVariableTexture* var = new CRendererVariableTexture(*this);
		addVariable(name, var);
		return var->makeHandle();
	}

	BufferVarHandle CRendererConfiguration::registerBuffer(const char* name)
	{
		if (RendererVariable* existing = findVariable(name))
		{
			if (existing->getType() != RendererVariableType::BUFFER)
			{
				YAPT_LOG_FATAL_ERROR("Renderer variable %s is already registered with a different type", name);
				return fallbackResource(s_fallbackBuffer);
			}
			return static_cast<CRendererVariableBuffer*>(existing)->makeHandle();
		}
		CRendererVariableBuffer* var = new CRendererVariableBuffer(*this);
		addVariable(name, var);
		return var->makeHandle();
	}

	FloatVarHandle CRendererConfiguration::getFloatVariable(const char* name) const
	{
		RendererVariable* var = findVariable(name, RendererVariableType::FLOAT);
		return var ? static_cast<CRendererVariableFloat*>(var)->makeHandle() : fallbackNumeric(s_fallbackFloats);
	}

	IntVarHandle CRendererConfiguration::getIntVariable(const char* name) const
	{
		RendererVariable* var = findVariable(name, RendererVariableType::INT);
		return var ? static_cast<CRendererVariableInt*>(var)->makeHandle() : fallbackNumeric(s_fallbackInts);
	}

	OptionsVarHandle CRendererConfiguration::getOptionsVariable(const char* name) const
	{
		RendererVariable* var = findVariable(name, RendererVariableType::OPTIONS);
		return var ? static_cast<CRendererVariableOptions*>(var)->makeHandle() : fallbackOptions();
	}

	TextureVarHandle CRendererConfiguration::getTextureVariable(const char* name) const
	{
		RendererVariable* var = findVariable(name, RendererVariableType::TEXTURE);
		return var ? static_cast<CRendererVariableTexture*>(var)->makeHandle() : fallbackResource(s_fallbackTexture);
	}

	BufferVarHandle CRendererConfiguration::getBufferVariable(const char* name) const
	{
		RendererVariable* var = findVariable(name, RendererVariableType::BUFFER);
		return var ? static_cast<CRendererVariableBuffer*>(var)->makeHandle() : fallbackResource(s_fallbackBuffer);
	}

	void CRendererConfiguration::clear()
	{
		m_dirtyVariables.clear();
		for (auto iter = m_vars.begin(); iter != m_vars.end(); ++iter)
		{
			delete iter->second;
		}
		m_vars.clear();
		m_namesInRegistrationOrder.clear();
	}

	void CRendererConfiguration::commitChanges()
	{
		for (size_t i = 0; i < m_dirtyVariables.size(); ++i)
		{
			m_dirtyVariables[i].callback(m_dirtyVariables[i].rendererVar);
		}
		m_dirtyVariables.clear();
	}

	void CRendererConfiguration::addDirtyVariable(const CommitCallback& cb)
	{
		m_dirtyVariables.push_back(cb);
	}
}
