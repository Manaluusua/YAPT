#ifndef MOTION_TYPES_H
#define MOTION_TYPES_H

//shared by C++ and HLSL, see RealtimeFrameHistory, RealtimeInstanceMotion and realtime/reprojection.hlsl

//RealtimeViewConstants::history.x
#define REALTIME_HISTORY_VALID 0x1u
#define REALTIME_HISTORY_SURFACES_MOVED 0x2u //otherwise nothing wrote the displacement target, and all displacements are 0
#define REALTIME_HISTORY_PIXEL_SURFACES 0x4u //the previous frame's texture of RealtimeSurfaceStage can be used

//per instance, 0: it did not change since the previous frame and has no pose slot
#define MOTION_RECORD_MASK 0x3FFFFFFFu //index of the object's record + 1
#define MOTION_DEFORMS 0x40000000u //shows a pose slot, or showed one in the previous frame
#define MOTION_NO_PREVIOUS 0x80000000u //new object, or another mesh than in the previous frame

//in world units per frame, points that moved further have no previous position. The displacement target has half floats
#define MOTION_MAX_DISPLACEMENT 60000.f

#define MOTION_GROUP_SIZE 8

//findHistory: a texel of the previous frame showed the same surface within this many pixels, measured along the surface's normal
#define MOTION_PLANE_TOLERANCE 1.5f

#endif
