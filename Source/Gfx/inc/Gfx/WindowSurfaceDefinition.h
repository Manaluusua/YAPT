#ifndef YAPT_WINDOWSURFACEDEFINITION_H
#define YAPT_WINDOWSURFACEDEFINITION_H

#include <cstddef>

namespace YAPT
{
	//native window handle (HWND on Windows)
	typedef void* YaptRenderSurfaceHandle;

	struct WindowSurfaceDefinition
	{
		size_t width;
		size_t height;
		YaptRenderSurfaceHandle windowHandle;
	};
}
#endif
