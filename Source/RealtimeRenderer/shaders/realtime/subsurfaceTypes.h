#ifndef SUBSURFACE_TYPES_H
#define SUBSURFACE_TYPES_H

//shared by C++ and HLSL, see SubsurfaceScatteringStage and realtime/subsurfaceBlur.comp

#define SUBSURFACE_BLUR_GROUP_SIZE 8
#define SUBSURFACE_KERNEL_EXTENT 8.0f //in units of d, over 96% of the profile is inside
#define SUBSURFACE_KERNEL_CDF_SIZE 64
#define SUBSURFACE_MAX_SAMPLES 127

#endif
