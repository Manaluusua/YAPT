#pragma once

#include <Math/Math.h>
#include <Gfx/GfxApi.h>
#include <Common/CommonUtilities.h>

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

    inline mat4 fromCommonNDCtoPlatformSpecificNDC(GfxApiHandle h)
    {
        const float ySign = Gfx::getApiConventions(h).clipSpaceYPointsDown ? -1.f : 1.f;
        return mat4(
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, ySign, 0.0f, 0.0f,
            0.0f, 0.0f, 0.5f, 0.0f,
            0.0f, 0.0f, 0.5f, 1.0f);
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
