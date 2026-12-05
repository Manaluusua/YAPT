#pragma once

#include <Gfx/GfxTypes.h>
#include <Common/RCObjectPtr.h>
#include <string>
#include <unknwn.h>
#include <dxcapi.h>

//#define PRESERVE_SHADER_DEBUG_INFO

namespace YAPT
{
	inline LPCWSTR shaderTypeToProfilePrefix(ShaderModuleType shdType)
	{
		switch (shdType)
		{
		case ShaderModuleType::VERTEX_MODULE:
			return L"vs_";
		case ShaderModuleType::FRAGMENT_MODULE:
			return L"ps_";
		case ShaderModuleType::HULL_MODULE:
			return L"hs_";
		case ShaderModuleType::DOMAIN_MODULE:
			return L"ds_";
		case ShaderModuleType::GEOMETRY_MODULE:
			return L"gs_";
		case ShaderModuleType::COMPUTE_MODULE:
			return L"cs_";
		case ShaderModuleType::LIBRARY_MODULE:
			return L"lib_";
		default:
			return L"lib_";
		}
	}

	inline void shaderTypeToProfile(ShaderModuleType shdType, uint32_t shaderModelMinor, std::wstring& profileOut)
	{
		profileOut = shaderTypeToProfilePrefix(shdType);
		profileOut += L"6_";
		profileOut += std::to_wstring(shaderModelMinor);
	}

	//dxcompiler is loaded at runtime from the backend dll's folder (dxcompiler.dll for DX12, dxcompiler_vk.dll for Vulkan), one load per created api
	bool loadDxcModule();
	void unloadDxcModule();
	HRESULT dxcCreateInstance(REFCLSID clsid, REFIID iid, void** out);

	//includes resolve against the including file's folder first, then options.includeDirectories in order
	RCPtr<IDxcBlob> compileFromFile(LPCWSTR profile, LPCWSTR entryPoint, LPCWSTR filePath, const DxcDefine* defines, UINT32 defineCount, const LPCWSTR* extraParameters, size_t extraParamsCount, const ShaderCompileOptions& options);
}