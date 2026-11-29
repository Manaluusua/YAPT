#pragma once

namespace YAPT
{
	//owning, move only pointer for pimpl members; STL free so the owning class layout can be shared across modules.
	//the owning class must define its destructor and move operations out of line, where T is complete.
	template<typename T>
	class ImplPtr
	{
	public:
		ImplPtr() : m_ptr(nullptr) {}
		explicit ImplPtr(T* ptr) : m_ptr(ptr) {}
		~ImplPtr() { delete m_ptr; }

		ImplPtr(const ImplPtr&) = delete;
		ImplPtr& operator=(const ImplPtr&) = delete;

		ImplPtr(ImplPtr&& other) noexcept : m_ptr(other.m_ptr) { other.m_ptr = nullptr; }
		ImplPtr& operator=(ImplPtr&& other) noexcept
		{
			if (this != &other)
			{
				delete m_ptr;
				m_ptr = other.m_ptr;
				other.m_ptr = nullptr;
			}
			return *this;
		}

		T* operator->() const { return m_ptr; }
		T& operator*() const { return *m_ptr; }
		T* get() const { return m_ptr; }
		explicit operator bool() const { return m_ptr != nullptr; }

	private:
		T* m_ptr;
	};
}
