#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* ========================================================================= */
/* Shared Component & Transaction Capture Helpers                            */
/* ========================================================================= */

CelData(Position,
    (float, x, 0.0f),
    (float, y, 0.0f),
    (float, z, 0.0f)
);

CelData(Health,
    (int32_t, hp,    100),
    (int32_t, maxHp, 100)
);

typedef struct CapturedOp {
    CelOpCode opCode;
    uint64_t  targetId;
    uint64_t  typeKey;
    size_t    size;
    uint8_t   payload[64];
} CapturedOp;

#define MAX_CAPTURED_OPS 32u
static CapturedOp s_capturedOps[MAX_CAPTURED_OPS];
static uint32_t   s_capturedCount = 0u;

static void TestCommitHandler(
    CelOpCode   opCode,
    uint64_t    targetId,
    uint64_t    typeKey,
    const void *data,
    size_t      size,
    void       *userData)
{
    int32_t *callCounter = (int32_t *)userData;
    if (callCounter != NULL) {
        *callCounter += 1;
    }
    if (s_capturedCount < MAX_CAPTURED_OPS) {
        CapturedOp *cap = &s_capturedOps[s_capturedCount++];
        memset(cap, 0, sizeof(*cap));
        cap->opCode   = opCode;
        cap->targetId = targetId;
        cap->typeKey  = typeKey;
        cap->size     = size;
        if (size > 0u && data != NULL) {
            const size_t copyLen = (size < sizeof(cap->payload)) ? size : sizeof(cap->payload);
            memcpy(cap->payload, data, copyLen);
        }
    }
}

/* ========================================================================= */
/* 1. Declarative cel_has Component Diffing (SET / REMOVE / DELETE)          */
/* ========================================================================= */

CelData(EntityDeclState,
    (float, posX,       1.0f),
    (bool,  hasHealth,  true),
    (bool,  spawnActor, true)
);

static EntityDeclState *s_declState = NULL;

CelComposable(DeclarativeActor, const EntityDeclState *, st) {
    const EntityDeclState *w = (const EntityDeclState *)Cel.State.watch(st);
    assert(w != NULL);
    cel_has(Position, .x = w->posX, .y = 2.0f, .z = 3.0f);
    if (w->hasHealth) {
        cel_has(Health); /* 0-arg form uses CelData defaults (100 / 100) */
    }
}

CelComposition(DeclarativeHasRoot) {
    s_declState = cel_state(EntityDeclState);
    const EntityDeclState *w = (const EntityDeclState *)Cel.State.watch(s_declState);
    if (w != NULL && w->spawnActor) {
        cel_key(CEL_ID("ActorKey")) {
            DeclarativeActor(s_declState);
        }
    }
}

static void TestDeclarativeCelHasDiffing(void) {
    s_declState = NULL;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("DeclHasRoot"), DeclarativeHasRoot, NULL) == CEL_OK);

    /* Pass 1: Initial mount -> stages SET Position and SET Health */
    s_capturedCount = 0u;
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 2u);
    assert(s_capturedCount == 2u);
    assert(s_capturedOps[0].opCode == CEL_OP_SET && s_capturedOps[0].typeKey == CEL_TYPE_ID(Position));
    assert(s_capturedOps[1].opCode == CEL_OP_SET && s_capturedOps[1].typeKey == CEL_TYPE_ID(Health));
    const uint64_t actorGroupId = s_capturedOps[0].targetId;
    assert(actorGroupId != 0u && s_capturedOps[1].targetId == actorGroupId);
    {
        Position pos;
        Health   hp;
        memcpy(&pos, s_capturedOps[0].payload, sizeof(pos));
        memcpy(&hp, s_capturedOps[1].payload, sizeof(hp));
        assert(pos.x == 1.0f && pos.y == 2.0f && pos.z == 3.0f);
        assert(hp.hp == 100 && hp.maxHp == 100);
    }

    /* Pass 2: Full re-evaluation with identical component values stages ZERO ops */
    s_capturedCount = 0u;
    Cel.Session.invalidateAll(&s);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 0u);

    /* Pass 3: Change posX -> stages ONLY 1 SET Position op */
    s_capturedCount = 0u;
    cel_mutate(s_declState) {
        this->posX = 9.5f;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 1u);
    assert(s_capturedOps[0].opCode == CEL_TX_SET && s_capturedOps[0].typeKey == CEL_TYPE_ID(Position));

    /* Pass 4: Toggle hasHealth = false -> omitting cel_has(Health) stages REMOVE Health */
    s_capturedCount = 0u;
    cel_mutate(s_declState) {
        this->hasHealth = false;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 1u);
    assert(s_capturedOps[0].opCode == CEL_TX_REMOVE);
    assert(s_capturedOps[0].targetId == actorGroupId);
    assert(s_capturedOps[0].typeKey == CEL_TYPE_ID(Health));

    /* Pass 5: Unmount DeclarativeActor -> purging group components stages DELETE */
    s_capturedCount = 0u;
    cel_mutate(s_declState) {
        this->spawnActor = false;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 1u);
    assert(s_capturedOps[0].opCode == CEL_TX_DELETE);
    assert(s_capturedOps[0].targetId == actorGroupId);
}

/* ========================================================================= */
/* 2. Imperative cel_stage_* Directives & Double-Buffered Batch Swapping     */
/* ========================================================================= */

static void TestImperativeStagingAndCommit(void) {
    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);

    s_capturedCount = 0u;
    const bool ok1 = cel_stage_set(1001u, Position, .x = 1.0f, .y = 2.0f, .z = 3.0f);
    const bool ok2 = cel_stage_set(1001u, Health); /* 0-arg default form */
    const bool ok3 = cel_stage_remove(1001u, Position);
    const bool ok4 = cel_stage_delete(1001u);
    const bool ok5 = cel_stage_custom((uint32_t)CEL_OP_CUSTOM + 10u, 2002u, Health, .hp = 50, .maxHp = 75);
    assert(ok1 && ok2 && ok3 && ok4 && ok5);

    int32_t handlerCount = 0;
    const uint32_t committed = Cel.Session.commitTransactions(&s, TestCommitHandler, &handlerCount);
    assert(committed == 5u && handlerCount == 5 && s_capturedCount == 5u);

    assert(s_capturedOps[0].opCode == CEL_OP_SET && s_capturedOps[0].targetId == 1001u);
    assert(s_capturedOps[0].typeKey == CEL_TYPE_ID(Position));
    assert(s_capturedOps[1].opCode == CEL_OP_SET && s_capturedOps[1].typeKey == CEL_TYPE_ID(Health));
    assert(s_capturedOps[2].opCode == CEL_OP_REMOVE && s_capturedOps[2].typeKey == CEL_TYPE_ID(Position));
    assert(s_capturedOps[3].opCode == CEL_OP_DELETE && s_capturedOps[3].targetId == 1001u);
    assert((uint32_t)s_capturedOps[4].opCode == (uint32_t)CEL_OP_CUSTOM + 10u);
    assert(s_capturedOps[4].targetId == 2002u);

    /* Second commit on drained active batch commits 0 ops */
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 0u);
}

static void TestDoubleBufferedTransactionBatches(void) {
    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);

    assert(cel_stage_set(42u, Position, .x = 10.0f, .y = 20.0f, .z = 30.0f));
    assert(cel_stage_delete(99u));

    /* Swap batches so consumer can read readyBatch while producer stages next frame */
    Cel.Session.swapTransactionBatches(&s);

    const CelTransactionBatch *ready = Cel.Session.readyBatch(&s);
    assert(ready != NULL && ready == Cel.Session.readTransactions(&s));
    assert(ready->opCount == 2u);
    assert(ready->ops[0].opCode == (uint32_t)CEL_OP_SET && ready->ops[0].targetId == 42u);
    assert(ready->ops[1].opCode == (uint32_t)CEL_OP_DELETE && ready->ops[1].targetId == 99u);

    /* Stage into new active batch without disturbing readyBatch */
    assert(cel_stage_set(555u, Health, .hp = 10, .maxHp = 10));
    assert(ready->opCount == 2u);

    Cel.Session.clearReadyBatch(&s);
    assert(Cel.Session.readyBatch(&s)->opCount == 0u);

    /* Active batch still holds op 555 */
    s_capturedCount = 0u;
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 1u);
    assert(s_capturedOps[0].targetId == 555u);
}

/* ========================================================================= */
/* 3. Session UserData, PostStepHook, cel_remember & CelLifecycle Staging    */
/* ========================================================================= */

CelData(GateState,
    (bool, open, true)
);

static GateState *s_gateState         = NULL;
static bool       s_postStepFired     = false;
static void      *s_postStepUserData  = NULL;
static int        s_rememberCleanups  = 0;
static uint64_t   s_lastCleanedEntity = 0u;

static void PostStepCallback(CelSession *session, void *userData) {
    (void)session;
    s_postStepFired    = true;
    s_postStepUserData = userData;
}

static void OnEntitySlotCleanup(void *slotPtr, CelSession *session) {
    (void)session;
    s_rememberCleanups += 1;
    s_lastCleanedEntity = *(const uint64_t *)slotPtr;
}

CelLifecycle(EntityTxLifecycle, uint64_t, entityId) {
    onAttach {
        (void)cel_stage_set(entityId, Position, .x = 100.0f, .y = 200.0f, .z = 300.0f);
        (void)cel_stage_set(entityId, Health, .hp = 50, .maxHp = 100);
    }
    onDetach {
        (void)cel_stage_delete(entityId);
    }
}

CelComposable(ManagedEntityChild, uint64_t, entityId) {
    uint64_t *pinned = cel_remember(uint64_t, entityId, OnEntitySlotCleanup);
    int32_t  *plain  = cel_remember(int32_t, 123);
    assert(*pinned == entityId && *plain == 123);
    cel_lifecycle(EntityTxLifecycle, entityId);
}

CelComposition(LifecycleTxRoot) {
    int32_t *hostCtx = cel_user_data(int32_t);
    assert(hostCtx != NULL && *hostCtx == 777);

    s_gateState = cel_state(GateState);
    const GateState *g = (const GateState *)Cel.State.watch(s_gateState);
    if (g != NULL && g->open) {
        cel_key(CEL_ID("ManagedEntityBranch")) {
            ManagedEntityChild(4242u);
        }
    }
}

static void TestUserDataPostStepAndLifecycleStaging(void) {
    s_gateState         = NULL;
    s_postStepFired     = false;
    s_postStepUserData  = NULL;
    s_rememberCleanups  = 0;
    s_lastCleanedEntity = 0u;
    s_capturedCount     = 0u;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);

    int32_t myContext = 777;
    Cel.Session.setUserData(&s, &myContext);
    assert(Cel.Session.userData(&s) == &myContext);
    Cel.Session.setPostStepHook(&s, PostStepCallback, &myContext);

    assert(Cel.Session.attachRoot(&s, CEL_ID("LifecycleTxRoot"), LifecycleTxRoot, NULL) == CEL_OK);

    /* Frame 1: Mount stages 2 SET ops and invokes postStepHook */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_postStepFired && s_postStepUserData == &myContext);
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 2u);
    assert(s_capturedOps[0].opCode == CEL_OP_SET && s_capturedOps[0].targetId == 4242u);

    /* Frame 2: Close gate -> fires cel_remember destructor and stages DELETE 4242 */
    s_capturedCount = 0u;
    cel_mutate(s_gateState) {
        this->open = false;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_rememberCleanups == 1 && s_lastCleanedEntity == 4242u);
    assert(Cel.Session.commitTransactions(&s, TestCommitHandler, NULL) == 1u);
    assert(s_capturedOps[0].opCode == CEL_OP_DELETE && s_capturedOps[0].targetId == 4242u);
}

static const TestCase s_transactionTests[] = {
    { "TestDeclarativeCelHasDiffing",
      "Declarative cel_has SET / REMOVE / DELETE component diffing across mount, toggle, and unmount",
      TestDeclarativeCelHasDiffing },
    { "TestImperativeStagingAndCommit",
      "cel_stage_set/remove/delete/custom and Cel.Session.commitTransactions",
      TestImperativeStagingAndCommit },
    { "TestDoubleBufferedTransactionBatches",
      "Double-buffered swapTransactionBatches, readyBatch, and clearReadyBatch",
      TestDoubleBufferedTransactionBatches },
    { "TestUserDataPostStepAndLifecycleStaging",
      "Session userData, postStepHook, cel_remember destructor, and CelLifecycle transaction staging",
      TestUserDataPostStepAndLifecycleStaging }
};

static const TestSuite s_transactionSuite = {
    .name        = "transaction",
    .description = "Declarative cel_has component reconciliation and double-buffered CelTransactionBatch",
    .tests       = s_transactionTests,
    .testCount   = sizeof(s_transactionTests) / sizeof(s_transactionTests[0])
};

const TestSuite *GetTransactionTestSuite(void) {
    return &s_transactionSuite;
}
