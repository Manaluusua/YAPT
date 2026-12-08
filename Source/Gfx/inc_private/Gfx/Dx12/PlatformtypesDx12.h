#ifndef YAPT_PLATFORMTYPES_DX12_H
#define YAPT_PLATFORMTYPES_DX12_H

#include "Dx12CommonIncludes.h"
#include <Gfx/GfxTypes.h>
#include <Gfx/Common/HandleCast.h>
#include <Gfx/Utility/ResourceViewPool.h>
#include <Gfx/Utility/ResourceStateTracker.h>
#include <dxcapi.h>
#include <vector>
#include <string>
#include <D3D12MemAlloc.h>

#ifdef ENABLE_DEBUG_UTILITIES_DX12
#define DX12_DEBUGNAMES_ENABLE
#endif



namespace YAPT
{

	class RendererDx12;
	class SwapChainDx12;
	class DescriptorSetLayoutDx12;
	class PipelineLayoutDx12;
	class CommandListPoolerDx12;
	class GraphicsPipelineStateDx12;
	class ComputePipelineStateDx12;
	class RaytracePipelineStateDx12;
	class DescriptorSetPoolDx12;
	class ShaderTableDx12;
	struct BottomLevelAccelerationStructureDx12;
	struct TopLevelAccelerationStructureDx12;
	struct DescriptorSetDx12;
	typedef ResourceStateTracker<D3D12_RESOURCE_STATES> ResourceStateTrackerDx12;
	using Allocation = D3D12MA::Allocation;
	
	struct ShaderReflectionDataBindingDx12
	{
		std::string name;
		uint32_t bindPoint;
		uint32_t bindCount;
		uint32_t spaceIndex;
		DescriptorType type;
		AccessFlags accessFlags;
	};

	struct ShaderReflectionDataVertexInputEntryDx12
	{
		AttributeSemantic semantic;
		size_t index;
	};

	struct ShaderReflectionDataDx12
	{
		std::vector<ShaderReflectionDataVertexInputEntryDx12> sortedInputData;
		std::vector<ShaderReflectionDataBindingDx12> sortedBindings;
		uint32_t pushConstantSizeInBytes = 0;
	};

	struct ShaderModuleDx12
	{
		ShaderModuleType type;
		ShaderReflectionDataDx12 reflection;
		RCPtr<IDxcBlob> shaderBlob;
	};

	struct TextureViewDx12
	{
		TextureViewDesc desc;
		RCPtr<ID3D12Resource> resource;
	};

	struct BufferViewDx12
	{
		BufferViewDesc desc;
		RCPtr<ID3D12Resource> resource;
	};

	

	struct TextureHandleDx12
	{
		typedef ResourceViewPool<TextureViewDesc, TextureViewDx12*, TextureHandleDx12, 3> TextureViews;

		TextureHandleDx12()
			:views(*this)
		{

		}

		TextureViewDx12* createView(const TextureViewDesc& texView)
		{
			TextureViewDx12* tv = new TextureViewDx12;
			tv->desc = texView;
			tv->resource = resource;
			return tv;
		}

		void destroyView(TextureViewDx12* texView)
		{
			delete texView;
		}
		TextureViews views;
		D3D12_RESOURCE_DESC textureDesc;
		ResourceDimension dimension;
		RCPtr<ID3D12Resource> resource;
		Allocation* allocBlock;
		D3D12_HEAP_TYPE heapType;
		ResourceStateTrackerDx12 lastSeenState;
		D3D12_CLEAR_VALUE clearValue;
		TextureDesc texDesc;

		std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
		std::vector<UINT> numRows;

		bool isBufferBacked() const { return heapType != D3D12_HEAP_TYPE_DEFAULT; }

		UINT getSubresourceIndex(uint32_t arraySlice, uint32_t mip) const
		{
			const bool isVolume = textureDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D;
			return mip + (isVolume ? 0 : arraySlice) * textureDesc.MipLevels;
		}

		UINT getSubresourceCount() const
		{
			const bool isVolume = textureDesc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D;
			return textureDesc.MipLevels * (isVolume ? 1 : textureDesc.DepthOrArraySize);
		}

#ifdef DX12_DEBUGNAMES_ENABLE
		std::string name;
#endif
	};

	struct BufferHandleDx12
	{
		typedef ResourceViewPool<BufferViewDesc, BufferViewDx12*, BufferHandleDx12, 3> BufferViews;

		BufferHandleDx12()
			:views(*this),
			mappedBufferPtr(nullptr)
		{

		}

		~BufferHandleDx12()
		{
			if (mappedBufferPtr != nullptr && resource.get())
			{
				resource->Unmap(0, nullptr);
			}
		}

		void* map()
		{
			if (mappedBufferPtr == nullptr && resource.get())
			{
				if (heapType == D3D12_HEAP_TYPE_UPLOAD)
				{
					checkForDxError(resource->Map(0, nullptr, &mappedBufferPtr));
				}
			}

			return mappedBufferPtr;
		}

		void unmap()
		{
			if (mappedBufferPtr != nullptr)
			{
				mappedBufferPtr = nullptr;
				resource->Unmap(0, nullptr);
			}
		}

		BufferViewDx12* createView(const BufferViewDesc& buffView)
		{
			BufferViewDx12* bv = new BufferViewDx12;
			bv->desc = buffView;
			bv->resource = resource;
			return bv;
		}

		void destroyView(BufferViewDx12* buffView)
		{
			delete buffView;
		}
		BufferViews views;
		D3D12_RESOURCE_DESC bufferDesc;
		RCPtr<ID3D12Resource> resource;
		Allocation* allocBlock;
		D3D12_HEAP_TYPE heapType;
		ResourceStateTrackerDx12 lastSeenState;
		BufferDesc buffDesc;

#ifdef DX12_DEBUGNAMES_ENABLE
		std::string name;
#endif
	private:
		void* mappedBufferPtr;

	};


	struct RenderPassDeclarationDx12
	{
		UINT renderTargetCount;
		DXGI_FORMAT rtvFormats[8];
		DXGI_FORMAT dsvFormat;
	};

	struct SamplerDx12
	{
		D3D12_SAMPLER_DESC samplerDesc;
	};

	struct CommandBufferHandleDx12
	{
		GraphicsCommandListDx12* cmdList;
		const PipelineLayoutDx12* boundLayout;
		enum
		{
			None,
			Graphics,
			Compute,
			Raytrace
		} boundPsoType;
		void* boundPSO;
	};


	YAPT_GFX_NATIVE_HANDLE(BottomLevelAccelerationStructureHandle, BottomLevelAccelerationStructureDx12*)
	YAPT_GFX_NATIVE_HANDLE(TopLevelAccelerationStructureHandle, TopLevelAccelerationStructureDx12*)
	template<> struct NativeHandle<GfxApiHandle> { typedef RendererDx12* Type; };
	template<> inline RendererDx12* native<GfxApiHandle>(GfxApiHandle h) { return static_cast<RendererDx12*>(h->backend); }
	YAPT_GFX_NATIVE_HANDLE(TextureHandle, TextureHandleDx12*)
	YAPT_GFX_NATIVE_HANDLE(BufferHandle, BufferHandleDx12*)
	YAPT_GFX_NATIVE_HANDLE(TextureViewHandle, TextureViewDx12*)
	YAPT_GFX_NATIVE_HANDLE(BufferViewHandle, BufferViewDx12*)
	YAPT_GFX_NATIVE_HANDLE(SwapChainHandle, SwapChainDx12*)
	YAPT_GFX_NATIVE_HANDLE(CommandBufferPoolHandle, CommandListPoolerDx12*)
	YAPT_GFX_NATIVE_HANDLE(CommandBufferHandle, CommandBufferHandleDx12*)
	YAPT_GFX_NATIVE_HANDLE(GraphicsPipelineStateHandle, GraphicsPipelineStateDx12*)
	YAPT_GFX_NATIVE_HANDLE(ComputePipelineStateHandle, ComputePipelineStateDx12*)
	YAPT_GFX_NATIVE_HANDLE(RaytracePipelineStateHandle, RaytracePipelineStateDx12*)
	YAPT_GFX_NATIVE_HANDLE(RenderPassHandle, RenderPassDeclarationDx12*)
	YAPT_GFX_NATIVE_HANDLE(DescriptorSetLayoutHandle, DescriptorSetLayoutDx12*)
	YAPT_GFX_NATIVE_HANDLE(PipelineLayoutHandle, PipelineLayoutDx12*)
	YAPT_GFX_NATIVE_HANDLE(ShaderModuleHandle, ShaderModuleDx12*)
	YAPT_GFX_NATIVE_HANDLE(SamplerHandle, SamplerDx12*)
	YAPT_GFX_NATIVE_HANDLE(DescriptorSetPoolHandle, DescriptorSetPoolDx12*)
	YAPT_GFX_NATIVE_HANDLE(DescriptorSetHandle, DescriptorSetDx12*)
	YAPT_GFX_NATIVE_HANDLE(ShaderTableHandle, ShaderTableDx12*)
}

#endif