#ifndef CULLING_TYPES_H
#define CULLING_TYPES_H

//shared by C++ and HLSL, see CullingStage.h and culling/cullingCommon.hlsl

//every culling dispatch and every consumer dispatching indirectly over a visible list uses this group size
#define CULL_THREADGROUP_SIZE 64

//CullEntryGPU::mask bits, the rest are free for callers
#define CULL_MASK_VISIBLE 0x1u
#define CULL_MASK_CAST_SHADOW 0x2u
#define CULL_MASK_RECEIVE_SHADOW 0x4u

//CullViewGPU::flags
#define CULL_VIEW_FLAG_FRUSTUM 0x1u

//CullEntryGPU: float3 boundsMin, uint payload, float3 boundsMax, uint mask (world space AABB)
#define CULL_ENTRY_SIZE_IN_BYTES 32

//visible list: uint count, 3 uints padding, then one uint payload per visible entry
#define CULL_LIST_HEADER_SIZE_IN_BYTES 16

//bounds: ordered uint min xyz, pad, ordered uint max xyz, pad (see cullOrderedUintToFloat)
#define CULL_BOUNDS_SIZE_IN_BYTES 32

#endif
