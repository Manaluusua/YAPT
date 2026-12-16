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

SurfaceEvaluation evaluateSurface(in SurfaceSamplingContext surface, in float3 wo, in float3 wi, in uint evaluateFlags)
{
	SurfaceDefinition surfaceDef = surface.surfaceDef;
	PrecalculatedSurfaceData precalculatedSurfData = surface.precalculatedSurfaceData;
	SurfaceEvaluation result;

    float2 a2 = precalculatedSurfData.a2;
    float2 a2CC = calculateRoughnessParams(surfaceDef.clearCoatRoughness, 0.f);

	float3 woCoating = precalculatedSurfData.woCoating;
	float3 woBase = precalculatedSurfData.woBase;

	bool exiting = precalculatedSurfData.exiting;
	float fromIOR = precalculatedSurfData.fromIOR;
	float toIOR = precalculatedSurfData.toIOR;
    
    float specOcclusion;
    float diffOcclusion;
    unpackOcclusion(surfaceDef.occlusionSpecDiffPacked, diffOcclusion, specOcclusion);

	MaterialColor weightSum = makeMaterialColor(0.f);
	float pdfSum = 0.f;

    float3 wiCoating = mul(precalculatedSurfData.toCoatingLayerTangentSpace(surfaceDef.tangent), wi);
    float3 wiBase = mul(precalculatedSurfData.toBaseLayerTangentSpace(surfaceDef.tangent), wi);

	wiCoating = normalize(wiCoating);
	wiBase = normalize(wiBase);

    result.transmissionType = TRANSMISSION_TYPE_NONE;
    
    bool onlyPDF = (evaluateFlags &  EVALUATE_FLAGS_PDF_ONLY) != 0;
    bool lightPath = (evaluateFlags & EVALUATE_FLAGS_LIGHT_PATH) != 0;
    bool treatAsDelta = (evaluateFlags & EVALUATE_FLAGS_TREAT_AS_DELTA) != 0;
    bool negateSolidAngleProjection = (evaluateFlags & EVALUATE_FLAGS_DONT_PROJECT_SOLID_ANGLE) != 0;
	
    float dotWoGeometry = dot(wo, surfaceDef.geometryNormal);
    float dotWiGeometry = dot(wi, surfaceDef.geometryNormal);
	
    bool baseReflected = dotWoGeometry * dotWiGeometry > 0;
    bool baseRefracted = dotWoGeometry * dotWiGeometry < 0;
	float energyLeft = 1.f;
    float energyLeftFromLayer = 1.f;
	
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
    
    bool applyInference = surfaceDef.thinFilmThicknessNM > 0 && surfaceDef.clearCoatAmount > 0 && (surfaceDef.metalness > 0 || specAmount > 0);
    applyInference = applyInference && (isDeltaGGX(a2CC) == isDeltaGGX(a2));
    float4 coatingAmplitude = 0;
	//coating layer (ggx & sheen)
	{
        if (surfaceDef.clearCoatAmount > 0)
        {
           
            float etaR = surfaceDef.clearCoatIOR / fromIOR;
            ReflectionDielectric coating = ReflectionDielectric::init(a2CC, surfaceDef.clearCoatRoughness, etaR);

            if (isDeltaGGX(a2CC) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(coating, woCoating, wiCoating);
                bool coatingReflected = dot(wo, surfaceDef.geometryNormal) * dot(wi, surfaceDef.geometryNormal) > 0;
                if (pdf > 0 && coatingReflected)
                {
                    if (!onlyPDF)
                    {
                        MaterialColor weight = evaluateLayer(coating, woCoating, wiCoating, surfaceDef.clearCoatAmount * energyLeft) * shadingNormalCompensationMultiplierCoating * specOcclusion;

                        if (applyInference)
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
            
            energyLeftFromLayer *= coating.getEnergyLeftAfterLayer(woCoating, wiCoating, surfaceDef.clearCoatAmount);
            
        }

        if (surfaceDef.sheenAmount > 0)
        {
            ReflectionSheen sheen = ReflectionSheen::init(surfaceDef.sheenColor, surfaceDef.sheenRoughness);
            if (isDeltaSheen(surfaceDef.sheenRoughness) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(sheen, woBase, wiBase);
                if (pdf > 0 && baseReflected)
                {
                    if (!onlyPDF)
                    {
                        weightSum = weightSum + evaluateLayer(sheen, woBase, wiBase, surfaceDef.sheenAmount * energyLeft) * shadingNormalCompensationMultiplierBase * specOcclusion;
                        
                    }
                    pdfSum += surface.getSamplingProbability(LAYERIND_COATING_SHEEN) * pdf;
                }
            }
            
            energyLeftFromLayer *= sheen.getEnergyLeftAfterLayer(woBase, wiBase, surfaceDef.sheenAmount);
        }
    }
	
	//reduce energy from coating
    energyLeft *= energyLeftFromLayer;
    energyLeftFromLayer = 1.f;
	
	//spec layer dielelectric & conductor
	{
        if (surfaceDef.metalness > 0)
        {
            ReflectionConductor conductor = ReflectionConductor::init(surfaceDef.albedo, surfaceDef.specular, a2, surfaceDef.roughness, fromIOR);
            
            if (isDeltaGGX(a2) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(conductor, woBase, wiBase);

                if (pdf > 0 && baseReflected)
                {
                    if (!onlyPDF)
                    {
                        MaterialColor weight = evaluateLayer(conductor, woBase, wiBase, surfaceDef.metalness * energyLeft) * shadingNormalCompensationMultiplierBase * specOcclusion;
                        if (applyInference)
                        {
                            float etaRCoating = surfaceDef.clearCoatIOR / fromIOR;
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
            energyLeftFromLayer *= conductor.getEnergyLeftAfterLayer(woBase, wiBase, surfaceDef.metalness);
        }

        
        if (specAmount > 0 && baseReflected) //spec reflection
        {
            if (hasDispersion(surfaceDef.flags))
            {
                if (exiting)
                {
                    fromIOR = getRefractiveIndexForWavelength(surfaceDef.cauchysCoeffs, getHeroSpectralLambda());
                }
                else
                {
                    toIOR = getRefractiveIndexForWavelength(surfaceDef.cauchysCoeffs, getHeroSpectralLambda());
                }
            }
        
            float etaR = toIOR / fromIOR;
            SpecularLayer specLayer = SpecularLayer::init(a2, surfaceDef.roughness, etaR, surfaceDef.specularAmount > 0, surfaceDef.transparency > 0);
            
            
            if (isDeltaGGX(a2) == treatAsDelta)
            {
                float pdf = calculateLayerPDF(specLayer, woBase, wiBase);
                if (pdf > 0)
                {
                    if (!onlyPDF)
                    {
                        MaterialColor weight = evaluateLayer(specLayer, woBase, wiBase, specAmount * energyLeft) * shadingNormalCompensationMultiplierBase * specOcclusion;
                        if (applyInference)
                        {
                            float etaRCoating = surfaceDef.clearCoatIOR / fromIOR;
                            float3 wm = normalize(woCoating + wiCoating);
                            float4 w = materialColorToFloat4(weight);
                            float phaseShift = ((etaRCoating > 1) != (toIOR > surfaceDef.clearCoatIOR)) ? 0.5f : 0.f;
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
            energyLeftFromLayer *= specLayer.getEnergyLeftAfterLayer(woBase, wiBase, specAmount);
        }
    }
	
    energyLeft *= energyLeftFromLayer;
    energyLeftFromLayer = 1.f;

	//bottom layer (diffuse and transmittance)
	{
        //the subsurface share of the diffuse layer is handled by the subsurface event, not here
        float diffuseAmount = (1.f - surfaceDef.transparency) * dielAmount * (1.f - surfaceDef.subsurfaceAmount);
        if (diffuseAmount > 0 && !treatAsDelta)
        {
            DiffuseLayer diff = DiffuseLayer::init(surfaceDef.albedo, a2);
            float pdf = calculateLayerPDF(diff, woBase, wiBase);

            if (pdf > 0 && baseReflected)
            {
                if (!onlyPDF)
                {
                    
                    weightSum = weightSum + evaluateLayer(diff, woBase, wiBase, diffuseAmount * energyLeft) * shadingNormalCompensationMultiplierBase * diffOcclusion;
                    energyLeftFromLayer *= diff.getEnergyLeftAfterLayer(woBase, wiBase, diffuseAmount);
                }
                pdfSum += surface.getSamplingProbability(LAYERIND_DIFFUSE_REFL) * pdf;
            }

        }

        float transparencyAmount = surfaceDef.transparency * dielAmount;
        if (transparencyAmount > 0 && baseRefracted && (isDeltaGGX(a2) == treatAsDelta)) //spec refraction
        {
            if (hasDispersion(surfaceDef.flags))
            {
                if (exiting)
                {
                    fromIOR = getRefractiveIndexForWavelength(surfaceDef.cauchysCoeffs, getHeroSpectralLambda());
                }
                else
                {
                    toIOR = getRefractiveIndexForWavelength(surfaceDef.cauchysCoeffs, getHeroSpectralLambda());
                }
                result.transmissionType |= TRANSMISSION_TYPE_DISPERSED;
            }
        
            float etaR = toIOR / fromIOR;
            SpecularLayer specLayer = SpecularLayer::init(a2, surfaceDef.roughness, etaR, surfaceDef.specularAmount > 0, surfaceDef.transparency > 0);
            float pdf = calculateLayerPDF(specLayer, woBase, wiBase);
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
                        solidAngleCompression *= sqr(1.f / etaR);
                    }
				    
                    result.transmissionType |= exiting ? TRANSMISSION_TYPE_EXITED : TRANSMISSION_TYPE_ENTERED;

                }
                else if (twoSided)
                {
                    result.transmissionType |= TRANSMISSION_TYPE_ENTERED | TRANSMISSION_TYPE_EXITED;

                }

                
                if (!onlyPDF)
                {
                    weightSum = weightSum + evaluateLayer(specLayer, woBase, wiBase, transparencyAmount * energyLeft) * solidAngleCompression * shadingNormalCompensationMultiplierBase * specOcclusion;
                }
            }
        }
    }
    
	result.pdf = pdfSum;
	result.weight = weightSum;
	return result;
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
