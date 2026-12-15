#pragma once

#include <Math/Math.h>
#include <Gfx/GfxApi.h>
#include <Common/CommonUtilities.h>
#include <depthConventions.h>

namespace YAPT
{
    struct FullScreenPrimitive
    {
        const vec3p* positions;
        const vec2p* uvCoordinates;
        const size_t vertexCount;
        const uint32_t* indices;
        const size_t indexCount;

    };

    //GL style NDC (z in [-1, 1]) to the platform's, standard depth: near 0, far 1
    inline mat4 fromCommonNDCtoPlatformSpecificNDC(GfxApiHandle h)
    {
        const float ySign = Gfx::getApiConventions(h).clipSpaceYPointsDown ? -1.f : 1.f;
        return mat4(
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, ySign, 0.0f, 0.0f,
            0.0f, 0.0f, 0.5f, 0.0f,
            0.0f, 0.0f, 0.5f, 1.0f);
    }

    //GL style NDC to the platform's with reversed-Z depth (DEPTH_NEAR at the near plane, DEPTH_FAR at the far plane),
    //what the raster depth buffers store, see depthConventions.h
    inline mat4 fromCommonNDCtoPlatformReversedZNDC(GfxApiHandle h)
    {
        const float ySign = Gfx::getApiConventions(h).clipSpaceYPointsDown ? -1.f : 1.f;
        return mat4(
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, ySign, 0.0f, 0.0f,
            0.0f, 0.0f, -0.5f, 0.0f,
            0.0f, 0.0f, 0.5f, 1.0f);
    }

    //depth test of the raster passes: keeps the nearer (greater, reversed-Z) depth
    constexpr CompareOp DEPTH_COMPARE_NEARER_OR_EQUAL = CompareOp::GREATER_OR_EQUAL;
    //clears the raster depth buffers to the far plane
    inline ClearValue depthClearValue()
    {
        return ClearValue(DEPTH_FAR, 0);
    }

    inline mat4 fromPlatformNDCToTextureSpace(GfxApiHandle h)
    {
        const float yScale = Gfx::getApiConventions(h).clipSpaceYPointsDown ? 0.5f : -0.5f;
        return mat4(
            0.5f, 0.0f, 0.0f, 0.0f,
            0.0f, yScale, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.5f, 0.5f, 0.0f, 1.0f);
    }

    inline const FullScreenPrimitive& getFullscreenPrimitive(GfxApiHandle h)
    {
        static const vec3p p[] = { vec3p(-1.f, -1.f, 1.f), vec3p(3.f, -1.f, 1.f), vec3p(-1.f, 3.f, 1.f) };

        static const vec2p uvYUp[] = { vec2p(0.f, 2.f), vec2p(2.f, 2.f), vec2p(0.f, 0.f) };
        static const uint32_t indicesYUp[] = { 0, 1, 2 };

        static const vec2p uvYDown[] = { vec2p(0.f, 0.f), vec2p(2.f, 0.f), vec2p(0.f, 2.f) };
        static const uint32_t indicesYDown[] = { 0, 2, 1 };

        static const FullScreenPrimitive yUp{ p, uvYUp, countOf(p), indicesYUp, countOf(indicesYUp) };
        static const FullScreenPrimitive yDown{ p, uvYDown, countOf(p), indicesYDown, countOf(indicesYDown) };

        return Gfx::getApiConventions(h).clipSpaceYPointsDown ? yDown : yUp;
    }

}
