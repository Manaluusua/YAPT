#pragma once

#include <Windows.h>
#include <string>

namespace YAPT
{
	//folder of the dll/exe that contains address, with a trailing separator
	inline std::wstring getModuleDirectory(const void* address)
	{
		HMODULE module = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(address), &module))
		{
			return std::wstring();
		}
		std::wstring path(MAX_PATH, L'\0');
		for (;;)
		{
			DWORD length = GetModuleFileNameW(module, &path[0], static_cast<DWORD>(path.size()));
			if (length == 0)
			{
				return std::wstring();
			}
			if (length < path.size())
			{
				path.resize(length);
				break;
			}
			path.resize(path.size() * 2);
		}
		size_t separator = path.find_last_of(L"\\/");
		return separator == std::wstring::npos ? std::wstring() : path.substr(0, separator + 1);
	}

	//loads fileName from the folder of the module that contains address, its dependencies are searched in that folder first
	inline HMODULE loadLibraryNextToModule(const void* address, const wchar_t* fileName)
	{
		std::wstring path = getModuleDirectory(address);
		if (path.empty())
		{
			return nullptr;
		}
		path += fileName;
		return LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
	}
}
