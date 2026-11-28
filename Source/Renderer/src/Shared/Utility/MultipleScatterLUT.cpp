#include <Renderer/Shared/Utility/MultipleScatterLUT.h>
#include <Renderer/Shared/Utility/MultipleScatterLUTUtility.h>
#include <Renderer/Shared/CRenderer.h>
#include <Renderer/Shared/RendererCache.h>
#include <thread>
#include <chrono>

namespace
{
	using YAPT::ResourceFormat;

	// Bump the matching version whenever the integration code or its sample counts change.
	constexpr uint32_t SINGLE_SCATTER_LUT_VERSION = 1;
	constexpr uint32_t MULTI_SCATTER_LUT_VERSION = 1;
	constexpr uint32_t TRANSLUCENT_LUT_VERSION = 1;
	constexpr uint32_t SHEEN_LUT_VERSION = 1;

	struct EtaMapping
	{
		float scale;
		float bias;
		float min;
		float max;
	};
	constexpr EtaMapping DENSER_ETA_MAPPING = { 3.f, 1.f, 1.0001f, 4.0f };
	constexpr EtaMapping LIGHTER_ETA_MAPPING = { 0.69f, 0.3f, 0.3f, 0.99f };

	struct LutEntry
	{
		const char* name;
		YAPT::ResourceDimension dimension;
		glm::uvec3 size;
		float* data;
	};

	YAPT::RendererCacheProvider::ImageDefinition makeDefinition(const LutEntry& e)
	{
		YAPT::RendererCacheProvider::ImageDefinition def;
		def.dimension = e.dimension;
		def.format = MS_LUT_FORMAT;
		def.width = e.size.x;
		def.height = e.size.y;
		def.depthOrSlices = e.size.z;
		def.mips = 1;
		return def;
	}

	YAPT::RendererCacheKey makeGroupKey(const char* group, uint32_t version, const YAPT::RendererCacheKey* parent)
	{
		YAPT::RendererCacheKeyBuilder kb;
		kb.addString(group)
			.addPod(version)
			.addPod(MIN_ROUGHNESS)
			.addPod(MIN_COS_THETA)
			.addPod(ETA_EPSILON_MIN_FROM_1);
		if (parent)
		{
			kb.addKey(*parent);
		}
		return kb.finalize();
	}

	bool loadGroup(YAPT::RendererCache& cache, const YAPT::RendererCacheKey& groupKey, const LutEntry* entries, size_t count)
	{
		bool success = true;
		for (size_t i = 0; i < count && success; ++i)
		{
			const YAPT::RendererCacheProvider::ImageDefinition def = makeDefinition(entries[i]);
			success = cache.loadImage(entries[i].name, YAPT::RendererCache::makeImageKey(entries[i].name, groupKey, def), def, entries[i].data);
		}
		return success;
	}

	void storeGroup(YAPT::RendererCache& cache, const YAPT::RendererCacheKey& groupKey, const LutEntry* entries, size_t count)
	{
		for (size_t i = 0; i < count; ++i)
		{
			const YAPT::RendererCacheProvider::ImageDefinition def = makeDefinition(entries[i]);
			cache.storeImage(entries[i].name, YAPT::RendererCache::makeImageKey(entries[i].name, groupKey, def), def, entries[i].data);
		}
	}
}

namespace YAPT
{ 
	
	MultiScatteringLUTs::MultiScatteringLUTs()
		:m_renderer(nullptr)
	{

	}
	MultiScatteringLUTs::~MultiScatteringLUTs()
	{
		          
	}

	void MultiScatteringLUTs::initializeLUTStorage(CRenderer* renderer, RenderResourcesPool& pool)
	{
		m_renderer = renderer;
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_2D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SS_ALBEDO_LUT_DIM, SS_ALBEDO_LUT_DIM, 1, 1);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssDirAlbedoNoFresnelLUT.texture = pool.requestTexture(texDesc, resState, "SingleScatterDirectionalAlbedo");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_1D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SS_ALBEDO_LUT_DIM, 1, 1, 1);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssAvgDirAlbedoNoFresnelLUT.texture = pool.requestTexture(texDesc, resState, "SingleScatterAverageDirectionalAlbedo");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_3D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SSMS_ALBEDO_LUT_DIM, SSMS_ALBEDO_LUT_DIM, 1, SSMS_ALBEDO_LUT_DIM);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssmsDirAlbedoLUT.texture = pool.requestTexture(texDesc, resState, "SingleAndMultiScatterDirectionalAlbedo");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_2D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SSMS_ALBEDO_LUT_DIM, SSMS_ALBEDO_LUT_DIM, 1, 1);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssmsAvgDirAlbedoLUT.texture = pool.requestTexture(texDesc, resState, "SingleAndMultiScatterAverageDirectionalAlbedo");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_3D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SS_ALBEDO_TRANSLUCENT_LUT_DIM, SS_ALBEDO_TRANSLUCENT_LUT_DIM, 1, SS_ALBEDO_TRANSLUCENT_LUT_DIM);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssDirAlbedoTranslucentToDenserLUT.texture = pool.requestTexture(texDesc, resState, "SingleScatterDirectionalAlbedoTranslucentDenser");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_3D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SS_ALBEDO_TRANSLUCENT_LUT_DIM, SS_ALBEDO_TRANSLUCENT_LUT_DIM, 1, SS_ALBEDO_TRANSLUCENT_LUT_DIM);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssDirAlbedoTranslucentToLighterLUT.texture = pool.requestTexture(texDesc, resState, "SingleScatterDirectionalAlbedoTranslucentLighter");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_2D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SS_ALBEDO_TRANSLUCENT_LUT_DIM, SS_ALBEDO_TRANSLUCENT_LUT_DIM, 1, 1);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssAvgAlbedoTranslucentToDenserLUT.texture = pool.requestTexture(texDesc, resState, "SingleScatterAverageAlbedoTranslucentDenser");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_2D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SS_ALBEDO_TRANSLUCENT_LUT_DIM, SS_ALBEDO_TRANSLUCENT_LUT_DIM, 1, 1);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_ssAvgAlbedoTranslucentToLighterLUT.texture = pool.requestTexture(texDesc, resState, "SingleScatterAverageAlbedoTranslucentLighter");
		}
		{
			TextureDesc texDesc(ResourceDimension::TEXTURE_2D, MS_LUT_FORMAT, RESOURCE_USAGE_COPY_DESTINATION | RESOURCE_USAGE_SAMPLED_TEXTURE, SS_ALBEDO_SHEEN_LUT_DIM, SS_ALBEDO_SHEEN_LUT_DIM, 1, 1);
			ResourceStateDescription resState{ RESOURCE_USAGE_UNKNOWN, ACCESS_FLAGS_READ, SHADERSTAGE_NONE };
			m_dirAlbedoSheen.texture = pool.requestTexture(texDesc, resState, "DirectionalAlbedoSheen");
		}
		 
		
	}
	   

	void MultiScatteringLUTs::generateSingleScatterAlbedoLUTs(float* directionalAlbedoOUT, float* avgAlbedoOUT)
	{
		
			constexpr size_t WORKITEMSCOUNT = 8;
			struct WorkItems
			{
				float* singleScatterAlbedoOut;
				float* singleScatterAvgAlbedoOut;
				size_t from;
				size_t to;
			};

			std::array< WorkItems, WORKITEMSCOUNT> items;
			size_t steps = (SS_ALBEDO_LUT_DIM + WORKITEMSCOUNT - 1) / WORKITEMSCOUNT;
			std::array<JobHandle, WORKITEMSCOUNT> deps;

			for (size_t i = 0; i < WORKITEMSCOUNT; ++i)
			{
				items[i].singleScatterAlbedoOut = directionalAlbedoOUT;
				items[i].singleScatterAvgAlbedoOut = avgAlbedoOUT;
				items[i].from = i * steps;
				items[i].to = min((i + 1) * steps, size_t(SS_ALBEDO_LUT_DIM));
			}

			auto integrateSingleScatterLookups = [](void* usrData)
			{
				//directional albedo (no fresnel)
				WorkItems* items = static_cast<WorkItems*>(usrData);
				float* singleScatterAlbedo = items->singleScatterAlbedoOut;


				for (size_t y = items->from; y < items->to; ++y)
				{
					for (size_t x = 0; x < SS_ALBEDO_LUT_DIM; ++x)
					{
						float cosTheta = float(x) / (SS_ALBEDO_LUT_DIM - 1);
						float roughness = float(y) / (SS_ALBEDO_LUT_DIM - 1);

						float albedo = integrateDirectionalSingleScatterGGXAlbedoNoFresnel(roughness, max(cosTheta, MIN_COS_THETA));
						singleScatterAlbedo[y * SS_ALBEDO_LUT_DIM + x] = albedo;
					}
				}

				//average directional albedo
				float* singleScatterAvgAlbedo = items->singleScatterAvgAlbedoOut;

				for (size_t y = items->from; y < items->to; ++y)
				{
					singleScatterAvgAlbedo[y] = integrateAverageAlbedo(singleScatterAlbedo + y * SS_ALBEDO_LUT_DIM, SS_ALBEDO_LUT_DIM); // multiply by PI intentionally omitted (done in the shader)
				}

			};

			for (size_t i = 0; i < WORKITEMSCOUNT; ++i)
			{
				deps[i] = m_renderer->getJobSystem().submit(integrateSingleScatterLookups, &items[i]);
			}


			m_renderer->getJobSystem().wait(m_renderer->getJobSystem().combineDependencies(deps.data(), WORKITEMSCOUNT));
		
	}

	void MultiScatteringLUTs::generateMultiScatterAlbedoLUTs(const float* directionalAlbedo, const float* avgAlbedo, float* directionalMultiScatterAlbedoOUT, float* avgMultiScatterAlbedoOUT)
	{
		struct WorkItems
		{
			float* fullScatteringAlbedoOut;
			float* fullScatteringAvgAlbedoOut;
			const float* singleScatteringAlbedo;
			const float* singleScatteringAvgAlbedo;

			size_t from;
			size_t to;
		};

		constexpr size_t WORKITEMSCOUNT = 8;
		std::array<WorkItems, WORKITEMSCOUNT> items;
		std::array<JobHandle, WORKITEMSCOUNT> deps;
		size_t steps = (SSMS_ALBEDO_LUT_DIM + WORKITEMSCOUNT - 1) / WORKITEMSCOUNT;

		for (size_t i = 0; i < WORKITEMSCOUNT; ++i)
		{
			items[i].fullScatteringAlbedoOut = directionalMultiScatterAlbedoOUT;
			items[i].fullScatteringAvgAlbedoOut = avgMultiScatterAlbedoOUT;
			items[i].singleScatteringAlbedo = directionalAlbedo;
			items[i].singleScatteringAvgAlbedo = avgAlbedo;

			items[i].from = i * steps;
			items[i].to = min((i + 1) * steps, size_t(SS_ALBEDO_LUT_DIM));
		}


		auto integrateFullScatteringLookups = [](void* usrData)
		{
			WorkItems* item = static_cast<WorkItems*>(usrData);

			//directional multiscatter albedo
			float* fullScatteringAlbedo = item->fullScatteringAlbedoOut;
			for (size_t z = item->from; z < item->to; ++z)
			{

				for (size_t y = 0; y < SSMS_ALBEDO_LUT_DIM; ++y)
				{

					float roughness = float(y) / (SSMS_ALBEDO_LUT_DIM - 1);
					for (size_t x = 0; x < SSMS_ALBEDO_LUT_DIM; ++x)
					{
						float cosTheta = float(x) / (SSMS_ALBEDO_LUT_DIM - 1);
						float etaR = float(z) / (SSMS_ALBEDO_LUT_DIM - 1);
						etaR = 1.f + etaR * 3.f;
						 
						etaR = max(etaR, 1.f + ETA_EPSILON_MIN_FROM_1);

						float albedo = integrateSingleAndMultiScatterGGXAlbedo(roughness, max(cosTheta, MIN_COS_THETA), etaR, item->singleScatteringAlbedo, item->singleScatteringAvgAlbedo);
						size_t index = z * SSMS_ALBEDO_LUT_DIM * SSMS_ALBEDO_LUT_DIM + (y * SSMS_ALBEDO_LUT_DIM) + x;
						fullScatteringAlbedo[index] = albedo;
					}
				}

			}

			//average multiscattering albedo
			float* fullScatteringAvgAlbedo = item->fullScatteringAvgAlbedoOut;
			for (size_t z = item->from; z < item->to; ++z)
			{
				for (size_t y = 0; y < SSMS_ALBEDO_LUT_DIM; ++y)
				{
					size_t srcIndex = z * SSMS_ALBEDO_LUT_DIM * SSMS_ALBEDO_LUT_DIM + (y * SSMS_ALBEDO_LUT_DIM);
					fullScatteringAvgAlbedo[z * SSMS_ALBEDO_LUT_DIM + y] = integrateAverageAlbedo(fullScatteringAlbedo + srcIndex, SSMS_ALBEDO_LUT_DIM); // multiply by PI intentionally omitted (done in the shader)
				}

			}

		};
		              
		for (size_t i = 0; i < WORKITEMSCOUNT; ++i)
		{
			deps[i] = m_renderer->getJobSystem().submit(integrateFullScatteringLookups, &items[i]);
		}


		m_renderer->getJobSystem().wait(m_renderer->getJobSystem().combineDependencies(deps.data(), WORKITEMSCOUNT));
	}

	void MultiScatteringLUTs::generateDirectionalAlbedoSheenLUT(float* directionalAlbedoOUT)
	{
		constexpr size_t WORKITEMSCOUNT = 8;
		struct WorkItems
		{
			float* singleScatterAlbedoOut;

			size_t from;
			size_t to;
		};

		std::array< WorkItems, WORKITEMSCOUNT> items;
		std::array<JobHandle, WORKITEMSCOUNT> deps;
		size_t steps = (SS_ALBEDO_SHEEN_LUT_DIM + WORKITEMSCOUNT - 1) / WORKITEMSCOUNT;

		for (size_t i = 0; i < WORKITEMSCOUNT; ++i)
		{
			items[i].singleScatterAlbedoOut = directionalAlbedoOUT;

			items[i].from = i * steps;
			items[i].to = min((i + 1) * steps, size_t(SS_ALBEDO_SHEEN_LUT_DIM));
		}

		auto integrateSingleScatterLookups = [](void* usrData)
		{
			//directional albedo (no fresnel)
			WorkItems* items = static_cast<WorkItems*>(usrData);
			float* singleScatterAlbedo = items->singleScatterAlbedoOut;


			for (size_t y = items->from; y < items->to; ++y)
			{
				for (size_t x = 0; x < SS_ALBEDO_SHEEN_LUT_DIM; ++x)
				{
					float cosTheta = float(x) / (SS_ALBEDO_SHEEN_LUT_DIM - 1);
					float roughness = float(y) / (SS_ALBEDO_SHEEN_LUT_DIM - 1);

					float albedo = integrateDirectionalSingleScatterAlbedoSheenNoFresnel(roughness, max(cosTheta, MIN_COS_THETA));
					singleScatterAlbedo[y * SS_ALBEDO_SHEEN_LUT_DIM + x] = albedo;
				}
			}
		};

		for (size_t i = 0; i < WORKITEMSCOUNT; ++i)
		{
			deps[i] = m_renderer->getJobSystem().submit(integrateSingleScatterLookups, &items[i]);
		}

		m_renderer->getJobSystem().wait(m_renderer->getJobSystem().combineDependencies(deps.data(), deps.size()));

	}

	void MultiScatteringLUTs::generateTranslucentScatterAlbedoLUTs(float* directionalTranslucentScatterAlbedoDenserOUT, float* directionalTranslucentScatterAlbedoLighterOUT,
		float* avgTranslucentScatterAlbedoDenserOUT, float* avgTranslucentScatterAlbedoLighterOUT)
	{
		struct Batch
		{
			float* translucentScatterAlbedoOut;
			float* translucentAvgScatterAlbedoOut;
			size_t from;
			size_t to;
			float etaScale;
			float etaBias;
			float etaMin;
			float etaMax;
		};

		constexpr size_t BATCHES_COUNT = 8;
		std::array<JobHandle, BATCHES_COUNT * 2> deps;
		size_t steps = (SS_ALBEDO_TRANSLUCENT_LUT_DIM + BATCHES_COUNT - 1) / BATCHES_COUNT;

		std::array< Batch, BATCHES_COUNT> batchesDense;
		for (size_t i = 0; i < BATCHES_COUNT; ++i)
		{
			batchesDense[i].translucentScatterAlbedoOut = directionalTranslucentScatterAlbedoDenserOUT;
			batchesDense[i].translucentAvgScatterAlbedoOut = avgTranslucentScatterAlbedoDenserOUT;

			batchesDense[i].from = i * steps;
			batchesDense[i].to = min((i + 1) * steps, size_t(SS_ALBEDO_TRANSLUCENT_LUT_DIM));

			batchesDense[i].etaScale = DENSER_ETA_MAPPING.scale;
			batchesDense[i].etaBias = DENSER_ETA_MAPPING.bias;
			batchesDense[i].etaMin = DENSER_ETA_MAPPING.min;
			batchesDense[i].etaMax = DENSER_ETA_MAPPING.max;
		}

		 
		auto integrateTranslucentScattering = [](void* usrData)
		{
			Batch* item = static_cast<Batch*>(usrData);

			//directional multiscatter albedo
			float* translucentScatterAlbedo = item->translucentScatterAlbedoOut;
			for (size_t z = item->from; z < item->to; ++z)
			{
				for (size_t y = 0; y < SS_ALBEDO_TRANSLUCENT_LUT_DIM; ++y)
				{
					float roughness = float(y) / (SS_ALBEDO_TRANSLUCENT_LUT_DIM - 1);
					for (size_t x = 0; x < SS_ALBEDO_TRANSLUCENT_LUT_DIM; ++x)
					{
						float cosTheta = float(x) / (SS_ALBEDO_TRANSLUCENT_LUT_DIM - 1);
						float etaR = float(z) / (SS_ALBEDO_TRANSLUCENT_LUT_DIM - 1);

						etaR = item->etaScale * etaR + item->etaBias;
						etaR = glm::clamp(etaR, item->etaMin, item->etaMax);

						float albedo = integrateDirectionalSingleScatterGGXAlbedoTranslucent(etaR, roughness, max(cosTheta, MIN_COS_THETA));
						size_t index = z * SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM + (y * SS_ALBEDO_TRANSLUCENT_LUT_DIM) + x;
						translucentScatterAlbedo[index] = albedo;
					}
				}
				     
			}                           
			//average  albedo
			float* AvgAlbedo = item->translucentAvgScatterAlbedoOut;
			for (size_t z = item->from; z < item->to; ++z)
			{
				for (size_t y = 0; y < SS_ALBEDO_TRANSLUCENT_LUT_DIM; ++y)
				{
					size_t srcIndex = z * SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM + (y * SS_ALBEDO_TRANSLUCENT_LUT_DIM);
					AvgAlbedo[z * SS_ALBEDO_TRANSLUCENT_LUT_DIM + y] = integrateAverageAlbedo(translucentScatterAlbedo + srcIndex, SS_ALBEDO_TRANSLUCENT_LUT_DIM); // multiply by PI intentionally omitted (done in the shader)
				}

			}

		};

		for (size_t i = 0; i < BATCHES_COUNT; ++i)
		{
			deps[i] = m_renderer->getJobSystem().submit(integrateTranslucentScattering, &batchesDense[i]);
		}


		std::array< Batch, BATCHES_COUNT> batchesLight;
		for (size_t i = 0; i < BATCHES_COUNT; ++i)
		{
			batchesLight[i].translucentScatterAlbedoOut = directionalTranslucentScatterAlbedoLighterOUT;
			batchesLight[i].translucentAvgScatterAlbedoOut = avgTranslucentScatterAlbedoLighterOUT;

			batchesLight[i].from = i * steps;
			batchesLight[i].to = min((i + 1) * steps, size_t(SS_ALBEDO_TRANSLUCENT_LUT_DIM));

			batchesLight[i].etaScale = LIGHTER_ETA_MAPPING.scale;
			batchesLight[i].etaBias = LIGHTER_ETA_MAPPING.bias;
			batchesLight[i].etaMin = LIGHTER_ETA_MAPPING.min;
			batchesLight[i].etaMax = LIGHTER_ETA_MAPPING.max;
		}


		    
		for (size_t i = 0; i < BATCHES_COUNT; ++i)
		{
			deps[BATCHES_COUNT + i] = m_renderer->getJobSystem().submit(integrateTranslucentScattering, &batchesLight[i]);
		}

		m_renderer->getJobSystem().wait(m_renderer->getJobSystem().combineDependencies(deps.data(), deps.size()));
	}
        
	void MultiScatteringLUTs::initializeLUTContents()
	{
		std::vector<float> singleScatterDirAlbedo;
		singleScatterDirAlbedo.resize(SS_ALBEDO_LUT_DIM * SS_ALBEDO_LUT_DIM);
		     

		std::vector<float> singleScatterAvgDirAlbedo;
		singleScatterAvgDirAlbedo.resize(SS_ALBEDO_LUT_DIM);

		std::vector<float> singleAndMultiScatterDirAlbedo;
		singleAndMultiScatterDirAlbedo.resize(SSMS_ALBEDO_LUT_DIM * SSMS_ALBEDO_LUT_DIM * SSMS_ALBEDO_LUT_DIM);

		std::vector<float> multiScatterAvgDirAlbedo;
		multiScatterAvgDirAlbedo.resize(SSMS_ALBEDO_LUT_DIM * SSMS_ALBEDO_LUT_DIM);

		std::vector<float> singleScatterTranslucentDirAlbedoDenser;
		singleScatterTranslucentDirAlbedoDenser.resize(SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM);

		std::vector<float> singleScatterTranslucentDirAlbedoLighter;
		singleScatterTranslucentDirAlbedoLighter.resize(SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM);

		std::vector<float> singleScatterTranslucentAvgAlbedoDenser;
		singleScatterTranslucentAvgAlbedoDenser.resize(SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM);
		  
		std::vector<float> singleScatterTranslucentAvgAlbedoLighter;
		singleScatterTranslucentAvgAlbedoLighter.resize(SS_ALBEDO_TRANSLUCENT_LUT_DIM * SS_ALBEDO_TRANSLUCENT_LUT_DIM);

		std::vector<float> dirAlbedoSheen;
		dirAlbedoSheen.resize(SS_ALBEDO_SHEEN_LUT_DIM * SS_ALBEDO_SHEEN_LUT_DIM);

		RendererCache& cache = m_renderer->getRendererCache();

		const RendererCacheKey singleScatterKey = makeGroupKey("MS.SingleScatter", SINGLE_SCATTER_LUT_VERSION, nullptr);
		const LutEntry singleScatterLuts[] = {
			{ "DirectionalAlbedoNoFresnel", ResourceDimension::TEXTURE_2D, glm::uvec3(SS_ALBEDO_LUT_DIM, SS_ALBEDO_LUT_DIM, 1), singleScatterDirAlbedo.data() },
			{ "AverageAlbedoNoFresnel", ResourceDimension::TEXTURE_1D, glm::uvec3(SS_ALBEDO_LUT_DIM, 1, 1), singleScatterAvgDirAlbedo.data() } };
		if (!loadGroup(cache, singleScatterKey, singleScatterLuts, countOf(singleScatterLuts)))
		{
			generateSingleScatterAlbedoLUTs(singleScatterDirAlbedo.data(), singleScatterAvgDirAlbedo.data());
			storeGroup(cache, singleScatterKey, singleScatterLuts, countOf(singleScatterLuts));
		}

		const RendererCacheKey multiScatterKey = makeGroupKey("MS.MultiScatter", MULTI_SCATTER_LUT_VERSION, &singleScatterKey);
		const LutEntry multiScatterLuts[] = {
			{ "DirectionalMultiscatteringAlbedo", ResourceDimension::TEXTURE_3D, glm::uvec3(SSMS_ALBEDO_LUT_DIM, SSMS_ALBEDO_LUT_DIM, SSMS_ALBEDO_LUT_DIM), singleAndMultiScatterDirAlbedo.data() },
			{ "AverageMultiscatteringAlbedo", ResourceDimension::TEXTURE_2D, glm::uvec3(SSMS_ALBEDO_LUT_DIM, SSMS_ALBEDO_LUT_DIM, 1), multiScatterAvgDirAlbedo.data() } };
		if (!loadGroup(cache, multiScatterKey, multiScatterLuts, countOf(multiScatterLuts)))
		{
			generateMultiScatterAlbedoLUTs(singleScatterDirAlbedo.data(), singleScatterAvgDirAlbedo.data(), singleAndMultiScatterDirAlbedo.data(), multiScatterAvgDirAlbedo.data());
			storeGroup(cache, multiScatterKey, multiScatterLuts, countOf(multiScatterLuts));
		}

		RendererCacheKey translucentKey;
		{
			RendererCacheKeyBuilder kb;
			kb.addKey(makeGroupKey("MS.Translucent", TRANSLUCENT_LUT_VERSION, nullptr))
				.addPod(DENSER_ETA_MAPPING)
				.addPod(LIGHTER_ETA_MAPPING);
			translucentKey = kb.finalize();
		}
		const glm::uvec3 translucent3D(SS_ALBEDO_TRANSLUCENT_LUT_DIM, SS_ALBEDO_TRANSLUCENT_LUT_DIM, SS_ALBEDO_TRANSLUCENT_LUT_DIM);
		const glm::uvec3 translucent2D(SS_ALBEDO_TRANSLUCENT_LUT_DIM, SS_ALBEDO_TRANSLUCENT_LUT_DIM, 1);
		const LutEntry translucentLuts[] = {
			{ "DirectionalAlbedoTranslucentDenser", ResourceDimension::TEXTURE_3D, translucent3D, singleScatterTranslucentDirAlbedoDenser.data() },
			{ "AverageAlbedoTranslucentDenser", ResourceDimension::TEXTURE_2D, translucent2D, singleScatterTranslucentAvgAlbedoDenser.data() },
			{ "DirectionalAlbedoTranslucentLighter", ResourceDimension::TEXTURE_3D, translucent3D, singleScatterTranslucentDirAlbedoLighter.data() },
			{ "AverageAlbedoTranslucentLighter", ResourceDimension::TEXTURE_2D, translucent2D, singleScatterTranslucentAvgAlbedoLighter.data() } };
		if (!loadGroup(cache, translucentKey, translucentLuts, countOf(translucentLuts)))
		{
			generateTranslucentScatterAlbedoLUTs(singleScatterTranslucentDirAlbedoDenser.data(), singleScatterTranslucentDirAlbedoLighter.data(),
				singleScatterTranslucentAvgAlbedoDenser.data(), singleScatterTranslucentAvgAlbedoLighter.data());
			storeGroup(cache, translucentKey, translucentLuts, countOf(translucentLuts));
		}

		const RendererCacheKey sheenKey = makeGroupKey("MS.Sheen", SHEEN_LUT_VERSION, nullptr);
		const LutEntry sheenLuts[] = {
			{ "DirectionalAlbedoSheen", ResourceDimension::TEXTURE_2D, glm::uvec3(SS_ALBEDO_SHEEN_LUT_DIM, SS_ALBEDO_SHEEN_LUT_DIM, 1), dirAlbedoSheen.data() } };
		if (!loadGroup(cache, sheenKey, sheenLuts, countOf(sheenLuts)))
		{
			generateDirectionalAlbedoSheenLUT(dirAlbedoSheen.data());
			storeGroup(cache, sheenKey, sheenLuts, countOf(sheenLuts));
		}

		TextureDataDefinition texData;         
		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SS_ALBEDO_LUT_DIM;
		texData.data = singleScatterDirAlbedo.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssDirAlbedoNoFresnelLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);
		   
		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SS_ALBEDO_LUT_DIM;
		texData.data = singleScatterAvgDirAlbedo.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssAvgDirAlbedoNoFresnelLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);
		
		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SSMS_ALBEDO_LUT_DIM;
		texData.data = singleAndMultiScatterDirAlbedo.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssmsDirAlbedoLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);
		
		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SSMS_ALBEDO_LUT_DIM;
		texData.data = multiScatterAvgDirAlbedo.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssmsAvgDirAlbedoLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);

		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SS_ALBEDO_TRANSLUCENT_LUT_DIM;
		texData.data = singleScatterTranslucentDirAlbedoDenser.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssDirAlbedoTranslucentToDenserLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);

		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SS_ALBEDO_TRANSLUCENT_LUT_DIM;
		texData.data = singleScatterTranslucentDirAlbedoLighter.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssDirAlbedoTranslucentToLighterLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);
		
		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SS_ALBEDO_TRANSLUCENT_LUT_DIM;
		texData.data = singleScatterTranslucentAvgAlbedoDenser.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssAvgAlbedoTranslucentToDenserLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);

		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SS_ALBEDO_TRANSLUCENT_LUT_DIM;
		texData.data = singleScatterTranslucentAvgAlbedoLighter.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_ssAvgAlbedoTranslucentToLighterLUT.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);

		texData.rowPitchInBytes = size_t(getFormatSizeInBytes(MS_LUT_FORMAT)) * SS_ALBEDO_SHEEN_LUT_DIM;
		texData.data = dirAlbedoSheen.data();
		Gfx::uploadTexture(m_renderer->getGfxHandle(), m_dirAlbedoSheen.texture, 0, 1, 0, 1, &texData, GpuUploadStage::BEFORE_RENDER);
		 
		       
		/*//check energy 
		{
			for (size_t y = 0; y < SS_ALBEDO_TRANSLUCENT_LUT_DIM; ++y)
			{
				float sumSS = 0.f;
				float sumMS = 0.f;

				float eta = 2.5f;
				float roughness = float(y) / (SS_ALBEDO_TRANSLUCENT_LUT_DIM - 1);
				for (size_t x = 0; x < SS_ALBEDO_TRANSLUCENT_LUT_DIM; ++x)
				{
					float cosTheta = float(x) / (SS_ALBEDO_TRANSLUCENT_LUT_DIM - 1);

					float ms = integrateDirectionalMultiScatterAlbedoTranslucent(eta, roughness, max(cosTheta, MIN_COS_THETA), singleScatterTranslucentDirAlbedoDenser.data(),
						singleScatterTranslucentAvgAlbedoDenser.data(), singleScatterTranslucentDirAlbedoLighter.data(), singleScatterTranslucentAvgAlbedoLighter.data());

					float ss = integrateDirectionalSingleScatterAlbedoTranslucent(eta, roughness, max(cosTheta, MIN_COS_THETA));

					sumSS += ss * cosTheta;
					sumMS += ms * cosTheta;
				}

				sumSS = 2 * PI * sumSS / SS_ALBEDO_TRANSLUCENT_LUT_DIM;
				sumMS = 2 * PI * sumMS / SS_ALBEDO_TRANSLUCENT_LUT_DIM;

				YAPT_LOG_DEBUG("Eta: %f, Roughness: %f, Sum SS: %f, Sum MS: %f Combined: %f", eta, roughness, sumSS, sumMS, sumSS + sumMS );

			}

		}*/
		                  
		m_ssDirAlbedoNoFresnelLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssDirAlbedoNoFresnelLUT.texture, { MS_LUT_FORMAT });
		m_ssAvgDirAlbedoNoFresnelLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssAvgDirAlbedoNoFresnelLUT.texture, { MS_LUT_FORMAT });
		m_ssmsDirAlbedoLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssmsDirAlbedoLUT.texture, { MS_LUT_FORMAT });
		m_ssmsAvgDirAlbedoLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssmsAvgDirAlbedoLUT.texture, { MS_LUT_FORMAT });
		m_ssDirAlbedoTranslucentToDenserLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssDirAlbedoTranslucentToDenserLUT.texture, { MS_LUT_FORMAT });
		m_ssDirAlbedoTranslucentToLighterLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssDirAlbedoTranslucentToLighterLUT.texture, { MS_LUT_FORMAT });
		m_ssAvgAlbedoTranslucentToDenserLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssAvgAlbedoTranslucentToDenserLUT.texture, { MS_LUT_FORMAT });
		m_ssAvgAlbedoTranslucentToLighterLUT.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_ssAvgAlbedoTranslucentToLighterLUT.texture, { MS_LUT_FORMAT });
		
		m_dirAlbedoSheen.textureView = Gfx::getTextureView(m_renderer->getGfxHandle(), m_dirAlbedoSheen.texture, { MS_LUT_FORMAT });
	}

}