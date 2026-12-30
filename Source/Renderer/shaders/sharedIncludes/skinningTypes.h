#ifndef SKINNING_TYPES_H
#define SKINNING_TYPES_H

//shared by C++ and HLSL, see SkinningPass.h and the shaders in skinning/

//skinVertices: one group per chunk of this many vertices
#define SKINNING_CHUNK_SIZE 128
//updateSkinnedEntries: one thread per entry
#define SKINNING_ENTRY_GROUP_SIZE 64
//updateSkinnedMeshlets: one group per meshlet, together the threads cover MESHLET_MAX_TRIANGLES
#define SKINNING_MESHLET_GROUP_SIZE 64
#define SKINNING_TRIANGLES_PER_THREAD 2

//SkinningJobGPU::flags
#define SKINNING_JOB_FLAG_EIGHT_INFLUENCES 0x1u
#define SKINNING_JOB_FLAG_NORMALS 0x2u
#define SKINNING_JOB_FLAG_TANGENTS 0x4u
#define SKINNING_JOB_FLAG_FIRST_SKINNING 0x8u

//the parts of MeshEntryGPU and MeshletGPU that the shaders write, in bytes
#define MESH_ENTRY_SIZE_IN_BYTES 96
#define MESH_ENTRY_BOUNDS_MIN_OFFSET 64
#define MESH_ENTRY_SKINNED_FRAME_OFFSET 76
#define MESH_ENTRY_BOUNDS_MAX_OFFSET 80
#define MESHLET_BOUNDS_MIN_OFFSET 0
#define MESHLET_FIRST_INDEX_OFFSET 12
#define MESHLET_BOUNDS_MAX_OFFSET 16
#define MESHLET_TRIANGLE_COUNT_OFFSET 28

#endif
