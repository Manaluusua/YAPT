#ifndef MOTION_TYPES_H
#define MOTION_TYPES_H

//shared by C++ and HLSL, see RealtimeFrameHistory and realtime/reprojection.hlsl

//RealtimeViewConstants::history.x
#define REALTIME_HISTORY_VALID 0x1u

#define REALTIME_HISTORY_COPY_GROUP_SIZE 8

//findHistory: a texel of the previous frame showed the same surface within this many pixels, measured along the surface's normal
#define MOTION_PLANE_TOLERANCE 1.5f

#endif
