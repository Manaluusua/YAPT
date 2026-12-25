#pragma once

#include <PathTracer/CommonDefines.h>

namespace YAPT
{
	class Renderer;

	//registers the path tracer's renderer variables, shaders and the BPT, BPT_WITH_NEE and BDPT pipeline types.
	//call once per renderer, after initialize and before the first render, from the thread that renders
	PATHTRACER_MODULE_INTERFACE bool loadPathTracerModule(Renderer* renderer);
}
