#pragma once

#include <Math/Math.h>
#include <Renderer/Shared/RendererVariableHandles.h>
#include <Gfx/GfxTypes.h>
#include <spectralConstants.h>
#include <lightTypes.h>
#include <PathTracer/PathIntegratorSubStage.h>
#include <PathTracer/EnvironmentImportanceMap.h>
#include <Renderer/Shared/Utility/PostProcessUtility.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/SceneInstanceData.h>
#include <array>
#include <Common/Vector.h>

namespace YAPT
{
	constexpr uint32_t NUMBER_OF_RANDOM_SAMPLES = 1;
	constexpr uint32_t NUMBER_OF_RANDOM_SAMPLE_DIMENSIONS = 256; //keep in sync with shader
	constexpr size_t ENVIRONMENT_TYPE_NONE = 0;
	constexpr size_t ENVIRONMENT_TYPE_CUBE = 1;
	constexpr size_t ENVIRONMENT_TYPE_LONGLAT = 2;

	constexpr uint32_t CONSTANTS_FLAG_DISABLE_TEXEL_JITTER = YAPTBIT(1);

	struct RaytraceConstantData
	{
		mat4p uvToView;
		mat4p viewToUV;
		mat4p worldToView;
		mat4p viewToWorld;
		vec4p worldBoundsMin;
		vec4p worldBoundsMax;
		vec4p cameraPosition;
		vec4p targetTexDimensions;
		vec4p targetOffsetScaleBias;
		vec2p rayUVOffset;
		uint32_t maxRayDepth;
		uint32_t envTextureIndex;
		uint32_t envType;
		float envIntensityScale;
		uint32_t lightCount;
		uint32_t flags;
		uint32_t regularizeAfterVertices;
		uint32_t punctualLightCount;
		float lightPower; //estimate for all lights without the environment
		uint32_t pad0;
		vec4p lensParams; //x: aperture radius, y: focus distance, z: view space forward z sign, w: unused
	};

	struct RandomSamples
	{
		uint32_t samples[NUMBER_OF_RANDOM_SAMPLES * NUMBER_OF_RANDOM_SAMPLE_DIMENSIONS];
	};

	class RenderGraph;
	class BindlessMaterialManager;
	class BindlessMeshManager;
	struct PunctualLightParameters;

	class RaytraceCommonResources
	{
	public:

		struct LightEntryGPU
		{
			mat4p transform;
			mat4p transformInvTransp;
			vec4p centerRadius;
			uint32_t meshIndex;
			uint32_t matIndex;
			uint32_t instanceIndex;
			uint32_t lightType;
			vec4p positionCosInner;
			vec4p directionCosOuter;
			vec4p intensity;
			float selectionPDF;
			float aliasThreshold;
			uint32_t aliasIndex;
			float punctualSelectionPDF;
			float punctualAliasThreshold;
			uint32_t punctualAliasIndex;
			uint32_t pad0;
			uint32_t pad1;
		};

		struct PrepareParams
		{
			JobScheduler* prepareTasksPool;

		};

		struct  UpdateParams
		{
			JobScheduler* updateTasksPool;
			size_t sampleOffset;
			size_t spectralSampleOffset;
			uvec4p targetOffsetScaleBias;
			uvec2p raysPerFrame;
			uvec2p renderResolution;
		};


		RaytraceCommonResources();
		~RaytraceCommonResources();

		static void setupCommonSamplers(CRenderer* rend, PipelineLayoutHelper& helper, const ShaderPipelineReflection& refl, ShaderModuleType module);

		//environmentImportance: for integrators that sample the environment, nullptr otherwise. Initialized, updated and shut down by its owner
		void initialize(CRenderer* rend, RenderResourcesPool* resourcesPool, BindlessMaterialManager* matMngr, BindlessMeshManager* meshMngr, const EnvironmentImportanceMap* environmentImportance = nullptr);
		void shutdown();
		void updateCommonResourcesToDescriptorSet(DescriptorSetHandle handle);
		BufferViewHandle getConstantsView() { return m_rayTraceConstants.getView(); }
		JobHandle prepare(const RaytraceCommonResources::PrepareParams& params);
		JobHandle update(const RaytraceCommonResources::UpdateParams& params);

		void sceneChanged();

	private:
		constexpr static uint32_t COMBINE_BOUNDS_MAX_JOBS = 8;

		struct CombineBoundsJobItem
		{
			const AABB* objectBounds;
			size_t boundsOffset;
			size_t boundsCount;
			AABB combinedBounds;
		};

		void updateSamples(size_t sampleOffset);
		JobHandle setupLightDataJob(JobScheduler* threadPool);
		//returns the estimated power of all lights
		float uploadLightData();
		float estimateMeshLightPower(size_t meshLightIndex) const;
		float estimatePunctualLightPower(const PunctualLightParameters& light) const;
		JobHandle setupWorldBoundsJob(JobScheduler* threadPool);


		CRenderer* m_renderer;
		BindlessMaterialManager* m_materialMngr;
		BindlessMeshManager* m_meshMngr;
		const EnvironmentImportanceMap* m_environmentImportance;
		FixedSizeGpuBufferHelper<RaytraceConstantData> m_rayTraceConstants;
		FixedSizeGpuBufferHelper<RandomSamples> m_randomSamples;
		SceneInstanceData m_instanceData;
		DynamicSizeGpuBufferHelper<LightEntryGPU> m_lightDataGPU;
		DynamicSizeGpuBufferHelper<float> m_instanceLightSelectionPDFs;

		Vector<float> m_lightSelectionPDFs;
		Vector<float> m_lightAliasThresholds;
		Vector<uint32_t> m_lightAliasIndices;
		Vector<float> m_punctualSelectionPDFs;
		Vector<float> m_punctualAliasThresholds;
		Vector<uint32_t> m_punctualAliasIndices;

		std::array<CombineBoundsJobItem, COMBINE_BOUNDS_MAX_JOBS> m_combineBoundsJobs;
		AABB m_worldBounds;
		std::array<uint64_t, 3> m_worldBoundsVersions; //of everything the bounds of the render objects depend on

		struct RendererVars
		{
			IntVarHandle regularizeAfterVertices;
			FloatVarHandle apertureRadius;
			FloatVarHandle focusDistance;
			FloatVarHandle envIntensityScale;
			TextureVarHandle skybox;
		};
		RendererVars m_rendererVars;
	};

}