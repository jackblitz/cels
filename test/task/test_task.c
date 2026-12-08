#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

#if defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS

/* ========================================================================= */
/* 1. CelTask (0..4 Args), Optional cel_cancel, cel_yield, Stack & Switch    */
/* ========================================================================= */

static int           s_aritySum       = 0;
static int           s_stackResult    = 0;
static int           s_switchProgress = 0;
static CelTaskStatus s_status0        = { false, false, false };
static CelTaskStatus s_status4        = { false, false, false };

/* 0-arg task WITHOUT a cel_cancel clause (proves cel_cancel is optional) */
CelTask(TaskArity0NoCancel) {
    cel_run {
        int localVal    = 100;
        int localArr[4] = { 1, 2, 3, 4 };
        cel_yield();
        localVal    += 50;
        localArr[0] += 10;
        cel_yield();
        s_stackResult = localVal + localArr[0]; /* 150 + 11 = 161 */
    }
}

CelTask(TaskArity1, int32_t, a1) {
    cel_run {
        switch (a1) {
            case 2:
                s_switchProgress = 20;
                cel_yield();
                s_switchProgress = 21;
                break;
            default:
                s_switchProgress = 99;
                break;
        }
    }
}

CelTask(TaskArity2, int32_t, a1, int32_t, a2) {
    cel_run {
        s_aritySum += (a1 + a2);
    }
}

CelTask(TaskArity3, int32_t, a1, int32_t, a2, int32_t, a3) {
    cel_run {
        s_aritySum += (a1 + a2 + a3);
    }
}

CelTask(TaskArity4, int32_t, a1, int32_t, a2, int32_t, a3, int32_t, a4) {
    cel_cancel {
        s_aritySum = -999;
    }
    cel_run {
        cel_yield();
        s_aritySum += (a1 + a2 + a3 + a4);
    }
}

CelComposition(ArityAndYieldRoot) {
    s_status0 = cel_task(TaskArity0NoCancel);
    (void)cel_task(TaskArity1, 2);
    (void)cel_task(TaskArity2, 10, 20);
    (void)cel_task(TaskArity3, 1, 2, 3);
    s_status4 = cel_task(TaskArity4, 100, 200, 300, 400);
}

static void TestTaskAritiesYieldStackAndSwitch(void) {
    s_aritySum       = 0;
    s_stackResult    = 0;
    s_switchProgress = 0;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("ArityRoot"), ArityAndYieldRoot, NULL) == CEL_OK);

    /* Step 1: 2-arg (30) & 3-arg (6) finish immediately; 0-arg, 1-arg, 4-arg yield */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_aritySum == 36);
    assert(s_switchProgress == 20);
    assert(s_stackResult == 0);
    assert(s_status0.isRunning && !s_status0.isDone && !s_status0.isCancelled);
    assert(s_status4.isRunning && !s_status4.isDone);

    /* Step 2: 1-arg switch (21) & 4-arg (1000) complete; 0-arg yields second time */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_switchProgress == 21);
    assert(s_aritySum == 1036);
    assert(!s_status4.isRunning && s_status4.isDone && !s_status4.isCancelled);
    assert(s_status0.isRunning && s_stackResult == 0);

    /* Step 3: 0-arg completes with intact fiber stack variables (161) */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_stackResult == 161);
    assert(!s_status0.isRunning && s_status0.isDone);
}

/* ========================================================================= */
/* 2. Deterministic dtMs-Driven cel_wait(ms)                                 */
/* ========================================================================= */

static int           s_waitPhase  = 0;
static CelTaskStatus s_waitStatus = { false, false, false };

CelTask(DeterministicWaitTask) {
    cel_run {
        s_waitPhase = 1;
        cel_wait(40u);
        s_waitPhase = 2;
    }
}

CelComposition(DeterministicWaitRoot) {
    s_waitStatus = cel_task(DeterministicWaitTask);
}

static void TestTaskDeterministicDtWait(void) {
    s_waitPhase = 0;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("WaitRoot"), DeterministicWaitRoot, NULL) == CEL_OK);

    assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
    assert(s_waitPhase == 1 && s_waitStatus.isRunning && !s_waitStatus.isDone);

    /* Advance 20ms + 19ms = 39ms (< 40ms deadline -> still waiting) */
    assert(Cel.Session.step(&s, 20.0f) == CEL_OK);
    assert(s_waitPhase == 1 && s_waitStatus.isRunning);

    assert(Cel.Session.step(&s, 19.0f) == CEL_OK);
    assert(s_waitPhase == 1 && s_waitStatus.isRunning);

    /* Advance +1ms = 40ms -> wakes and finishes */
    assert(Cel.Session.step(&s, 1.0f) == CEL_OK);
    assert(s_waitPhase == 2 && !s_waitStatus.isRunning && s_waitStatus.isDone);
}

/* ========================================================================= */
/* 3. cel_await(Type, &out) Broadcast Wakeup & cel_await(..., timeoutMs)     */
/* ========================================================================= */

CelData(TaskHandshakeBroadcast,
    (int32_t, code, 0)
);

static bool    s_awaitIndefDone      = false;
static int32_t s_awaitIndefCode      = 0;
static bool    s_awaitTimeoutDone    = false;
static bool    s_awaitTimeoutGotMsg  = false;
static int32_t s_awaitTimeoutCode    = 0;

CelTask(AwaitBroadcastTask) {
    cel_run {
        TaskHandshakeBroadcast msg = { 0 };
        const bool ok = cel_await(TaskHandshakeBroadcast, &msg);
        assert(ok);
        s_awaitIndefCode = msg.code;
        s_awaitIndefDone = true;
    }
}

CelTask(AwaitWithTimeoutTask, uint32_t, limitMs) {
    cel_run {
        TaskHandshakeBroadcast msg = { 0 };
        s_awaitTimeoutGotMsg = cel_await(TaskHandshakeBroadcast, &msg, limitMs);
        if (s_awaitTimeoutGotMsg) {
            s_awaitTimeoutCode = msg.code;
        }
        s_awaitTimeoutDone = true;
    }
}

CelComposition(AwaitIndefRoot) {
    (void)cel_task(AwaitBroadcastTask);
}

CelComposition(AwaitTimeoutRoot) {
    (void)cel_task(AwaitWithTimeoutTask, 30u);
}

static void TestTaskAwaitBroadcastAndTimeout(void) {
    /* Part A: 2-arg cel_await(Type, &out) woken by engine cel_broadcast */
    {
        s_awaitIndefDone = false;
        s_awaitIndefCode = 0;

        cel_auto CelEngine engine = {0};
        assert(Cel.Engine.createDefault(&engine) == CEL_OK);
        CelSession *mainSess = Cel.Engine.mainSession(&engine);
        assert(Cel.Session.attachRoot(mainSess, CEL_ID("AwaitIndef"), AwaitIndefRoot, NULL) == CEL_OK);

        assert(Cel.Engine.step(&engine, 10.0f) == CEL_OK);
        assert(!s_awaitIndefDone);

        cel_broadcast((&engine), TaskHandshakeBroadcast, .code = 777);
        assert(Cel.Engine.step(&engine, 10.0f) == CEL_OK);
        assert(s_awaitIndefDone && s_awaitIndefCode == 777);
    }

    /* Part B: 3-arg cel_await(Type, &out, 30u) deterministic timeout expiration */
    {
        s_awaitTimeoutDone   = false;
        s_awaitTimeoutGotMsg = true;

        cel_auto CelSession s = {0};
        assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
        assert(Cel.Session.attachRoot(&s, CEL_ID("AwaitTimeout1"), AwaitTimeoutRoot, NULL) == CEL_OK);

        assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
        assert(!s_awaitTimeoutDone);

        assert(Cel.Session.step(&s, 15.0f) == CEL_OK);
        assert(!s_awaitTimeoutDone);

        /* +15ms reaches 30ms deadline -> wakes with false (timed out) */
        assert(Cel.Session.step(&s, 15.0f) == CEL_OK);
        assert(s_awaitTimeoutDone && !s_awaitTimeoutGotMsg);
    }

    /* Part C: 3-arg cel_await woken BEFORE timeout expires returns true + payload */
    {
        s_awaitTimeoutDone   = false;
        s_awaitTimeoutGotMsg = false;
        s_awaitTimeoutCode   = 0;

        cel_auto CelEngine engine = {0};
        assert(Cel.Engine.createDefault(&engine) == CEL_OK);
        CelSession *mainSess = Cel.Engine.mainSession(&engine);
        assert(Cel.Session.attachRoot(mainSess, CEL_ID("AwaitTimeout2"), AwaitTimeoutRoot, NULL) == CEL_OK);

        assert(Cel.Engine.step(&engine, 0.0f) == CEL_OK);
        assert(Cel.Engine.step(&engine, 10.0f) == CEL_OK);
        assert(!s_awaitTimeoutDone);

        cel_broadcast((&engine), TaskHandshakeBroadcast, .code = 909);
        assert(Cel.Engine.step(&engine, 5.0f) == CEL_OK);
        assert(s_awaitTimeoutDone && s_awaitTimeoutGotMsg && s_awaitTimeoutCode == 909);
    }
}

/* ========================================================================= */
/* 4. cel_task_cancel() Self-Abort & Automatic LIFO Unmount cel_cancel       */
/* ========================================================================= */

CelData(TaskMountGateState,
    (bool, mounted, true)
);

static int                s_selfCancelStep   = 0;
static bool               s_selfCancelHooked = false;
static CelTaskStatus      s_selfCancelStatus = { false, false, false };
static TaskMountGateState *s_taskGate        = NULL;
static int32_t            s_cancelOrder[4];
static uint32_t           s_cancelCount      = 0u;

CelTask(SelfCancellingTask) {
    cel_cancel {
        s_selfCancelHooked = true;
    }
    cel_run {
        s_selfCancelStep = 1;
        cel_yield();
        s_selfCancelStep = 2;
        cel_task_cancel();
        s_selfCancelStep = 999; /* Unreachable */
    }
}

CelComposition(SelfCancelRoot) {
    s_selfCancelStatus = cel_task(SelfCancellingTask);
}

CelTask(ParentScopedTask, int32_t, parentTag) {
    cel_cancel {
        if (s_cancelCount < 4u) {
            s_cancelOrder[s_cancelCount++] = parentTag;
        }
    }
    cel_run {
        for (;;) {
            cel_wait(1000u);
        }
    }
}

CelTask(ChildScopedTask, int32_t, a, int32_t, b) {
    cel_cancel {
        if (s_cancelCount < 4u) {
            s_cancelOrder[s_cancelCount++] = a + b;
        }
    }
    cel_run {
        for (;;) {
            cel_wait(1000u);
        }
    }
}

CelComposable(ChildTaskComposable) {
    (void)cel_task(ChildScopedTask, 20, 30);
}

CelComposable(ParentTaskComposable) {
    (void)cel_task(ParentScopedTask, 10);
    ChildTaskComposable();
}

CelComposition(LifoTaskUnmountRoot) {
    s_taskGate = cel_state(TaskMountGateState);
    const TaskMountGateState *g = (const TaskMountGateState *)Cel.State.watch(s_taskGate);
    if (g != NULL && g->mounted) {
        cel_key(CEL_ID("TaskHierarchyBranch")) {
            ParentTaskComposable();
        }
    }
}

static void TestTaskSelfCancelAndLifoUnmountCancel(void) {
    /* Part A: Self cancellation via cel_task_cancel() */
    {
        s_selfCancelStep   = 0;
        s_selfCancelHooked = false;

        cel_auto CelSession s = {0};
        assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
        assert(Cel.Session.attachRoot(&s, CEL_ID("SelfCancel"), SelfCancelRoot, NULL) == CEL_OK);

        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_selfCancelStep == 1 && !s_selfCancelHooked && s_selfCancelStatus.isRunning);

        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_selfCancelStep == 2 && s_selfCancelHooked);
        assert(!s_selfCancelStatus.isRunning && !s_selfCancelStatus.isDone && s_selfCancelStatus.isCancelled);

        /* Remains cancelled on subsequent steps */
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_selfCancelStep == 2);
    }

    /* Part B: Parent subtree unmount triggers child cel_cancel BEFORE parent cel_cancel (LIFO) */
    {
        s_taskGate    = NULL;
        s_cancelCount = 0u;
        memset(s_cancelOrder, 0, sizeof(s_cancelOrder));

        cel_auto CelSession s = {0};
        assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
        assert(Cel.Session.attachRoot(&s, CEL_ID("LifoTaskRoot"), LifoTaskUnmountRoot, NULL) == CEL_OK);

        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_cancelCount == 0u);

        cel_mutate(s_taskGate) {
            this->mounted = false;
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_cancelCount == 2u);
        /* ChildScopedTask (20 + 30 = 50) cancelled BEFORE ParentScopedTask (10)! */
        assert(s_cancelOrder[0] == 50);
        assert(s_cancelOrder[1] == 10);
    }
}

static const TestCase s_taskTests[] = {
    { "TestTaskAritiesYieldStackAndSwitch",
      "CelTask (0..4 args), optional cel_cancel, cel_yield(), stack variables & C switch",
      TestTaskAritiesYieldStackAndSwitch },
    { "TestTaskDeterministicDtWait",
      "Deterministic dtMs-driven cel_wait(ms) timer wakeup",
      TestTaskDeterministicDtWait },
    { "TestTaskAwaitBroadcastAndTimeout",
      "Unified cel_await(Type, &out) broadcast wakeup and cel_await(..., timeoutMs) expiration",
      TestTaskAwaitBroadcastAndTimeout },
    { "TestTaskSelfCancelAndLifoUnmountCancel",
      "cel_task_cancel() self-abort and automatic LIFO cel_cancel on composable unmount",
      TestTaskSelfCancelAndLifoUnmountCancel }
};

#else /* !CELS_ENABLE_TASKS (Freestanding build) */

static void TestTaskFreestandingUnsupportedDiagnostics(void) {
    CelError.clear();
    const CelTaskStatus st = _CelTaskEnterAndStep(NULL, NULL, NULL, NULL);
    assert(!st.isRunning && !st.isDone && st.isCancelled);
    assert(CelError.code() == CEL_ERR_UNSUPPORTED);

    CelError.clear();
    CelTaskYieldCurrent(10u, true);
    assert(CelError.code() == CEL_ERR_UNSUPPORTED);

    CelError.clear();
    CelTaskAbortCurrent();
    assert(CelError.code() == CEL_ERR_UNSUPPORTED);

    CelError.clear();
    assert(CelTaskAwaitCurrent(1u, NULL, 0u, 10u, true) == false);
    assert(CelError.code() == CEL_ERR_UNSUPPORTED);
}

static const TestCase s_taskTests[] = {
    { "TestTaskFreestandingUnsupportedDiagnostics",
      "Freestanding CELS_ENABLE_TASKS=0 reports CEL_ERR_UNSUPPORTED diagnostics cleanly",
      TestTaskFreestandingUnsupportedDiagnostics }
};

#endif /* CELS_ENABLE_TASKS */

static const TestSuite s_taskSuite = {
    .name        = "task",
    .description = "Stackful cooperative CelTask coroutines, deterministic cel_wait/cel_await & LIFO cel_cancel",
    .tests       = s_taskTests,
    .testCount   = sizeof(s_taskTests) / sizeof(s_taskTests[0])
};

const TestSuite *GetTaskTestSuite(void) {
    return &s_taskSuite;
}
