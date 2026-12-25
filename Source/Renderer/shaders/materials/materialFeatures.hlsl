#ifndef MATERIAL_FEATURES_HLSL_INCL
#define MATERIAL_FEATURES_HLSL_INCL

//parts of the material evaluation that can be compiled out, each 0 or 1. The ones a shader doesn't define get MATERIAL_FEATURES_DEFAULT
#ifndef MATERIAL_FEATURES_DEFAULT
#define MATERIAL_FEATURES_DEFAULT 1
#endif

#ifndef MATERIAL_FEATURE_CLEAR_COAT
#define MATERIAL_FEATURE_CLEAR_COAT MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_SHEEN
#define MATERIAL_FEATURE_SHEEN MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_THIN_FILM //interference of the clear coat and the layer under it
#define MATERIAL_FEATURE_THIN_FILM MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_METALNESS
#define MATERIAL_FEATURE_METALNESS MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_TRANSPARENCY
#define MATERIAL_FEATURE_TRANSPARENCY MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_DISPERSION
#define MATERIAL_FEATURE_DISPERSION MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_SUBSURFACE //0: the subsurface share of the diffuse layer is shaded as diffuse
#define MATERIAL_FEATURE_SUBSURFACE MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_ANISOTROPY
#define MATERIAL_FEATURE_ANISOTROPY MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_DELTA_LOBES //0: the includer keeps the roughnesses above the isDeltaGGX and isDeltaSheen limits
#define MATERIAL_FEATURE_DELTA_LOBES MATERIAL_FEATURES_DEFAULT
#endif

#ifndef MATERIAL_FEATURE_PDF //0: evaluateSurface only calculates weights, SurfaceSamplingContext has no sampling probabilities
#define MATERIAL_FEATURE_PDF MATERIAL_FEATURES_DEFAULT
#endif

//not a feature that is compiled out, so it doesn't follow MATERIAL_FEATURES_DEFAULT
#ifndef MATERIAL_SCHLICK_METAL_FRESNEL //1: metals blend from albedo to the specular tint with schlick, 0: conductor fresnel with a complex IOR
#define MATERIAL_SCHLICK_METAL_FRESNEL 0
#endif

#if MATERIAL_FEATURE_THIN_FILM && !MATERIAL_FEATURE_CLEAR_COAT
#error "MATERIAL_FEATURE_THIN_FILM needs MATERIAL_FEATURE_CLEAR_COAT"
#endif

#endif
