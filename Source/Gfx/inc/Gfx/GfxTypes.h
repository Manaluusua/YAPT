#ifndef YAPT_SHARED_GFXTYPES_H
#define YAPT_SHARED_GFXTYPES_H

#include <Gfx/GfxBasicTypes.h>
#include <Gfx/GfxHandles.h>

#include <Gfx/WindowSurfaceDefinition.h>
#include <assert.h>

#define YAPT_NULL_INDEX size_t(-1)

#define MAX_NUMBER_OF_ALLOWED_BINDINGPOINT_ALIASES 10
#define HIGHEST_UNIQUE_DESCSET_INDEX 9999
#define BINDINGPOINT_ALIAS_MULTIPLE (HIGHEST_UNIQUE_DESCSET_INDEX + 1)

//a pipeline layout has at most one push constant block, visible to every shader stage. Shaders declare it with
//PUSH_CONSTANTS_DECLARE (globalDefinitions.hlsl), which puts it at b0 in this space on DX12
#define MAX_PUSH_CONSTANT_SIZE_IN_BYTES 128
#define PUSH_CONSTANT_REGISTER_SPACE HIGHEST_UNIQUE_DESCSET_INDEX


namespace YAPT
{



	struct GfxApiConventions
	{
		//clip space +y points down (Vulkan), up otherwise (DirectX)
		bool clipSpaceYPointsDown;
	};

	struct GfxApiInitConfig
	{
		size_t pipelineLength;
		YaptRenderSurfaceHandle renderSurfaceHandle;
		bool enableGPUDebugCapture;
	};

	struct AccelerationStructureGeometryDefinition
	{
		size_t vertexCount;
		size_t vertexStrideInBytes;
		size_t vertexBufferOffsetInBytes;
		ResourceFormat vertexFormat;
		size_t indexCount;
		size_t indexBufferOffsetInBytes;
		ResourceFormat indexFormat;
		BufferHandle vertexBuffer;
		BufferHandle indexBuffer;

		size_t worldMatrixBufferOffsetInBytes;
		BufferHandle worldMatrixBuffer;
	};

	struct BottomLevelAccelerationStructureDefinition
	{
		AccelerationStructureGeometryDefinition* geometryDefinitions;
		size_t geometryDefinitionCount;
		bool allowUpdate = false; //can be refitted
	};

	struct BottomLevelAccelerationStructureBuild
	{
		BottomLevelAccelerationStructureHandle blas;
		bool refit; //keeps the tree of the last build and only updates its boxes. Only the vertices may have changed since then
	};

	struct AccelerationStructureInstanceDefinition
	{
		float instanceToWorld[12];
		uint32_t instanceMask;
		uint32_t instanceID;
		size_t hitGroupShaderTableOffset;
		BottomLevelAccelerationStructureHandle blas;
		bool forceNonOpaque = false; //geometry is built opaque, this makes the instance report candidate hits (any hit / ray query) e.g. for alpha testing
	};

	struct ResourceStateDescription
	{
		ResourceUsage resourceUsage;
		AccessFlags accessFlags;
		ShaderStages shaderStagesUsedIn;

		static constexpr ResourceStateDescription defaultInitialResourceState() { return { RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE }; }
		static constexpr ResourceStateDescription defaultAfterCopyTextureState() { return { RESOURCE_USAGE_SAMPLED_TEXTURE, ACCESS_FLAGS_READ, ALL_SHADER_STAGES }; }
	};

	struct ShaderModuleDefine
	{
		const char* name;
		const char* value;
	};

	struct ShaderCompileOptions
	{
		//searched in order after the including file's own folder
		const char* const* includeDirectories = nullptr;
		size_t includeDirectoryCount = 0;
		//compiled as shader model 6.<shaderModelMinor>, e.g. 8 for SV_StartInstanceLocation
		uint32_t shaderModelMinor = 5;
	};

	struct ShaderStageCreateInfo 
	{
		ShaderStageBits stage;
		ShaderModuleHandle shaderModule;
		const char* entryPoint;
	};

	struct VertexInputAttribute
	{
		AttributeSemantic shaderInputSlot;
		ResourceFormat format;
		uint32_t perVertexOffset;
	};

	struct VertexBufferDefinition
	{
		VertexInputAttribute* attributes;
		uint32_t numberOfVertexAttributes;
		uint32_t stride;
		uint32_t vertexInputRate; // 0 for per vertex, >0 for per instance
	};

	struct BlendTargetDescription 
	{

		BlendFactor srcColor;
		BlendFactor dstColor;
		BlendOp colorBlendOp;
		BlendFactor srcAlpha;
		BlendFactor dstAlpha;
		BlendOp alphaBlendOp;
		ColorMask colorWriteMask;
		bool blendEnable;
	};

	struct BlendStateDescription
	{
		BlendTargetDescription* blendTargetDescriptions;
		uint32_t numberOfBlendTargets;
		LogicOp logicalOp;
		float blendConstants[4];
		bool enableLogicalOp;
		bool enableIndependentBlend;
	};

	struct RasterizerStateDescription
	{
		PolygonMode polygonMode;
		CullMode cullMode;
		FrontFace frontFace;
		bool depthBiasEnable;
		float depthBiasConstantFactor;
		float depthBiasClamp;
		float depthBiasSlopeFactor;
		float lineWidth;
		bool rasterizerDiscardEnable;
		bool depthClampEnable;
	};

	struct MultisampleStateDescription
	{
		uint64_t sampleMask;
		SampleCount sampleCount;
		float minSampleShading;
		bool enableSampleShading;
		bool enableAlphaToCoverage;
		bool enableAlphaToOne;
	};

	struct StencilState 
	{
		StencilOp    failOp;
		StencilOp    passOp;
		StencilOp    depthFailOp;
		CompareOp    compareOp;
		uint32_t     reference;
	};

	struct DepthStencilStateDescription
	{
		CompareOp depthCompareOp;
		StencilState stencilFront;
		StencilState stencilBack;
		uint32_t     compareMask;
		uint32_t     writeMask;
		float minDepthBounds;
		float maxDepthBounds;
		bool depthTestEnable;
		bool depthWriteEnable;
		bool depthBoundsTestEnable;
		bool stencilTestEnable;
	};

	struct SamplerDescription
	{
		Filter magFilter;
		Filter minFilter;
		Filter mipmapMode;
		SamplerAddressMode addressModeU;
		SamplerAddressMode addressModeV;
		SamplerAddressMode addressModeW;
		CompareOp compareOp;
		BorderColor borderColor;
		float mipLodBias;
		float maxAnisotropy;
		float minLod;
		float maxLod;
		bool enableAnisotropy;
		bool enableCompare;
	};

	struct ResourceTransitionBarrierDefinition
	{
		ResourceUsage usageBefore;
		AccessFlags accessBefore;
		ShaderStages shaderStagesBefore;

		ResourceUsage usageAfter;
		AccessFlags accessAfter;
		ShaderStages shaderStagesAfter;
	};

	struct DescriptorSetLayoutBinding
	{
		uint32_t bindingIndex;
		uint32_t descriptorCount;
		DescriptorType type;
		AccessFlags accessFlags;
		ShaderStages shaderStages;
		SamplerHandle* staticSamplers;
	};

	struct DescriptorSetLayoutDescription
	{
		DescriptorSetLayoutBinding* bindings;
		size_t numberOfBindings;
	};

	struct DescriptorPtr
	{
		DescriptorPtr()
			:descriptorType(UNKNOWN),
			descriptorPtr(nullptr)
		{}

		DescriptorPtr(TextureViewHandle* h)
			:descriptorType(TEXTURE),
			descriptorPtr(h)
		{}

		DescriptorPtr(BufferViewHandle* h)
			:descriptorType(BUFFER),
			descriptorPtr(h)
		{}

		DescriptorPtr(SamplerHandle* h)
			:descriptorType(SAMPLER),
			descriptorPtr(h)
		{}

		DescriptorPtr(TopLevelAccelerationStructureHandle* h)
			:descriptorType(ACCELERATION_STRUCTURE),
			descriptorPtr(h)
		{}

		TextureViewHandle* asTextureViewPtr() const
		{
			assert(descriptorType == TEXTURE);
			return (TextureViewHandle*)descriptorPtr;
		}

		BufferViewHandle* asBufferViewPtr() const
		{
			assert(descriptorType == BUFFER);
			return (BufferViewHandle*)descriptorPtr;
		}

		SamplerHandle* asSamplerPtr() const
		{
			assert(descriptorType == SAMPLER);
			return (SamplerHandle*)descriptorPtr;
		}

		TopLevelAccelerationStructureHandle* asAccelerationStructurePtr() const
		{
			assert(descriptorType == ACCELERATION_STRUCTURE);
			return (TopLevelAccelerationStructureHandle*)descriptorPtr;
		}



		enum
		{
			UNKNOWN,
			TEXTURE,
			BUFFER,
			SAMPLER,
			ACCELERATION_STRUCTURE
		} descriptorType;
		void* descriptorPtr;
	};

	struct DescriptorSetUpdate
	{
		uint32_t dstBinding;
		uint32_t dstArrayElement;
		uint32_t descriptorCount;
		DescriptorPtr descriptor;
	};

	struct PipelineLayoutDescription
	{
		const DescriptorSetLayoutHandle* descSetLayouts;
		size_t numberOfDescSetLayouts;
		//0 for none, otherwise a multiple of 4 up to MAX_PUSH_CONSTANT_SIZE_IN_BYTES
		uint32_t pushConstantSizeInBytes;
	};

	struct ComputePipelineStateDesc
	{
		ShaderStageCreateInfo shaderStage;
		PipelineLayoutHandle pipelineLayout;
	};

	struct RayHitGroupDescription
	{
		const char* hitGroupName; 
		size_t closestHitShaderIndex;
		size_t anyHitShaderIndex; 
		size_t intersectionShaderIndex;

		size_t configIndex;

		HitGroupType hitGroupType;
	};

	struct RayGenerationDescription
	{
		size_t shaderIndex;
		size_t configIndex;
	};

	struct RayMissDescription
	{
		size_t shaderIndex;
		size_t configIndex;
	};

	struct RayTraceShaderConfig
	{
		size_t maxPayloadSizeInBytes;
		size_t maxAttributeSizeInBytes;
	};


	struct RaytracePipelineStateDesc
	{
		ShaderStageCreateInfo* shaders;
		size_t numberOfShaders;

		PipelineLayoutHandle layout;

		RayTraceShaderConfig* configs;
		size_t numberOfConfigs;

		RayHitGroupDescription* hitGroupDescriptions;
		size_t numberOfHitGroupDescription;
		size_t hitGroupShaderTableConstantsSizeInBytes;

		RayGenerationDescription* rayGenerationDescriptions;
		size_t numberOfRayGenerationDescription;
		size_t rayGenShaderTableConstantsSizeInBytes;

		RayMissDescription* rayMissDescriptions;
		size_t numberOfRayMissDescription;
		size_t missShaderTableConstantsSizeInBytes; 
		
		size_t maxTraceRecursionDepth;
	};

	struct GraphicsPipelineStateDesc
	{
		const ShaderStageCreateInfo* shaderStages;
		uint32_t numberOfShaderStages;
		const VertexBufferDefinition* vertexBufferLayouts;
		uint32_t numberOfVertexBufferLayouts;

		BlendStateDescription* blendStateDescription;
		DepthStencilStateDescription* depthStencilState;
		RasterizerStateDescription* rasterizerStateDescription;
		MultisampleStateDescription* multisampleState;
		
		//either may be null when its state is dynamic, the count still applies
		ViewPort* viewports;
		ScissorRect* scissors;
		size_t numberOfViewportsAndScissors;

		PrimitiveTopology primitivetopology;
		uint32_t tesselationPatchControlPointCount;
		DynamicPipelineStates dynamicPipelineStates;

		PipelineLayoutHandle pipelineLayout;
		RenderPassHandle renderPass;
	};

	enum class GpuUploadStage
	{
		BEFORE_RENDER,
		DURING_RENDER
	};

	enum class GpuDownloadStage
	{
		AFTER_RENDER
	};

	enum class FenceType
	{
		CPU_GPU_SYNC
	};

	enum class FenceState
	{
		Unused,
		Pending,
		Signaled
	};

	struct ShaderTableEntry
	{
		size_t shaderIndexInPso; //shader index in pso (for a given type, ie. raygen, miss and hit groups all start from 0)
		size_t shaderTableIndex;
		uint8_t* shaderTableExtraData;
		size_t extraDataInBytes;
	};

	struct ImageCopySubresourceDefinition
	{
		uint32_t mip;
		uint32_t arraySliceOffset;
		uint32_t arraySliceCount;
	};

	struct ImageCopyDefinition
	{
		ImageCopySubresourceDefinition srcSubresource;
		Offset3D srcOffset;
		ImageCopySubresourceDefinition dstSubresource;
		Offset3D dstOffset;
		Extent3D extent;
	};

	struct BufferImageCopyDefinition
	{
		size_t bufferOffset;
		size_t bufferRowLength;
		size_t bufferImageHeight;
		ImageCopySubresourceDefinition imageSubresource;
		Offset3D imageOffset;
		Extent3D imageExtent;
	} ;

	struct BufferCopyDefinition
	{
		size_t	srcOffset;
		size_t	dstOffset;
		size_t	size;
	};

	struct TextureReadbackDefinition
	{
		TextureHandle src;
		TextureHandle dst;
		ImageCopyDefinition def;
	};

	struct BufferReadbackDefinition
	{
		BufferHandle src;
		BufferHandle dst;
		BufferCopyDefinition def;
	};

	//how a single subresource of a cpu mappable texture is laid out in the memory returned by map()
	struct TextureSubresourceLayout
	{
		size_t offsetInBytes;
		size_t sizeInBytes;
		size_t rowPitchInBytes;
		size_t depthPitchInBytes;
	};

	struct DrawIndirectArguments
	{
		uint32_t vertexCount;
		uint32_t instanceCount;
		uint32_t firstVertex;
		uint32_t firstInstance;
	};

	struct DrawIndexedIndirectArguments
	{
		uint32_t indexCount;
		uint32_t instanceCount;
		uint32_t firstIndex;
		int32_t vertexOffset;
		uint32_t firstInstance;
	};

	struct DispatchIndirectArguments
	{
		uint32_t threadGroupCountX;
		uint32_t threadGroupCountY;
		uint32_t threadGroupCountZ;
	};

	struct ReadbackDefinitions
	{
		TextureReadbackDefinition* textureReadbackDefinitions;
		BufferReadbackDefinition* bufferReadbackDefinitions;
		uint32_t textureReadbackCount;
		uint32_t bufferReadbackCount;
	};

	typedef uint32_t GpuTimerId;
	constexpr GpuTimerId INVALID_GPU_TIMER = uint32_t(-1);

	struct GpuTimerResult
	{
		const char* name;
		uint64_t beginTicks;
		uint64_t endTicks;
	};

	struct GpuTimerFrameResults
	{
		uint64_t frameNumber;
		const GpuTimerResult* timers;
		size_t timerCount;
		double nanosecondsPerTick;
	};

	//a GPU timestamp and the QueryPerformanceCounter value taken at the same moment
	struct GpuClockCalibration
	{
		uint64_t gpuTicks;
		uint64_t cpuQpcTicks;
		double nanosecondsPerTick;
	};

	//forward declarations
	class RenderGraph;
	class ShaderPipelineReflection;
}


#endif