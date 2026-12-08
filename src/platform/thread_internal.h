/** @file thread_internal.h
 * @brief Private platform threading contract shared between src/engine/engine.c
 *        and src/platform/thread_platform.c.
 */
#ifndef CELS_PLATFORM_THREAD_INTERNAL_H
#define CELS_PLATFORM_THREAD_INTERNAL_H

#include "cels/engine.h"

void      _CelEngineBindCurrentThread(CelEngine *engine);
uint32_t  _CelPlatformCurrentThreadToken(void);
CelResult _CelPlatformThreadSpawnForEngine(
    CelEngine   *boundEngine,
    CelThread   *outThread,
    CelThreadFn  fn,
    void        *userData);

#endif /* CELS_PLATFORM_THREAD_INTERNAL_H */
