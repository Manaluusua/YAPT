#ifndef MATERIAL_LAYERS_HLSL_INCL
#define MATERIAL_LAYERS_HLSL_INCL

#include "common/bsdfSample.hlsl"
#include "materialsCommon.hlsl"
#include "common/multiscatter.hlsl"

interface MaterialLayer
{
	void prepareEvaluation(float3 wo); //calculates the terms of evaluate that only depend on wo
	float3 sampleWi(float3 wo, float2 rand);
	MaterialColor evaluate(float3 wo, float3 wi);
	float pdf(float3 wo, float3 wi);
	float getEnergyLeftAfterLayer(float3 wo, float layerWeight);
};

struct ReflectionDielectric//: MaterialLayer
{
	static ReflectionDielectric init(float2 a2, float linearRoughness, float eta)
	{
		ReflectionDielectric l;
		l.dirAlbedoWo = 0.f;
		l.roughness2 = a2;
		l.etaR = eta;
		l.linearRoughness = linearRoughness;
		return l;
	}

	void prepareEvaluation(float3 wo)
	{
		dirAlbedoWo = getSSDirectionalAlbedoNoFresnel(abs(wo.y), linearRoughness);
	}

	float3 sampleWi(float3 wo, float2 rand)
	{
		return sampleGGXReflectionDielectric(roughness2.x, roughness2.y, wo, rand);
	}

	MaterialColor evaluate(float3 wo, float3 wi)
	{
		MaterialColor w;
		

		if (onSameHemisphere(wo, wi))
		{
			float weight = evaluateGGXReflectionDielectric(etaR, roughness2.x, roughness2.y, wo, wi);
            weight *= abs(wi.y);
			
			//multiscatter
            float3 wm = normalize(wo + wi);
            float fms = getFmsDielectric(etaR, linearRoughness, abs(dot(wo, wm)));
			weight += getEnergyCompensation(fms, dirAlbedoWo, wi.y, linearRoughness, weight);

			w = makeMaterialColor(weight);
		}
		else
		{
			w = makeMaterialColor(0);
		}

		return w;
	}

	float pdf(float3 wo, float3 wi)
	{
		if (!onSameHemisphere(wo, wi)) return 0.f;
		return pdfGGXReflectionDielectric(wo, wi, roughness2.x, roughness2.y);
	}

	float getEnergyLeftAfterLayer(float3 wo, float layerWeight)
	{
		return getEnergyRemainingAfterSpecular(etaR, wo.y, linearRoughness, layerWeight);
	}

	float2 roughness2;
	float etaR;
	float linearRoughness;
	float dirAlbedoWo;
};


struct ReflectionSheen// : MaterialLayer
{
	static ReflectionSheen init(MaterialColor sheenTint, float r)
	{
		ReflectionSheen l;
		l.roughness = r;
		l.color = sheenTint;
		return l;
	}

	float3 sampleWi(float3 wo, float2 rand)
	{
		return sampleSheen(roughness, wo, rand);
	}

	MaterialColor evaluate(float3 wo, float3 wi)
	{
		MaterialColor w;

		if (onSameHemisphere(wo, wi))
		{
			w = evaluateSheen(color, roughness, wo, wi);
			w = w * abs(wi.y);

		}
		else
		{
			w = makeMaterialColor(0);
		}

		return w;
	}

	float pdf(float3 wo, float3 wi)
	{
		if (!onSameHemisphere(wo, wi)) return 0.f;
		return pdfSheen(wo, wi, roughness);
	}

	float getEnergyLeftAfterLayer(float3 wo, float layerWeight)
	{
		return getEnergyRemainingAfterSheen(wo.y, roughness, layerWeight);
	}

	float roughness;
	MaterialColor color;
};

struct ReflectionConductor// : MaterialLayer
{
	static ReflectionConductor init(MaterialColor colorIncident, MaterialColor colorGlancing, float2 a2, float linearRoughness, float fromIOR)
	{
		ReflectionConductor l;
		l.roughness2 = a2;
		l.linearRoughness = linearRoughness;
		l.color0 = colorIncident;
		l.color1 = colorGlancing;
		l.fromIOR = fromIOR;
#if !MATERIAL_SCHLICK_METAL_FRESNEL
		l.etaR = makeMaterialColor(0);
		l.etaK = makeMaterialColor(0);
#endif
		l.dirAlbedoWo = 0.f;
		return l;
	}

	void prepareEvaluation(float3 wo)
	{
#if !MATERIAL_SCHLICK_METAL_FRESNEL
		MaterialColor real;
		MaterialColor img;

		for (uint i = 0; i < MATERIAL_COLOR_CHANNEL_COUNT; ++i)
		{
			float2 v = getConductorRefractiveIndexAndExtinctionthroughputSquared(color0[i], color1[i]);
			setMaterialColorChannel(real, i, v.x);
			setMaterialColorChannel(img, i, sqrt(v.y));
		}

		etaR = real / fromIOR;
		etaK = img / fromIOR;
#endif
		dirAlbedoWo = getSSDirectionalAlbedoNoFresnel(abs(wo.y), linearRoughness);
	}

	MaterialColor fresnel(float cosTheta)
	{
#if MATERIAL_SCHLICK_METAL_FRESNEL
		return fresnelSchlick(color0, color1, cosTheta);
#else
		return fresnelDielectricConductor(etaR, etaK, cosTheta);
#endif
	}

	float3 sampleWi(float3 wo, float2 rand)
	{
		return sampleGGXReflectionConductor(roughness2.x, roughness2.y, wo, rand);
	}

	MaterialColor evaluate(float3 wo, float3 wi)
	{
		MaterialColor w;

		if (onSameHemisphere(wo, wi))
		{
			float3 wm = normalize(wo + wi);
			MaterialColor F = fresnel(dot(wo, wm));

			//single scatter
			w = evaluateGGXReflectionConductor(F, roughness2.x, roughness2.y, wo, wi);

			//multiscatter
			//TODO: proper reciprocal term for RECIPROCAL_MULTISCATTER instead of F
			MaterialColor msbrdf = getEnergyCompensation(F, dirAlbedoWo, wi.y, linearRoughness, w);
			w = (w + msbrdf) * abs(wi.y);

		}
		else
		{
			w = makeMaterialColor(0);
		}

		return w;
	}

	float pdf(float3 wo, float3 wi)
	{
		if (!onSameHemisphere(wo, wi)) return 0.f;
		
		return pdfGGXReflectionConductor(wo, wi, roughness2.x, roughness2.y);
	}

	float getEnergyLeftAfterLayer(float3 wo, float layerWeight)
	{
		return (1.f - layerWeight);
	}


	MaterialColor color0;
	MaterialColor color1;
#if !MATERIAL_SCHLICK_METAL_FRESNEL
	MaterialColor etaR;
	MaterialColor etaK;
#endif
	float2 roughness2;
	float linearRoughness;
	float fromIOR;
	float dirAlbedoWo;
};

struct DiffuseLayer// : MaterialLayer
{
	static DiffuseLayer init(MaterialColor color, float2 a2)
	{
		DiffuseLayer l;
		l.roughness2 = a2;
		l.color = color;
		return l;
	}

	float3 sampleWi(float3 wo, float2 rand)
	{
		return sampleDiffuseLambertian(roughness2.x, roughness2.y, wo, rand);
	}

	MaterialColor evaluate(float3 wo, float3 wi)
	{
		MaterialColor w;

		if (onSameHemisphere(wo, wi) && wi.y >= 0)
		{
			w = evaluateDiffuseLambertian(color, roughness2.x, roughness2.y, wo, wi) * abs(wi.y);
		}
		else
		{
			w = makeMaterialColor(0);
		}

		return w;
	}

	float pdf(float3 wo, float3 wi)
	{
		if (!onSameHemisphere(wo, wi)) return 0.f;
		return pdfDiffuseLambertian(wo, wi, roughness2.x, roughness2.y);

	}

	float getEnergyLeftAfterLayer(float3 wo, float layerWeight)
	{
		return 1.f - layerWeight;
	}

	MaterialColor color;
	float2 roughness2;
};

struct TransmittedLayer// : MaterialLayer
{

	static TransmittedLayer init(float2 a2, float linearRoughness, float eta)
	{
		TransmittedLayer l;
		l.dirAlbedoWo = 0.f;
		l.roughness2 = a2;
		l.linearRoughness = linearRoughness;
		l.etaR = eta;

		return l;
	}

	void prepareEvaluation(float3 wo)
	{
		dirAlbedoWo = getDirectionalAlbedoTranslucent(etaR, wo.y, linearRoughness);
	}

	float3 sampleWi(float3 wo, float2 rand)
	{
		return sampleGGXTransmitted(etaR, roughness2.x, roughness2.y, wo, rand);
	}

	MaterialColor evaluate(float3 wo, float3 wi)
	{
		MaterialColor w;

		if (!onSameHemisphere(wo, wi))
		{
			float weight = evaluateGGXTransmitted(etaR, roughness2.x, roughness2.y, wo, wi);

			float msbrdf = getEnergyCompensationTranslucent(etaR, dirAlbedoWo, wi.y, true, linearRoughness, weight);
			weight += msbrdf;
			weight *= abs(wi.y);

			w = makeMaterialColor(weight);
		}
		else
		{
			w = makeMaterialColor(0);
		}

		return w;
	}

	float pdf(float3 wo, float3 wi)
	{
		if (onSameHemisphere(wo, wi)) return 0.f;
		return pdfGGXTransmitted(etaR, wo, wi, roughness2.x, roughness2.y);

	}

	float getEnergyLeftAfterLayer(float3 wo, float layerWeight)
	{
		return 0;
	}

	float2 roughness2;
	float linearRoughness;
	float etaR;
	float dirAlbedoWo;

};

struct SpecularLayer// : MaterialLayer
{

    static SpecularLayer init(float2 a2, float linearRoughness, float eta, bool allowReflection, bool allowRefraction)
    {
        SpecularLayer l;
        l.roughness2 = a2;
        l.linearRoughness = linearRoughness;
        l.etaR = eta;
        l.allowReflection = allowReflection;
        l.allowRefraction = allowRefraction;
        l.dirAlbedoWo = 0.f;
        return l;
    }

    void prepareEvaluation(float3 wo)
    {
        if (MATERIAL_FEATURE_TRANSPARENCY && allowRefraction)
        {
            dirAlbedoWo = getDirectionalAlbedoTranslucent(etaR, wo.y, linearRoughness);
        }
        else
        {
            dirAlbedoWo = getSSDirectionalAlbedoNoFresnel(abs(wo.y), linearRoughness);
        }
    }

    //Need a separate sampling strategy for Kulla multiscatter lobe (its a sphere, unlike the ggx sampler)
    float getMsSamplingProbability(float3 wo)
    {
#ifdef RECIPROCAL_MULTISCATTER
        if (!allowRefraction || isDeltaGGX(roughness2))
        {
            return 0.f;
        }
        return saturate(1.f - getDirectionalAlbedoTranslucent(etaR, wo.y, linearRoughness));
#else
        return 0.f;
#endif
    }

    //probability of the ms lobe sending the sample to the other side, used to pick the hemisphere
    float getMsRefractionSelectionProbability()
    {
        return allowReflection ? getMsTransmissionRatio(etaR, linearRoughness) : 1.f;
    }

    float3 sampleWi(float3 wo, float2 rand, float fresnelSelectionRand)
    {
        float msProb = getMsSamplingProbability(wo);
        if (fresnelSelectionRand < msProb)
        {
			//instead of GGX sample, sample kullas multiscatter lobe
            float sc = fresnelSelectionRand / msProb;
            float3 wi = sampleCosineWeightedHemisphere(rand);
            bool msRefract = sc < getMsRefractionSelectionProbability();
            wi.y = (wo.y < 0) != msRefract ? -wi.y : wi.y;
            return wi;
        }
        fresnelSelectionRand = (fresnelSelectionRand - msProb) / (1.f - msProb);
        return sampleDielectric(etaR, roughness2.x, roughness2.y, wo, rand, fresnelSelectionRand, allowReflection, allowRefraction);
    }

    MaterialColor evaluate(float3 wo, float3 wi)
    {
        MaterialColor w;
		

        if (onSameHemisphere(wo, wi))
        {
            float weight = evaluateGGXReflectionDielectric(etaR, roughness2.x, roughness2.y, wo, wi);
			
			//multiscatter
            float msbrdf;
            if (MATERIAL_FEATURE_TRANSPARENCY && allowRefraction)
            {
                msbrdf = getEnergyCompensationTranslucent(etaR, dirAlbedoWo, wi.y, false, linearRoughness, weight);
            }
            else
            {
                float3 wm = normalize(wo + wi);
                float fms = getFmsDielectric(etaR, linearRoughness, abs(dot(wo, wm)));
                msbrdf = getEnergyCompensation(fms, dirAlbedoWo, wi.y, linearRoughness, weight);
            }
            weight += msbrdf;
            weight *= abs(wi.y);

            w = makeMaterialColor(weight);
        }
        else if (MATERIAL_FEATURE_TRANSPARENCY && allowRefraction)
        {
            float weight = evaluateGGXTransmitted(etaR, roughness2.x, roughness2.y, wo, wi);
            float msbrdf = getEnergyCompensationTranslucent(etaR, dirAlbedoWo, wi.y, true, linearRoughness, weight);
            weight += msbrdf;
            weight *= abs(wi.y);

            w = makeMaterialColor(weight);
        }
        else
        {
            w = makeMaterialColor(0);
        }

        return w;
    }

    float pdf(float3 wo, float3 wi)
    {
        float pdfSS = pdfDielectric(etaR, wo, wi, roughness2.x, roughness2.y, allowReflection, allowRefraction);
        float msProb = getMsSamplingProbability(wo);
        if (msProb == 0.f)
        {
            return pdfSS;
        }
        float refrSelectionProb = getMsRefractionSelectionProbability();
        float pdfMS = pdfCosineWeightedHemisphere(abs(wi.y)) * (onSameHemisphere(wo, wi) ? 1.f - refrSelectionProb : refrSelectionProb);
        return lerp(pdfSS, pdfMS, msProb);
    }

    float getEnergyLeftAfterLayer(float3 wo, float layerWeight)
    {
        return getEnergyRemainingAfterSpecular(etaR, wo.y, linearRoughness, layerWeight);
    }

    float2 roughness2;
    float linearRoughness;
    float etaR;
    bool allowReflection;
    bool allowRefraction;
    float dirAlbedoWo; //translucent if refraction is allowed
};



//utilities
template<typename MATERIALTYPE>
MaterialColor evaluateLayer(in MATERIALTYPE mat, in float3 wo, in float3 wi, in float layerWeight)
{
	MaterialColor weight = mat.evaluate(wo, wi);
	weight = weight * layerWeight;
	return weight;
}

template<typename MATERIALTYPE>
float calculateLayerPDF(in MATERIALTYPE mat, in float3 wo, in float3 wi)
{
#if MATERIAL_FEATURE_PDF
	return mat.pdf(wo, wi);
#else
	return 1.f;
#endif
}



#endif