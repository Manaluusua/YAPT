#ifndef MATERIAL_EVALUATION_HLSL_INCL
#define MATERIAL_EVALUATION_HLSL_INCL

//the includer provides the color type, MaterialColor and its helpers, before this file: pathtracer/raytracing/spectralDistribution.hlsl
//or materials/materialColorRGB.hlsl
#include "materialsCommon.hlsl"
#include "materialLayers.hlsl"

typedef SurfaceDefinitionT<MaterialColor> SurfaceDefinition;

#define LAYERIND_COATING_GGX 0
#define LAYERIND_COATING_SHEEN 1
#define LAYERIND_SPEC_CONDUCTOR 2
#define LAYERIND_SPEC_DIELECTRIC 3
#define LAYERIND_DIFFUSE_REFL 4
//subsurface is not a local (wo, wi) lobe: it is only selected through sampleScatteringEvent and never contributes to evaluateSurface
#define LAYERIND_SUBSURFACE 5


#define LAYER_COUNT (LAYERIND_SUBSURFACE + 1)

//Pulls the shading normals away from glancing angles so the sampled direction is less likely to disagree with the geometry normal.
//KEEP THIS OFF: it breaks the white furnace test, transmissive materials lose noticeable energy and the loss grows with roughness.
//#define NUDGE_SHADING_NORMALS

struct PrecalculatedSurfaceData
{
    float3 coatingLayerNormal;
    float3 baseLayerNormal;
	float3 woBase;
    float fromIOR;
	float3 woCoating;
	float toIOR;
    float2 a2;
	bool exiting;
    
    
    float3x3 toCoatingLayerTangentSpace(float3 tangent)
    {
        return constructBasisTransform(coatingLayerNormal, tangent);

    }
	
    float3x3 toBaseLayerTangentSpace(float3 tangent)
    {
        return constructBasisTransform(baseLayerNormal, tangent);

    }
};

typedef uint TransmissionType;

#define TRANSMISSION_TYPE_NONE 0
#define TRANSMISSION_TYPE_ENTERED 1
#define TRANSMISSION_TYPE_EXITED 2
#define TRANSMISSION_TYPE_DISPERSED 4

#define EVALUATE_FLAGS_NONE (1 << 0)
#define EVALUATE_FLAGS_PDF_ONLY (1 << 1)
#define EVALUATE_FLAGS_LIGHT_PATH (1 << 2)
#define EVALUATE_FLAGS_TREAT_AS_DELTA (1 << 3)
#define EVALUATE_FLAGS_DONT_PROJECT_SOLID_ANGLE (1 << 4)
#define EVALUATE_FLAGS_NO_DIFFUSE (1 << 5)

struct SurfaceSamplingContext
{
    SurfaceDefinition surfaceDef;
    PrecalculatedSurfaceData precalculatedSurfaceData;
#if MATERIAL_FEATURE_PDF
    float samplingProbabilities[LAYER_COUNT];
#endif

    float getSamplingProbability(uint layer)
    {
#if MATERIAL_FEATURE_PDF
        return samplingProbabilities[layer];
#else
        return 0.f;
#endif
    }
};

//the layers of a surface and the terms that only depend on wo, shared by every wi
struct SurfaceLayers
{
    ReflectionDielectric coating;
    ReflectionSheen sheen;
    ReflectionConductor conductor;
    SpecularLayer specular;
    DiffuseLayer diffuse;
    float3x3 toCoatingTangentSpace;
    float3x3 toBaseTangentSpace;
    float energyBelowCoating;
    float energyBelowConductor;
    float energyBelowSpecular;
    float specularFromIOR;
    float specularToIOR;
    float specOcclusion;
    float diffOcclusion;
    bool applyThinFilm;
};

struct SurfaceEvaluation
{
    MaterialColor weight;
    float pdf;
    TransmissionType transmissionType;
};

//clears the parameters of the features that are compiled out, so the code depending on them folds away
void applyMaterialFeatures(inout SurfaceDefinition surfaceDef)
{
#if !MATERIAL_FEATURE_CLEAR_COAT
    surfaceDef.clearCoatAmount = 0.f;
#endif
#if !MATERIAL_FEATURE_SHEEN
    surfaceDef.sheenAmount = 0.f;
#endif
#if !MATERIAL_FEATURE_THIN_FILM
    surfaceDef.thinFilmThicknessNM = 0.f;
#endif
#if !MATERIAL_FEATURE_METALNESS
    surfaceDef.metalness = 0.f;
#endif
#if !MATERIAL_FEATURE_TRANSPARENCY
    surfaceDef.transparency = 0.f;
#endif
#if !MATERIAL_FEATURE_DISPERSION
    surfaceDef.flags &= ~MaterialMask_Dispersion;
#endif
#if !MATERIAL_FEATURE_SUBSURFACE
    surfaceDef.subsurfaceAmount = 0.f;
#endif
#if !MATERIAL_FEATURE_ANISOTROPY
    surfaceDef.anisotropy = 0.f;
#endif
}

float compensateForShadingNormal(float absDotWoShading, float absDotWiShading, float absDotWoGeometry, float absDotWiGeometry)
{
    return (absDotWoShading * absDotWiGeometry) / (absDotWoGeometry * absDotWiShading);
}

SpecularLayer makeSpecularLayer(in SurfaceDefinition surfaceDef, in PrecalculatedSurfaceData precalculatedSurfData, out float fromIOR, out float toIOR)
{
    fromIOR = precalculatedSurfData.fromIOR;
    toIOR = precalculatedSurfData.toIOR;
    if (hasDispersion(surfaceDef.flags))
    {
        float dispersedIOR = getRefractiveIndexForWavelength(surfaceDef.cauchysCoeffs, getHeroSpectralLambda());
        if (precalculatedSurfData.exiting)
        {
            fromIOR = dispersedIOR;
        }
        else
        {
            toIOR = dispersedIOR;
        }
    }
    return SpecularLayer::init(precalculatedSurfData.a2, surfaceDef.roughness, toIOR / fromIOR, surfaceDef.specularAmount > 0, surfaceDef.transparency > 0);
}

//The add functions have to be called in this order, they reduce the energy that is left for the layers below
void addCoatingLayer(inout SurfaceLayers layers, in SurfaceSamplingContext surface)
{
    SurfaceDefinition surfaceDef = surface.surfaceDef;
    layers.coating = ReflectionDielectric::init(calculateRoughnessParams(surfaceDef.clearCoatRoughness, 0.f), surfaceDef.clearCoatRoughness, surfaceDef.clearCoatIOR / surface.precalculatedSurfaceData.fromIOR);
    layers.energyBelowCoating *= layers.coating.getEnergyLeftAfterLayer(surface.precalculatedSurfaceData.woCoating, surfaceDef.clearCoatAmount);
}

void addSheenLayer(inout SurfaceLayers layers, in SurfaceSamplingContext surface)
{
    SurfaceDefinition surfaceDef = surface.surfaceDef;
    layers.sheen = ReflectionSheen::init(surfaceDef.sheenColor, surfaceDef.sheenRoughness);
    layers.energyBelowCoating *= layers.sheen.getEnergyLeftAfterLayer(surface.precalculatedSurfaceData.woBase, surfaceDef.sheenAmount);
}

void addConductorLayer(inout SurfaceLayers layers, in SurfaceSamplingContext surface)
{
    SurfaceDefinition surfaceDef = surface.surfaceDef;
    layers.conductor = ReflectionConductor::init(surfaceDef.albedo, surfaceDef.specular, surface.precalculatedSurfaceData.a2, surfaceDef.roughness, surface.precalculatedSurfaceData.fromIOR);
    layers.energyBelowConductor *= layers.conductor.getEnergyLeftAfterLayer(surface.precalculatedSurfaceData.woBase, surfaceDef.metalness);
}

void addSpecularLayer(inout SurfaceLayers layers, in SurfaceSamplingContext surface, in float specAmount)
{
    layers.specular = makeSpecularLayer(surface.surfaceDef, surface.precalculatedSurfaceData, layers.specularFromIOR, layers.specularToIOR);
    if (specAmount > 0)
    {
        layers.energyBelowSpecular *= layers.specular.getEnergyLeftAfterLayer(surface.precalculatedSurfaceData.woBase, specAmount);
    }
}

//everything except the layers themselves
SurfaceLayers initSurfaceLayers(in SurfaceSamplingContext surface)
{
    SurfaceDefinition surfaceDef = surface.surfaceDef;
    float2 a2 = surface.precalculatedSurfaceData.a2;
    float2 a2CC = calculateRoughnessParams(surfaceDef.clearCoatRoughness, 0.f);
    float specAmount = (1.f - surfaceDef.metalness) * surfaceDef.specularAmount;

    SurfaceLayers layers = (SurfaceLayers)0;
    layers.toCoatingTangentSpace = surface.precalculatedSurfaceData.toCoatingLayerTangentSpace(surfaceDef.tangent);
    layers.toBaseTangentSpace = surface.precalculatedSurfaceData.toBaseLayerTangentSpace(surfaceDef.tangent);
    unpackOcclusion(surfaceDef.occlusionSpecDiffPacked, layers.diffOcclusion, layers.specOcclusion);
    layers.applyThinFilm = surfaceDef.thinFilmThicknessNM > 0 && surfaceDef.clearCoatAmount > 0 && (surfaceDef.metalness > 0 || specAmount > 0);
    layers.applyThinFilm = layers.applyThinFilm && (isDeltaGGX(a2CC) == isDeltaGGX(a2));
    layers.energyBelowCoating = 1.f;
    layers.diffuse = DiffuseLayer::init(surfaceDef.albedo, a2);
    return layers;
}

SurfaceLayers makeSurfaceLayers(in SurfaceSamplingContext surface)
{
    SurfaceDefinition surfaceDef = surface.surfaceDef;
    float3 woBase = surface.precalculatedSurfaceData.woBase;
    float dielAmount = 1.f - surfaceDef.metalness;
    float specAmount = dielAmount * surfaceDef.specularAmount;

    SurfaceLayers layers = initSurfaceLayers(surface);
    if (surfaceDef.clearCoatAmount > 0)
    {
        addCoatingLayer(layers, surface);
        layers.coating.prepareEvaluation(surface.precalculatedSurfaceData.woCoating);
    }
    if (surfaceDef.sheenAmount > 0)
    {
        addSheenLayer(layers, surface);
    }
    layers.energyBelowConductor = layers.energyBelowCoating;
    if (surfaceDef.metalness > 0)
    {
        addConductorLayer(layers, surface);
        layers.conductor.prepareEvaluation(woBase);
    }
    layers.energyBelowSpecular = layers.energyBelowConductor;
    if (specAmount > 0 || surfaceDef.transparency * dielAmount > 0)
    {
        addSpecularLayer(layers, surface, specAmount);
        layers.specular.prepareEvaluation(woBase);
    }
    return layers;
}

//layersPrepared (compile time constant): layers = makeSurfaceLayers(surface). Otherwise layers = initSurfaceLayers(surface) and each layer is prepared
//where it is evaluated, which is faster when there is only one wi
SurfaceEvaluation evaluateSurfaceLayers(in SurfaceSamplingContext surface, in SurfaceLayers layers, in bool layersPrepared, in float3 wo, in float3 wi, in uint evaluateFlags)
{
	SurfaceDefinition surfaceDef = surface.surfaceDef;
	PrecalculatedSurfaceData precalculatedSurfData = surface.precalculatedSurfaceData;
	SurfaceEvaluation result;

    float2 a2 = precalculatedSurfData.a2;
    float2 a2CC = calculateRoughnessParams(surfaceDef.clearCoatRoughness, 0.f);

	float3 woCoating = precalculatedSurfData.woCoating;
	float3 woBase = precalculatedSurfData.woBase;

    float specOcclusion = layers.specOcclusion;
    float diffOcclusion = layers.diffOcclusion;

	MaterialColor weightSum = makeMaterialColor(0.f);
	float pdfSum = 0.f;

    float3 wiCoating = mul(layers.toCoatingTangentSpace, wi);
    float3 wiBase = mul(layers.toBaseTangentSpace, wi);

	wiCoating = normalize(wiCoating);
	wiBase = normalize(wiBase);

    result.transmissionType = TRANSMISSION_TYPE_NONE;
    
    bool onlyPDF = (evaluateFlags &  EVALUATE_FLAGS_PDF_ONLY) != 0;
    bool lightPath = (evaluateFlags & EVALUATE_FLAGS_LIGHT_PATH) != 0;
    bool treatAsDelta = (evaluateFlags & EVALUATE_FLAGS_TREAT_AS_DELTA) != 0;
    bool skipDiffuse = (evaluateFlags & EVALUATE_FLAGS_NO_DIFFUSE) != 0;
    bool negateSolidAngleProjection = (evaluateFlags & EVALUATE_FLAGS_DONT_PROJECT_SOLID_ANGLE) != 0;
	
    float dotWoGeometry = dot(wo, surfaceDef.geometryNormal);
    float dotWiGeometry = dot(wi, surfaceDef.geometryNormal);
	
    bool baseReflected = dotWoGeometry * dotWiGeometry > 0;
    bool baseRefracted = dotWoGeometry * dotWiGeometry < 0;
	
    float shadingNormalCompensationMultiplierCoating = lightPath ? compensateForShadingNormal(abs(woCoating.y), abs(wiCoating.y), abs(dotWoGeometry), abs(dotWiGeometry)) : 1.f;
    float shadingNormalCompensationMultiplierBase = lightPath ? compensateForShadingNormal(abs(woBase.y), abs(wiBase.y), abs(dotWoGeometry), abs(dotWiGeometry)) : 1.f;
    
    //append to normal compensation multiplier negation of solid angle 
    if (negateSolidAngleProjection)
    {
        shadingNormalCompensationMultiplierCoating = safeDiv(shadingNormalCompensationMultiplierCoating, abs(wiCoating.y));
        shadingNormalCompensationMultiplierBase = safeDiv(shadingNormalCompensationMultiplierBase, abs(wiBase.y));
    }
    
    float dielAmount = 1.f - surfaceDef.metalness;
    float specAmount = dielAmount * surfaceDef.specularAmount;
    
    float4 coatingAmplitude = 0;
	//coating layer (ggx & sheen)
	{
        if (surfaceDef.clearCoatAmount > 0)
        {
            if (!layersPrepared)
            {
                addCoatingLayer(layers, surface);
            }
            if (isDeltaGGX(a2CC) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(layers.coating, woCoating, wiCoating);
                bool coatingReflected = dot(wo, surfaceDef.geometryNormal) * dot(wi, surfaceDef.geometryNormal) > 0;
                if (pdf > 0 && coatingReflected)
                {
                    if (!onlyPDF)
                    {
                        if (!layersPrepared)
                        {
                            layers.coating.prepareEvaluation(woCoating);
                        }
                        MaterialColor weight = evaluateLayer(layers.coating, woCoating, wiCoating, surfaceDef.clearCoatAmount) * shadingNormalCompensationMultiplierCoating * specOcclusion;

                        if (layers.applyThinFilm)
                        {
                            coatingAmplitude = materialColorToFloat4(weight);
                        }
                        else
                        {
                            weightSum = weightSum + weight;
                        }
                        
                    }
                    if(isDeltaGGX(a2CC) == treatAsDelta)
                    {
                        pdfSum += surface.getSamplingProbability(LAYERIND_COATING_GGX) * pdf;
                    }
                    
                }
            }
        }

        if (surfaceDef.sheenAmount > 0)
        {
            if (!layersPrepared)
            {
                addSheenLayer(layers, surface);
            }
            if (isDeltaSheen(surfaceDef.sheenRoughness) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(layers.sheen, woBase, wiBase);
                if (pdf > 0 && baseReflected)
                {
                    if (!onlyPDF)
                    {
                        weightSum = weightSum + evaluateLayer(layers.sheen, woBase, wiBase, surfaceDef.sheenAmount) * shadingNormalCompensationMultiplierBase * specOcclusion;
                        
                    }
                    pdfSum += surface.getSamplingProbability(LAYERIND_COATING_SHEEN) * pdf;
                }
            }
        }
    }
	
    if (!layersPrepared)
    {
        layers.energyBelowConductor = layers.energyBelowCoating;
    }

	//spec layer dielelectric & conductor
	{
        if (surfaceDef.metalness > 0)
        {
            if (!layersPrepared)
            {
                addConductorLayer(layers, surface);
            }
            if (isDeltaGGX(a2) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(layers.conductor, woBase, wiBase);

                if (pdf > 0 && baseReflected)
                {
                    if (!onlyPDF)
                    {
                        if (!layersPrepared)
                        {
                            layers.conductor.prepareEvaluation(woBase);
                        }
                        MaterialColor weight = evaluateLayer(layers.conductor, woBase, wiBase, surfaceDef.metalness * layers.energyBelowCoating) * shadingNormalCompensationMultiplierBase * specOcclusion;
                        if (layers.applyThinFilm)
                        {
                            float etaRCoating = layers.coating.etaR;
                            float3 wm = normalize(woCoating + wiCoating);
                            float4 w = materialColorToFloat4(weight);
                            float phaseShift = etaRCoating > 1 ? 0.f : 0.5f; //with metal, always assuming that the substrate (metal) is denser than film
                            float4 m = applyThinFilmInference(getMaterialWavelengths(), coatingAmplitude, w, surfaceDef.clearCoatIOR, etaRCoating, phaseShift, dot(woCoating, wm), surfaceDef.thinFilmThicknessNM);
                            weight = materialColorFromFloat4(m);

                        }
                        
                        weightSum = weightSum + weight;
                    }
                    if (isDeltaGGX(a2) == treatAsDelta)
                    {
                        pdfSum += surface.getSamplingProbability(LAYERIND_SPEC_CONDUCTOR) * pdf;
                    }
                    
                }
            }
        }

        if (!layersPrepared)
        {
            layers.energyBelowSpecular = layers.energyBelowConductor;
        }
        if (specAmount > 0 && baseReflected) //spec reflection
        {
            if (!layersPrepared)
            {
                addSpecularLayer(layers, surface, specAmount);
            }
            if (isDeltaGGX(a2) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(layers.specular, woBase, wiBase);
                if (pdf > 0)
                {
                    if (!onlyPDF)
                    {
                        if (!layersPrepared)
                        {
                            layers.specular.prepareEvaluation(woBase);
                        }
                        MaterialColor weight = evaluateLayer(layers.specular, woBase, wiBase, specAmount * layers.energyBelowCoating) * shadingNormalCompensationMultiplierBase * specOcclusion;
                        if (layers.applyThinFilm)
                        {
                            float etaRCoating = surfaceDef.clearCoatIOR / layers.specularFromIOR;
                            float3 wm = normalize(woCoating + wiCoating);
                            float4 w = materialColorToFloat4(weight);
                            float phaseShift = ((etaRCoating > 1) != (layers.specularToIOR > surfaceDef.clearCoatIOR)) ? 0.5f : 0.f;
                            float4 m = applyThinFilmInference(getMaterialWavelengths(), coatingAmplitude, w, surfaceDef.clearCoatIOR, etaRCoating, phaseShift, dot(woCoating, wm), surfaceDef.thinFilmThicknessNM);
                            weight = materialColorFromFloat4(m);

                        }
                        weightSum = weightSum + weight;
                        
                    }
                    
                    if (isDeltaGGX(a2) == treatAsDelta)
                    {
                        pdfSum += surface.getSamplingProbability(LAYERIND_SPEC_DIELECTRIC) * pdf;
                    }
                    
                }
            }
        }
    }
	
	//bottom layer (diffuse and transmittance)
	{
        //the subsurface share of the diffuse layer is handled by the subsurface event, not here
        float diffuseAmount = (1.f - surfaceDef.transparency) * dielAmount * (1.f - surfaceDef.subsurfaceAmount);
        if (diffuseAmount > 0 && !treatAsDelta && !skipDiffuse)
        {
            float pdf = calculateLayerPDF(layers.diffuse, woBase, wiBase);

            if (pdf > 0 && baseReflected)
            {
                if (!onlyPDF)
                {
                    weightSum = weightSum + evaluateLayer(layers.diffuse, woBase, wiBase, diffuseAmount * layers.energyBelowSpecular) * shadingNormalCompensationMultiplierBase * diffOcclusion;
                }
                pdfSum += surface.getSamplingProbability(LAYERIND_DIFFUSE_REFL) * pdf;
            }

        }

        float transparencyAmount = surfaceDef.transparency * dielAmount;
        if (transparencyAmount > 0 && baseRefracted && (isDeltaGGX(a2) == treatAsDelta)) //spec refraction
        {
            if (!layersPrepared)
            {
                addSpecularLayer(layers, surface, 0.f);
            }
            if (hasDispersion(surfaceDef.flags))
            {
                result.transmissionType |= TRANSMISSION_TYPE_DISPERSED;
            }
        
            float pdf = calculateLayerPDF(layers.specular, woBase, wiBase);
            if (pdf > 0 )
            {
                pdfSum += surface.getSamplingProbability(LAYERIND_SPEC_DIELECTRIC) * pdf;

                bool twoSided = isSurfaceTwoSided(surfaceDef.flags);
                bool wasTransmitted = !twoSided;

                float solidAngleCompression = 1.f;

			
                if (wasTransmitted)
                {
				    //if transmitted, handle solid angle compression (btdf asymmetry), but only for camera path
                    if (!lightPath)
                    {
                        solidAngleCompression *= sqr(1.f / layers.specular.etaR);
                    }
				    
                    result.transmissionType |= precalculatedSurfData.exiting ? TRANSMISSION_TYPE_EXITED : TRANSMISSION_TYPE_ENTERED;

                }
                else if (twoSided)
                {
                    result.transmissionType |= TRANSMISSION_TYPE_ENTERED | TRANSMISSION_TYPE_EXITED;

                }

                
                if (!onlyPDF)
                {
                    if (!layersPrepared)
                    {
                        layers.specular.prepareEvaluation(woBase);
                    }
                    weightSum = weightSum + evaluateLayer(layers.specular, woBase, wiBase, transparencyAmount * layers.energyBelowConductor) * solidAngleCompression * shadingNormalCompensationMultiplierBase * specOcclusion;
                }
            }
        }
    }
    
	result.pdf = pdfSum;
	result.weight = weightSum;
	return result;
}

//layers = makeSurfaceLayers(surface). The diffuse lobe is albedo * this * cos(theta) / PI, EVALUATE_FLAGS_NO_DIFFUSE leaves it out of evaluateSurface
float getDiffuseLayerWeight(in SurfaceSamplingContext surface, in SurfaceLayers layers)
{
    SurfaceDefinition surfaceDef = surface.surfaceDef;
    float diffuseAmount = (1.f - surfaceDef.transparency) * (1.f - surfaceDef.metalness) * (1.f - surfaceDef.subsurfaceAmount);
    return diffuseAmount * layers.energyBelowSpecular * layers.diffOcclusion;
}

//layers = makeSurfaceLayers(surface), for evaluating several directions
SurfaceEvaluation evaluateSurface(in SurfaceSamplingContext surface, in SurfaceLayers layers, in float3 wo, in float3 wi, in uint evaluateFlags)
{
    return evaluateSurfaceLayers(surface, layers, true, wo, wi, evaluateFlags);
}

//for a single direction
SurfaceEvaluation evaluateSurface(in SurfaceSamplingContext surface, in float3 wo, in float3 wi, in uint evaluateFlags)
{
    return evaluateSurfaceLayers(surface, initSurfaceLayers(surface), false, wo, wi, evaluateFlags);
}

void getPrecalculatedSurfaceData(in SurfaceDefinition surfaceDef, in float currentIOR, in float previousIOR, in float3 wo, in bool triangleHitFrontFace, out PrecalculatedSurfaceData surfaceDataOut)
{
	float2 a2 = calculateRoughnessParams(surfaceDef.roughness, surfaceDef.anisotropy);
	float fromIOR;
	float toIOR;
	bool exiting = !(triangleHitFrontFace);
	if (exiting)
	{
        fromIOR = currentIOR;
        toIOR = previousIOR;
    }
	else
	{
        fromIOR = currentIOR;
		toIOR = surfaceDef.dielectricIOR;
	}
	surfaceDataOut.a2 = a2;
	surfaceDataOut.fromIOR = fromIOR;
	surfaceDataOut.toIOR = toIOR;
	surfaceDataOut.exiting = exiting;
    
    surfaceDataOut.baseLayerNormal = surfaceDef.baseLayerNormal;
    surfaceDataOut.coatingLayerNormal = surfaceDef.coatingLayerNormal;
    
#ifdef NUDGE_SHADING_NORMALS
    bool twoSided = isSurfaceTwoSided(surfaceDef.flags);
    surfaceDataOut.baseLayerNormal = nudgeNormal(-wo, surfaceDataOut.baseLayerNormal, surfaceDef.roughness, surfaceDef.transparency, twoSided);
    surfaceDataOut.coatingLayerNormal = nudgeNormal(-wo, surfaceDataOut.coatingLayerNormal, surfaceDef.clearCoatRoughness, surfaceDef.transparency, twoSided);
#endif

    float3 woCoating = mul(surfaceDataOut.toCoatingLayerTangentSpace(surfaceDef.tangent), wo);
    float3 woBase = mul(surfaceDataOut.toBaseLayerTangentSpace(surfaceDef.tangent), wo);
    woCoating = normalize(woCoating);
    woBase = normalize(woBase);
    surfaceDataOut.woBase = woBase;
    surfaceDataOut.woCoating = woCoating;


}

//without sampling probabilities
SurfaceSamplingContext makeSurfaceEvaluationContext(in SurfaceDefinition surfaceDef, in float currentIOR, in float previousIOR, in float3 wo, in bool triangleHitFrontFace)
{
    SurfaceSamplingContext surface = (SurfaceSamplingContext)0;
    surface.surfaceDef = surfaceDef;
    applyMaterialFeatures(surface.surfaceDef);
    getPrecalculatedSurfaceData(surface.surfaceDef, currentIOR, previousIOR, wo, triangleHitFrontFace, surface.precalculatedSurfaceData);
    return surface;
}

#endif
