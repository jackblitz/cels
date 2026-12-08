/** @file task_internal.h
 * @brief Private active-coroutine TLS accessors shared between
 *        src/task/task_runtime.c and src/task/task_await.c.
 */
#ifndef CELS_TASK_INTERNAL_H
#define CELS_TASK_INTERNAL_H

#include "../session/session_internal.h"
#include "../platform/fiber_internal.h"

CelTaskState *_CelTaskGetActiveState(void);
CelSession   *_CelTaskGetActiveSession(void);
void          _CelTaskSuspendToCaller(CelTaskState *state);

#endif /* CELS_TASK_INTERNAL_H */
