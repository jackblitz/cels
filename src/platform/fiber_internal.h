/** @file fiber_internal.h
 * @brief Private stackful fiber context-switching contract shared solely between
 *        src/task/ and src/platform/fiber_platform.c.
 */
#ifndef CELS_PLATFORM_FIBER_INTERNAL_H
#define CELS_PLATFORM_FIBER_INTERNAL_H

#include "cels/task.h"

bool      _CelFiberInitThread(void);
CelFiber *_CelFiberCreate(
    CelFiberEntryFn fn,
    void           *param,
    size_t          commitSizeBytes,
    size_t          reserveSizeBytes);
void      _CelFiberSwitch(CelFiber *targetFiber);
void      _CelFiberDestroy(CelFiber *fiber);
CelFiber *_CelFiberGetCurrent(void);

#endif /* CELS_PLATFORM_FIBER_INTERNAL_H */
