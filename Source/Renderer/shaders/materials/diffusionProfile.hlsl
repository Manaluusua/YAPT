#ifndef DIFFUSION_PROFILE_HLSL_INCL
#define DIFFUSION_PROFILE_HLSL_INCL

//Christensen-Burley diffusion profile, shared by the path tracer's BSSRDF and the realtime blur: R(r) = (e^(-r/d) + e^(-r/(3d))) / (8 pi d r)
#define SUBSURFACE_MIN_D 1e-6f

float burleyScale(float albedo)
{
	float x = abs(albedo - 0.8f);
	return 1.85f - albedo + 7.f * x * x * x;
}

float burleyD(float radius, float albedo)
{
	return max(radius, SUBSURFACE_MIN_D) / burleyScale(albedo);
}

#endif
