#include <Gfx/Utility/DXCUtility.h>
#include <Common/Logger.h>
#include <filesystem>
#include <assert.h>
#include <comdef.h>
#include <Common/CommonWindowsUtility.h>
#include <vector>
#include <string>
namespace YAPT
{
	RCPtr<IDxcBlob> compileFromFile(LPCWSTR profile, LPCWSTR entryPoint, LPCWSTR filePath, const DxcDefine* defines, UINT32 defineCount, const LPCWSTR* extraParameters, size_t extraParamsCount, const ShaderCompileOptions& options)
	{
		RCPtr<IDxcLibrary> dxcLibrary;
		RCPtr<IDxcCompiler2> dxcCompiler;
		RCPtr<IDxcIncludeHandler> defaultIncludeHandler;
		RCPtr<IDxcBlobEncoding> srcBlob;
		{
			HRESULT res = DxcCreateInstance(CLSID_DxcLibrary, __uuidof(dxcLibrary), dxcLibrary.asVoid());
			assert(SUCCEEDED(res));
			res = DxcCreateInstance(CLSID_DxcCompiler, __uuidof(dxcCompiler), dxcCompiler.asVoid());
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
			YAPT_LOG_FATAL_ERROR_W_LENGTH(reinterpret_cast<char*>(error->GetBufferPointer()), error->GetBufferSize());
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