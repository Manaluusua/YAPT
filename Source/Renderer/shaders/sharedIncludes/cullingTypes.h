#ifndef CULLING_TYPES_H
#define CULLING_TYPES_H

//shared by C++ and HLSL, see CullingStage.h and culling/cullingCommon.hlsl

//every culling dispatch and every consumer dispatching indirectly over a visible list uses this group size
#define CULL_THREADGROUP_SIZE 64
//thread groups per dispatch dimension (D3D12's limit). Indirect args are clamped to it and the shaders loop over
//groups with this stride, so lists may hold more than CULL_MAX_DISPATCH_GROUPS * CULL_THREADGROUP_SIZE items
#define CULL_MAX_DISPATCH_GROUPS 65535

//CullEntryGPU::mask bits, the rest are free for callers
#define CULL_MASK_VISIBLE 0x1u
#define CULL_MASK_CAST_SHADOW 0x2u
#define CULL_MASK_RECEIVE_SHADOW 0x4u

//CullViewGPU::flags
#define CULL_VIEW_FLAG_FRUSTUM 0x1u
//phase 1 tests against the previous frame's depth pyramid (seen through prevWorldToClip), the occluded entries are retested
//in phase 2 against the pyramid of what phase 1 drew
#define CULL_VIEW_FLAG_OCCLUSION 0x2u

//CullEntryGPU: float3 boundsMin, uint payload, float3 boundsMax, uint mask (world space AABB)
#define CULL_ENTRY_SIZE_IN_BYTES 32

//visible list: uint count, 3 uints padding, then one uint payload per visible entry
#define CULL_LIST_HEADER_SIZE_IN_BYTES 16

//GPU entry count (CullingStageDesc::gpuEntryCount): uint written entry count, uint entries needed (can exceed the
//capacity, the extra ones were dropped), 2 uints padding
#define CULL_ENTRY_COUNT_SIZE_IN_BYTES 16

//meshlet expansion (MeshletCullEntriesStage): visible instances are split into chunks of up to
//CULL_MESHLET_CHUNK_SIZE meshlets, one group per chunk. chunk list: uint count, 3 uints padding, uint4 per chunk
//(instance index, first meshlet in the meshlet buffer, meshlet count, 0). record: uint2 per entry (instance, meshlet)
#define CULL_MESHLET_CHUNK_SIZE CULL_THREADGROUP_SIZE
#define CULL_MESHLET_CHUNK_SIZE_IN_BYTES 16
#define CULL_MESHLET_RECORD_SIZE_IN_BYTES 8
#define CULL_MESHLET_FLAG_CONE 0x1u

//depth pyramid (DepthPyramidBuilder): R32 float, farthest depth per texel, mip 0 the largest power of two at most the depth
//size. One dispatch, DEPTH_PYRAMID_TILE_SIZE^2 mip 0 texels per group
#define DEPTH_PYRAMID_MAX_MIPS 16
#define DEPTH_PYRAMID_TILE_SIZE 32

//bounds: ordered uint min xyz, pad, ordered uint max xyz, pad (see cullOrderedUintToFloat)
#define CULL_BOUNDS_SIZE_IN_BYTES 32

#endif
