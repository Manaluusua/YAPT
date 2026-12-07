#ifndef DEPTH_CONVENTIONS_H
#define DEPTH_CONVENTIONS_H

//shared by C++ and HLSL. Raster depth buffers use reversed-Z: RenderView::getViewProjectionRaster maps the near plane
//to depth 1 and the far plane to 0, so distant depths land where float32 is dense (roughly constant relative precision
//instead of precision falling off with distance squared). Depth tests keep the greater value, clears write DEPTH_FAR.
#define DEPTH_NEAR 1.0f
#define DEPTH_FAR 0.0f

#ifndef __cplusplus
float depthNearer(float a, float b)
{
	return max(a, b);
}

float depthFarther(float a, float b)
{
	return min(a, b);
}

//true if depth a lies strictly behind depth b
bool depthIsFarther(float a, float b)
{
	return a < b;
}
#endif

#endif
