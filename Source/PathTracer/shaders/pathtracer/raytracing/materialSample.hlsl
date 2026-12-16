#ifndef MATERIALSAMPLE_HLSL_INCL
#define MATERIALSAMPLE_HLSL_INCL

#include "materials/materialEvaluation.hlsl"

#define REJECT_SHADING_GEOMETRY_FRAME_MISMATCH

#define MAT_SAMPLING_ADD_LAYER(layer, probability) samplingProbabilities[layer] = (probability); sampleSum += (probability);

bool isConsideredDiffuseGGX(float2 roughness)
{
    return min(roughness.x, roughness.y) > 0.05f;
}

bool isConsideredDiffuseSheen(float roughness)
{
    return roughness > 0.15f;
}


void calculateNormalizedMaterialLayerSamplingProbabilities(in SurfaceDefinition surfaceDef,
	in float3 woBase, in float3 woCoating, in float fromIOR, in float toIOR, in float2 a2, out float samplingProbabilities[LAYER_COUNT])
{
    bool comingFromInside = woBase.y < 0;
    float fromInsideMultiplier = comingFromInside ? 0.f : 1.f;
    float dielAmount = 1.f - surfaceDef.metalness;
    float opaqueDielAmount = dielAmount * (1.f - surfaceDef.transparency);
	
	//explicit TIR handling (enable if Fresnel doesn't take TIR into account)
	/*float3 wi = refract(-woBase, wm, fromIOR/toIOR);
	if(isZero(wi))
	{
		reflProb = 1.f;
		refrProb = 0.f;
	}*/
	
    

    float sampleSum = 0.f;
	MAT_SAMPLING_ADD_LAYER(LAYERIND_COATING_GGX, surfaceDef.clearCoatAmount * fromInsideMultiplier);
	MAT_SAMPLING_ADD_LAYER(LAYERIND_COATING_SHEEN, surfaceDef.sheenAmount * fromInsideMultiplier);
	MAT_SAMPLING_ADD_LAYER(LAYERIND_SPEC_CONDUCTOR, surfaceDef.metalness * fromInsideMultiplier);
	MAT_SAMPLING_ADD_LAYER(LAYERIND_SPEC_DIELECTRIC, dielAmount * (surfaceDef.specularAmount + surfaceDef.transparency));
	MAT_SAMPLING_ADD_LAYER(LAYERIND_DIFFUSE_REFL, opaqueDielAmount * (1.f - surfaceDef.subsurfaceAmount) * fromInsideMultiplier);
	MAT_SAMPLING_ADD_LAYER(LAYERIND_SUBSURFACE, opaqueDielAmount * surfaceDef.subsurfaceAmount * fromInsideMultiplier);

    sampleSum = max(0.000001f, sampleSum);
	
    for (uint i = 0; i < LAYER_COUNT; ++i)
    {
        samplingProbabilities[i] /= sampleSum;
    }

}

void calculateNormalizedMaterialLayerSamplingProbabilities(in SurfaceDefinition surfaceDef, in PrecalculatedSurfaceData preCalcData,  out float samplingProbabilities[LAYER_COUNT])
{
    calculateNormalizedMaterialLayerSamplingProbabilities(surfaceDef, preCalcData.woBase, preCalcData.woCoating, preCalcData.fromIOR, preCalcData.toIOR, preCalcData.a2, samplingProbabilities);
}


uint selectMaterialLayer(in float randMaterialType, in float samplingProbabilities[LAYER_COUNT])
{
	float materialTypeRand = max(0, randMaterialType + 0.00001f);
	
	uint sampleLayer;
	for(sampleLayer = 0; sampleLayer < LAYER_COUNT; ++sampleLayer)
	{
		if(materialTypeRand < samplingProbabilities[sampleLayer] && samplingProbabilities[sampleLayer] > 0)
		{
			break;
		}
		materialTypeRand -= samplingProbabilities[sampleLayer];
	}
	return sampleLayer;
}

//samples a direction from the selected local layer. LAYERIND_SUBSURFACE (or no layer) returns a zero direction
float3 getSampleDirectionOSForLayer(in SurfaceSamplingContext surface, in uint sampleLayer, in float randbsdfSelect, in float2 randSampleBrdf, out bool isDiffuseBounceOut, out bool isDeltaDistributionOut)
{
	SurfaceDefinition surfaceDef = surface.surfaceDef;
	PrecalculatedSurfaceData preCalcData = surface.precalculatedSurfaceData;
	float3 wi = 0;
	float allowTransmitted = surfaceDef.transparency > 0;
	
    float fromIOR = preCalcData.fromIOR;
    float toIOR = preCalcData.toIOR;
    float3 woBase = preCalcData.woBase;
    float3 woCoating = preCalcData.woCoating;
    float2 a2 = preCalcData.a2;
    bool exiting = preCalcData.exiting;
    bool isDiffuseBounce = false;
    bool isDeltaDistribution = false;
	
	if(sampleLayer == LAYERIND_COATING_GGX)
	{
		if(woCoating.y > 0)
		{
			float2 a2CC = calculateRoughnessParams(surfaceDef.clearCoatRoughness, 0.f);
            wi = sampleGGXReflectionDielectric(a2CC.x, a2CC.y, preCalcData.woCoating, randSampleBrdf);
            wi = mul(wi, preCalcData.toCoatingLayerTangentSpace(surfaceDef.tangent));
            isDiffuseBounce = isConsideredDiffuseGGX(a2CC);
            isDeltaDistribution = isDeltaGGX(a2CC);

        }
	}
	else if(sampleLayer == LAYERIND_COATING_SHEEN)
	{
		if(woBase.y > 0)
		{
			wi = sampleSheen(surfaceDef.sheenRoughness, woBase, randSampleBrdf);
            wi = mul(wi, preCalcData.toBaseLayerTangentSpace(surfaceDef.tangent));
            isDiffuseBounce = isConsideredDiffuseSheen(surfaceDef.sheenRoughness);
            isDeltaDistribution = isDeltaSheen(surfaceDef.sheenRoughness);
        }
	} 
	else if(sampleLayer == LAYERIND_SPEC_CONDUCTOR)
	{
		if(woBase.y > 0)
		{
			
			wi = sampleGGXReflectionConductor(a2.x, a2.y, woBase, randSampleBrdf);
            wi = mul(wi, preCalcData.toBaseLayerTangentSpace(surfaceDef.tangent));
            isDiffuseBounce = isConsideredDiffuseGGX(a2);
            isDeltaDistribution = isDeltaGGX(a2);

		}
	}
	else if(sampleLayer == LAYERIND_SPEC_DIELECTRIC)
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

        wi = specLayer.sampleWi(woBase, randSampleBrdf, randbsdfSelect);
        wi = mul(wi, preCalcData.toBaseLayerTangentSpace(surfaceDef.tangent));
        isDiffuseBounce = isConsideredDiffuseGGX(a2);
        isDeltaDistribution = isDeltaGGX(a2);
        
    } 
	else if(sampleLayer == LAYERIND_DIFFUSE_REFL)
	{
		if(woBase.y > 0)
		{
			wi = sampleDiffuseLambertian(a2.x, a2.y, woBase, randSampleBrdf);
            wi = mul(wi, preCalcData.toBaseLayerTangentSpace(surfaceDef.tangent));
            isDiffuseBounce = true;
            isDeltaDistribution = false;
        }
	} 

	//since the normal might not be the real geometry normal, could reflect ray inside object and assume reflection. Figure out better way to handle this later on.
	if(!allowTransmitted && (dot(surfaceDef.geometryNormal, wi) < 0))
	{
		wi = 0.f;
	}



#ifdef REJECT_SHADING_GEOMETRY_FRAME_MISMATCH
	if (allowTransmitted && sampleLayer == LAYERIND_SPEC_DIELECTRIC && !isZero(wi))
	{
		float3 woOS = mul(preCalcData.woBase, preCalcData.toBaseLayerTangentSpace(surfaceDef.tangent));
		bool transmittedGeometry = dot(woOS, surfaceDef.geometryNormal) * dot(wi, surfaceDef.geometryNormal) < 0;
		bool transmittedShading = preCalcData.woBase.y * dot(wi, preCalcData.baseLayerNormal) < 0;

		if (transmittedGeometry != transmittedShading)
		{
			wi = 0.f;
		}
	}
#endif

    isDiffuseBounceOut = isDiffuseBounce;
    isDeltaDistributionOut = isDeltaDistribution;
    
	return wi;
}

SurfaceSamplingContext makeSurfaceSamplingContext(in SurfaceDefinition surfaceDef, in float currentIOR, in float previousIOR, in float3 woObjSpace, in bool triangleHitFrontFace)
{
    SurfaceSamplingContext surface;
    surface.surfaceDef = surfaceDef;
    getPrecalculatedSurfaceData(surfaceDef, currentIOR, previousIOR, woObjSpace, triangleHitFrontFace, surface.precalculatedSurfaceData);
    calculateNormalizedMaterialLayerSamplingProbabilities(surfaceDef, surface.precalculatedSurfaceData, surface.samplingProbabilities);
    return surface;
}


#endif