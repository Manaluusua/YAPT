#include <Gfx/Utility/DXCUtility.h>
#include <Common/Logger.h>
#include <filesystem>
#include <assert.h>
#include <comdef.h>
#include <Common/CommonWindowsUtility.h>
#include <Common/DynamicLibrary.h>
#include <vector>
#include <string>
namespace YAPT
{
	namespace
	{
#if defined(RENDERER_DX12)
		const wchar_t* DXC_MODULE_NAME = L"dxcompiler.dll";
#elif defined(RENDERER_VK)
		const wchar_t* DXC_MODULE_NAME = L"dxcompiler_vk.dll";
#endif
		HMODULE s_dxcModule = nullptr;
		DxcCreateInstanceProc s_dxcCreateInstance = nullptr;
		uint32_t s_dxcModuleLoadCount = 0;
	}

	bool loadDxcModule()
	{
		if (s_dxcModuleLoadCount == 0)
		{
			s_dxcModule = loadLibraryNextToModule(reinterpret_cast<const void*>(&loadDxcModule), DXC_MODULE_NAME);
			if (s_dxcModule == nullptr)
			{
				YAPT_LOG_ERROR("Failed to load %ls next to the Gfx backend (error %lu)", DXC_MODULE_NAME, GetLastError());
				return false;
			}
			s_dxcCreateInstance = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(s_dxcModule, "DxcCreateInstance"));
			if (s_dxcCreateInstance == nullptr)
			{
				YAPT_LOG_ERROR("%ls has no DxcCreateInstance", DXC_MODULE_NAME);
				FreeLibrary(s_dxcModule);
				s_dxcModule = nullptr;
				return false;
			}
		}
		++s_dxcModuleLoadCount;
		return true;
	}

	void unloadDxcModule()
	{
		assert(s_dxcModuleLoadCount > 0);
		if (--s_dxcModuleLoadCount == 0)
		{
			s_dxcCreateInstance = nullptr;
			FreeLibrary(s_dxcModule);
			s_dxcModule = nullptr;
		}
	}

	HRESULT dxcCreateInstance(REFCLSID clsid, REFIID iid, void** out)
	{
		assert(s_dxcCreateInstance != nullptr);
		return s_dxcCreateInstance(clsid, iid, out);
	}

	RCPtr<IDxcBlob> compileFromFile(LPCWSTR profile, LPCWSTR entryPoint, LPCWSTR filePath, const DxcDefine* defines, UINT32 defineCount, const LPCWSTR* extraParameters, size_t extraParamsCount, const ShaderCompileOptions& options)
	{
		RCPtr<IDxcLibrary> dxcLibrary;
		RCPtr<IDxcCompiler2> dxcCompiler;
		RCPtr<IDxcIncludeHandler> defaultIncludeHandler;
		RCPtr<IDxcBlobEncoding> srcBlob;
		{
			HRESULT res = dxcCreateInstance(CLSID_DxcLibrary, __uuidof(dxcLibrary), dxcLibrary.asVoid());
			assert(SUCCEEDED(res));
			res = dxcCreateInstance(CLSID_DxcCompiler, __uuidof(dxcCompiler), dxcCompiler.asVoid());
			assert(SUCCEEDED(res));
			res = dxcLibrary->CreateIncludeHandler(&defaultIncludeHandler);
			assert(SUCCEEDED(res));
		}
		
		

		//the source name is the absolute path, so DXC resolves includes next to the including file before trying the include directories.
		//the default handler fails on missing files, which makes DXC move on to the next candidate
		std::wstring absoluteFilePath = std::filesystem::absolute(std::filesystem::path(filePath)).lexically_normal().wstring();

		{
			HRESULT res = dxcLibrary->CreateBlobFromFile(absoluteFilePath.c_str(), nullptr, &srcBlob);
			if (FAILED(res))
			{
				_com_error err(res);
				LPCTSTR errMsg = err.ErrorMessage();
				YAPT_LOG_ERROR("Failed to load shader file: %s", errMsg);

				return nullptr;
			}
		}

		RCPtr<IDxcOperationResult> compilerOpResult;

		//compiler arguments (currently none)
		std::vector<LPCWSTR> compilerOptions;
		compilerOptions.push_back(L"-res-may-alias");

		for (size_t i = 0; i < extraParamsCount; ++i)
		{
			compilerOptions.push_back(extraParameters[i]);
		}

		std::vector<std::wstring> includeDirectories(options.includeDirectoryCount);
		for (size_t i = 0; i < options.includeDirectoryCount; ++i)
		{
			std::wstring dir;
			stringToWString(options.includeDirectories[i], dir);
			includeDirectories[i] = std::filesystem::absolute(std::filesystem::path(dir)).lexically_normal().wstring();
		}
		for (const std::wstring& dir : includeDirectories)
		{
			compilerOptions.push_back(L"-I");
			compilerOptions.push_back(dir.c_str());
		}
#ifdef PRESERVE_SHADER_DEBUG_INFO
		compilerOptions.push_back(L"/Zi");
#endif
		HRESULT result = dxcCompiler->Compile(
			srcBlob.get(), absoluteFilePath.c_str(),
			entryPoint, profile,
			compilerOptions.data(), static_cast<UINT32>(compilerOptions.size()),
			defines, defineCount,
			defaultIncludeHandler.get(),
			&compilerOpResult
		);

		if (FAILED(result))
		{
			YAPT_LOG_ERROR("Shader Compilation failed");
			return nullptr;
		}

		compilerOpResult->GetStatus(&result);

		if (FAILED(result))
		{
			RCPtr<IDxcBlobEncoding> error;
			HRESULT res = (compilerOpResult->GetErrorBuffer(&error));
			assert(SUCCEEDED(res));
			YAPT_LOG_FATAL_ERROR("%.*s", static_cast<int>(error->GetBufferSize()), static_cast<const char*>(error->GetBufferPointer()));
			return nullptr;
		}
		else
		{
			RCPtr<IDxcBlob> compiledShader;
			HRESULT res = compilerOpResult->GetResult(&compiledShader);
			assert(SUCCEEDED(res));
			assert(compiledShader->GetBufferSize() > 0);
			return compiledShader;
		}
	}

}