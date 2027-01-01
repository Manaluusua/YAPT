#pragma once

#include <Math/Math.h>
#include <Common/JobScheduler.h>
#include <Common/Vector.h>
#include <RealtimeRenderer/RealtimeGIChanges.h>
#include <Renderer/Shared/Utility/GpuBufferHelper.h>

namespace YAPT
{
	class CRenderer;
	class RealtimeSceneResources;
	class RealtimeLightData;

	//keep in sync with realtime/gi/lightTree.hlsl
	struct LightTreeNode
	{
		vec3p boundsMin; //of the centers of the lights below the node
		float power;
		vec3p boundsMax;
		float limit; //the largest range, in the tree of emitters the smallest radius
	};

	//Lets shaders pick a light that is important at a point. There are two balanced binary trees, one for the point and spot lights and one
	//for the emissive submeshes (emitters), and a list of the directional lights. The lights are the ones of RealtimeLightData.
	class RealtimeLightTree
	{
	public:
		RealtimeLightTree();

		void init(CRenderer* renderer, const RealtimeSceneResources* sceneResources, const RealtimeLightData* lightData);
		void shutdown();
		//after the scene resources and the lights. Counts and views are final when it returns, the jobs write the buffers
		JobHandle update(JobScheduler& jobs);

		//point and spot lights
		uint32_t getPunctualLightCount() const { return (uint32_t)m_punctualTree.getLightCount(); }
		uint32_t getDirectionalLightCount() const { return (uint32_t)m_directionalLights.size(); }
		uint32_t getEmitterCount() const { return (uint32_t)m_emitterTree.getLightCount(); }

		//LightTreeNode: the punctual tree, then the one of the emitters
		BufferViewHandle getNodesView() const { return m_nodesBuffer.getBufferViewHandle(); }
		//uint: the light indices of the punctual tree in its order, those of the directional lights, the instance indices of the emitters in their order
		BufferViewHandle getIndicesView() const { return m_indicesBuffer.getBufferViewHandle(); }

		//After the jobs. The ones that may have changed in the last update are those of getChangedEmitters, or all
		const Vector<GILightSource>& getEmitterSources() const { return m_emitterSources; }
		const Vector<uint32_t>& getChangedEmitters() const { return m_changedEmitters; }
		bool haveAllEmittersChanged() const { return m_allEmittersChanged; }

	private:

		//Built from the root down, by splitting the lights at the median of the longest axis. While the lights are the same and only change or move,
		//their order stays and only the nodes are calculated again. Large trees are split into subtrees, each of which is done by a job of its own
		class Tree
		{
		public:
			struct Light
			{
				vec3p center;
				float power;
				float limit; //range or radius
				uint32_t index; //for the shader
				uint64_t id; //tells whether it is still the same light
			};

			explicit Tree(bool keepsLargestLimit); //otherwise the smallest one

			size_t getLightCount() const { return m_lights.size(); }
			size_t getNodeCount() const { return m_nodes.size(); }
			const LightTreeNode* getNodes() const { return m_nodes.data(); }
			//in the order of the tree
			uint32_t getLightIndex(size_t i) const { return m_lights[m_order[i]].index; }

			void beginUpdate(size_t lightCount);
			//gatherLights: a job that calls setLight for every light that may have changed, and then prepareSubtrees
			JobHandle submitUpdate(JobScheduler& jobs, JobFunc gatherLights, void* userData);
			void setLight(size_t i, const Light& light);
			void prepareSubtrees();
			//after the jobs. Returns false if nothing changed
			bool finishUpdate();

		private:
			static constexpr size_t MAX_SUBTREE_LEVELS = 3;
			static constexpr size_t MIN_LIGHTS_TO_SPLIT = 2048;
			static constexpr uint32_t MAX_REFITS = 60;

			struct Range
			{
				size_t node;
				size_t firstLight;
				size_t lightCount;
			};

			struct SubtreeJob
			{
				Tree* tree;
				size_t subtree;
			};

			Range getSubtree(size_t level, size_t i) const;
			void sortIntoHalves(const Range& range);
			void updateNodes(const Range& range);
			void combineChildren(const Range& range);

			Vector<Light> m_lights;
			Vector<uint32_t> m_order; //indices in m_lights
			Vector<LightTreeNode> m_nodes;
			SubtreeJob m_subtreeJobs[1 << MAX_SUBTREE_LEVELS];
			size_t m_subtreeLevels;
			const bool m_keepsLargestLimit;
			bool m_hasChanged;
			bool m_needsRebuild;
			uint32_t m_refitCount;
		};

		bool findChangedEmitters();
		void gatherPunctualLights();
		void updateEmitters();
		void updateEmitter(size_t emitter);
		void upload();
		void uploadTree(const Tree& tree, size_t firstNode, size_t firstIndex);

		CRenderer* m_renderer;
		const RealtimeSceneResources* m_sceneResources;
		const RealtimeLightData* m_lightData;

		Tree m_punctualTree;
		Tree m_emitterTree;
		bool m_updatesPunctualTree;
		bool m_updatesEmitterTree;
		bool m_uploadsEverything;
		Vector<uint32_t> m_directionalLights;

		//emitters are numbered like LightManager::getAllLightReferences
		Vector<uint32_t> m_firstEmitters; //by render object id, NO_EMITTER for objects without
		Vector<uint32_t> m_posedEmitters;
		Vector<uint32_t> m_changedEmitters;
		Vector<GILightSource> m_emitterSources;
		bool m_allEmittersChanged;

		uint64_t m_lastLightVersion;
		uint64_t m_lastEmitterVersion;
		uint64_t m_lastObjectVersion;
		uint64_t m_lastMeshVersion;
		uint64_t m_lastPoseVersion;

		DynamicSizeGpuBufferHelper<LightTreeNode> m_nodesBuffer;
		DynamicSizeGpuBufferHelper<uint32_t> m_indicesBuffer;
	};
}
