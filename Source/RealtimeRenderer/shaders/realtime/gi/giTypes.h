#ifndef GI_TYPES_H
#define GI_TYPES_H

//shared by C++ and HLSL, see RealtimeGIData, GIReferenceStage and realtime/gi/giResources.hlsl

//Realtime.GI.Mode
#define GI_MODE_OFF 0
#define GI_MODE_REFERENCE 1

//the numbers of getSkyBoxColor
#define GI_ENVIRONMENT_NONE 0
#define GI_ENVIRONMENT_CUBE 1
#define GI_ENVIRONMENT_LONGLAT 2

//texels per side of the averaged environment (octahedral), and of the map it is made from
#define GI_ENVIRONMENT_SIZE 16
#define GI_ENVIRONMENT_FINE_SIZE 256

#define GI_GROUP_SIZE 8

#define GI_REFERENCE_MAX_PATHS 64 //per pixel and frame
#define GI_REFERENCE_MAX_HITS 16 //per path

//from the light trees, a point compares them before it tests one with a ray
#define GI_LIGHT_CANDIDATES 4

//see isSampledEmitter
#define GI_EMITTER_LIMIT_REFERENCE 1.f

#endif
