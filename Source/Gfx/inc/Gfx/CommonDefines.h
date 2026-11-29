#ifndef YAPT_GFX_COMMONDEFINES_H
#define YAPT_GFX_COMMONDEFINES_H

#include <Common/Common.h>

#ifdef GFX_MODULE
#define GFX_MODULE_INTERFACE DLL_EXPORT
#else
#define GFX_MODULE_INTERFACE DLL_IMPORT
#endif

#endif
