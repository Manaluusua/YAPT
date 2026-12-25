#pragma once

//Tracy CPU zones (YAPT_ENABLE_PROFILER), nothing without it. One zone macro per scope, SCOPE_DYNAMIC copies its runtime name every time

#ifdef YAPT_PROFILER_ENABLED

#include <tracy/Tracy.hpp>

#define YAPT_PROFILE_FUNCTION() ZoneScoped
#define YAPT_PROFILE_SCOPE(name) ZoneScopedN(name)
#define YAPT_PROFILE_SCOPE_DYNAMIC(name) ZoneTransientN(___yapt_profile_zone, name, true)
#define YAPT_PROFILE_FRAME() FrameMark
#define YAPT_PROFILE_SET_THREAD_NAME(name) tracy::SetThreadName(name)
#define YAPT_PROFILE_IS_CONNECTED() TracyIsConnected

#else

#define YAPT_PROFILE_FUNCTION()
#define YAPT_PROFILE_SCOPE(name)
#define YAPT_PROFILE_SCOPE_DYNAMIC(name)
#define YAPT_PROFILE_FRAME()
#define YAPT_PROFILE_SET_THREAD_NAME(name)
#define YAPT_PROFILE_IS_CONNECTED() false

#endif
