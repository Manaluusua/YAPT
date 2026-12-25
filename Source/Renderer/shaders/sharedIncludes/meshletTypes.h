#ifndef MESHLET_TYPES_H
#define MESHLET_TYPES_H

//meshlet build limits, shared by C++ and HLSL
#define MESHLET_MAX_VERTICES 64
#define MESHLET_MAX_TRIANGLES 124
#define MESHLET_CONE_WEIGHT 0.25f

//size of one meshlet entry in the per mesh meshlet buffer (see MeshletDefinition)
#define MESHLET_GPU_ENTRY_SIZE_IN_BYTES 64

#endif
