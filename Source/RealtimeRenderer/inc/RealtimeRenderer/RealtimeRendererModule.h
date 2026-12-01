#pragma once

#include <RealtimeRenderer/CommonDefines.h>

namespace YAPT
{
	class Renderer;

	//registers the realtime renderer's variables, shaders and the DBG_Normals, DBG_Tangents, DBG_UV and Realtime (WIP) pipeline types.
	//call once per renderer, after initialize and before the first render, from the thread that renders
	REALTIMERENDERER_MODULE_INTERFACE bool loadRealtimeModule(Renderer* renderer);
}
