#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* ========================================================================= */
/* 1. CelData Default Seeding & Zero-Preserving cel_state Overrides          */
/* ========================================================================= */

CelData(WindowConfigState,
    (int32_t, width,   800),
    (int32_t, height,  600),
    (float,   opacity, 0.95f),
    (bool,    isOpen,  true)
);

static WindowConfigState *s_defaultCfg = NULL;
static WindowConfigState *s_zeroCfg    = NULL;

CelComposition(DefaultsAndZeroRoot) {
    s_defaultCfg = cel_state(WindowConfigState);
    s_zeroCfg    = cel_state(WindowConfigState, .width = 0, .opacity = 0.0f, .isOpen = false);
}

static void TestCelStateDefaultsAndZeroSafeOverrides(void) {
    s_defaultCfg = NULL;
    s_zeroCfg    = NULL;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("DefaultsRoot"), DefaultsAndZeroRoot, NULL) == CEL_OK);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);

    assert(s_defaultCfg != NULL && s_zeroCfg != NULL);
    assert(s_defaultCfg != s_zeroCfg);
    assert(s_defaultCfg->width == 800);
    assert(s_defaultCfg->height == 600);
    assert(s_defaultCfg->opacity == 0.95f);
    assert(s_defaultCfg->isOpen == true);

    /* Explicit 0, 0.0f, and false overrides MUST NOT fall back to CelData defaults */
    assert(s_zeroCfg->width == 0);
    assert(s_zeroCfg->height == 600);
    assert(s_zeroCfg->opacity == 0.0f);
    assert(s_zeroCfg->isOpen == false);
}

/* ========================================================================= */
/* 2. Double-Buffered Staging & memcmp No-Op Mutation Suppression            */
/* ========================================================================= */

CelData(CounterCellState,
    (int32_t, count, 10),
    (int32_t, tag,   3)
);

CelData(BumpTriggerSignal);

static CounterCellState *s_counterPtr      = NULL;
static int               s_watcherEvalRuns = 0;
static int32_t           s_watcherSeenVal  = 0;
static int32_t           s_midPassFrontVal = -1;

CelComposable(CounterWatcherLeaf, const CounterCellState *, st) {
    const CounterCellState *w = (const CounterCellState *)Cel.State.watch(st);
    assert(w == st);
    s_watcherEvalRuns += 1;
    s_watcherSeenVal   = w->count;
}

CelComposition(DoubleBufferRoot) {
    s_counterPtr = cel_state(CounterCellState);

    cel_connect(BumpTriggerSignal) {
        const int32_t before = s_counterPtr->count;
        cel_mutate(s_counterPtr) {
            this->count = before + 50;
        }
        /* frontBuffer MUST remain immutable mid-pass until publication between passes */
        s_midPassFrontVal = s_counterPtr->count;
        assert(s_midPassFrontVal == before);
    }

    CounterWatcherLeaf(s_counterPtr);
}

static void TestDoubleBufferedStagingAndNoopSuppression(void) {
    s_counterPtr      = NULL;
    s_watcherEvalRuns = 0;
    s_watcherSeenVal  = 0;
    s_midPassFrontVal = -1;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("DoubleBufferRoot"), DoubleBufferRoot, NULL) == CEL_OK);

    /* Initial mount */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_watcherEvalRuns == 1 && s_watcherSeenVal == 10);

    /* External staging writes to backBuffer; frontBuffer stays 10 until step() */
    cel_mutate(s_counterPtr) {
        this->count = 25;
    }
    assert(s_counterPtr->count == 10);
    assert(Cel.Session.needsStep(&s) == true);

    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_counterPtr->count == 25);
    assert(s_watcherEvalRuns == 2 && s_watcherSeenVal == 25);

    /* Mid-pass signal handler mutates backBuffer (25 -> 75) while frontBuffer reads 25 */
    cel_signal(BumpTriggerSignal);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_midPassFrontVal == 25);
    assert(s_counterPtr->count == 75 && s_watcherSeenVal == 75);
    const int runsAfterSignal = s_watcherEvalRuns;

    /* No-op cel_mutate writing identical bytes MUST be suppressed by memcmp */
    cel_mutate(s_counterPtr) {
        this->count = 75;
        this->tag   = 3;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_watcherEvalRuns == runsAfterSignal);
}

/* ========================================================================= */
/* 3. Tree Edits, cel_remember Destructors, LIFO Order & Nested Watchers     */
/* ========================================================================= */

typedef struct TrackedResource {
    int32_t  id;
    uint32_t magic;
} TrackedResource;

CelData(EditLayoutState,
    (int32_t, mode, 0),
    (bool,    showParent, true)
);

CelData(ItemValueState,
    (int32_t, val, 0)
);

static EditLayoutState *s_editLayout       = NULL;
static ItemValueState  *s_itemStates[4];
static TrackedResource *s_resources[4];
static int32_t         *s_rememberedVals[4];
static int32_t         *s_beforeChildren   = NULL;
static int32_t         *s_afterChildren    = NULL;
static int              s_nodeRuns[4];
static int              s_parentRuns[3];
static int              s_creates          = 0;
static int              s_destroys         = 0;
static int              s_slotDestructors  = 0;
static int32_t          s_destroyedIds[64];

static void OnSlotTagDestroy(void *slotPtr, CelSession *session) {
    (void)session;
    const int32_t *tag = (const int32_t *)slotPtr;
    assert(tag != NULL && *tag >= 1000);
    s_slotDestructors += 1;
}

CelLifecycle(TrackedResourceLifecycle, TrackedResource *, res) {
    onAttach {
        res->magic = 0xABCDEF12u;
        s_creates += 1;
    }
    onDetach {
        assert(res->magic == 0xABCDEF12u);
        if (s_destroys < 64) {
            s_destroyedIds[s_destroys] = res->id;
        }
        s_destroys += 1;
        res->magic  = 0u;
    }
}

CelComposable(EditableNode, int32_t, id) {
    s_nodeRuns[id] += 1;
    TrackedResource *res = cel_remember(
        TrackedResource, CEL_LITERAL(TrackedResource, id, 0u));
    res->id = id;
    cel_lifecycle(TrackedResourceLifecycle, res);

    int32_t *slotTag = cel_remember(int32_t, 1000 + id, OnSlotTagDestroy);
    assert(slotTag != NULL && *slotTag == 1000 + id);

    int32_t *val = cel_remember(int32_t, id * 100);
    s_resources[id]      = res;
    s_rememberedVals[id] = val;

    if (s_itemStates[id] != NULL) {
        (void)Cel.State.watch(s_itemStates[id]);
    }
}

static void KeyedEditableNode(int32_t id) {
    cel_key(CelKeyIndex(CEL_ID("editable-node"), (uint64_t)id)) {
        EditableNode(id);
    }
}

CelComposition(EditReorderRoot) {
    s_editLayout = cel_state(EditLayoutState);
    for (int32_t i = 0; i < 4; ++i) {
        s_itemStates[i] = cel_state(ItemValueState, .val = i * 100);
    }

    const EditLayoutState *st = (const EditLayoutState *)Cel.State.watch(s_editLayout);
    const int32_t mode = (st != NULL) ? st->mode : 0;

    s_beforeChildren = cel_remember(int32_t, 123);
    if (mode == 0) { KeyedEditableNode(0); KeyedEditableNode(1); KeyedEditableNode(2); }
    if (mode == 1) { KeyedEditableNode(0); KeyedEditableNode(3); KeyedEditableNode(1); KeyedEditableNode(2); }
    if (mode == 2) { KeyedEditableNode(2); KeyedEditableNode(1); KeyedEditableNode(3); KeyedEditableNode(0); }
    if (mode == 3) { KeyedEditableNode(1); KeyedEditableNode(2); }
    s_afterChildren = cel_remember(int32_t, 456);
}

static void TestEditsPreserveResourcesAndSubscriptions(void) {
    s_creates         = 0;
    s_destroys        = 0;
    s_slotDestructors = 0;
    memset(s_destroyedIds, 0, sizeof(s_destroyedIds));
    memset(s_resources, 0, sizeof(s_resources));
    memset(s_rememberedVals, 0, sizeof(s_rememberedVals));
    memset(s_nodeRuns, 0, sizeof(s_nodeRuns));
    memset(s_itemStates, 0, sizeof(s_itemStates));

    {
        cel_auto CelSession s = {0};
        assert(Cel.Session.createDefault(&s) == CEL_OK);
        assert(Cel.Session.attachRoot(&s, CEL_ID("EditRoot"), EditReorderRoot, NULL) == CEL_OK);

        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_creates == 3 && s_destroys == 0 && s_slotDestructors == 0);

        TrackedResource *savedRes    = s_resources[1];
        int32_t         *savedVal    = s_rememberedVals[1];
        int32_t         *savedBefore = s_beforeChildren;
        int32_t         *savedAfter  = s_afterChildren;

        for (int32_t mode = 1; mode <= 3; ++mode) {
            cel_mutate(s_editLayout) {
                this->mode = mode;
            }
            assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
            assert(s_resources[1] == savedRes && s_rememberedVals[1] == savedVal);
            assert(s_beforeChildren == savedBefore && s_afterChildren == savedAfter);
            assert(*savedBefore == 123 && *savedAfter == 456);
            assert(savedRes->magic == 0xABCDEF12u);
        }
        assert(s_creates == 4 && s_destroys == 2 && s_slotDestructors == 2);

        /* Reactive watch subscription on reordered Node(1) survives all moves! */
        const int runsNode1Before = s_nodeRuns[1];
        const int runsNode2Before = s_nodeRuns[2];
        cel_mutate(s_itemStates[1]) {
            this->val = 321;
        }
        *savedVal = 321;
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_nodeRuns[1] == runsNode1Before + 1);
        assert(s_nodeRuns[2] == runsNode2Before);
        assert(s_rememberedVals[1] == savedVal && *s_rememberedVals[1] == 321);
    }

    assert(s_destroys == s_creates);
    assert(s_slotDestructors == s_creates);
}

CelComposable(LifoParentGroup) {
    s_parentRuns[0] += 1;
    KeyedEditableNode(0);
    /* Parent resource registered AFTER child must still detach AFTER child (LIFO) */
    TrackedResource *parent = cel_remember(
        TrackedResource, CEL_LITERAL(TrackedResource, 9, 0u));
    parent->id = 9;
    cel_lifecycle(TrackedResourceLifecycle, parent);
}

CelComposition(LifoTeardownRoot) {
    s_editLayout = cel_state(EditLayoutState);
    const EditLayoutState *st = (const EditLayoutState *)Cel.State.watch(s_editLayout);
    if (st == NULL || st->showParent) {
        cel_key(CEL_ID("LifoParentBranch")) {
            LifoParentGroup();
        }
    }
}

static void TestChildBeforeParentLifoTeardown(void) {
    s_creates         = 0;
    s_destroys        = 0;
    s_slotDestructors = 0;
    memset(s_destroyedIds, 0, sizeof(s_destroyedIds));
    memset(s_itemStates, 0, sizeof(s_itemStates));

    CelSession s = {0};
    assert(Cel.Session.createDefault(&s) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("LifoRoot"), LifoTeardownRoot, NULL) == CEL_OK);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_creates == 2 && s_destroys == 0);

    /* Unmount subtree: child (id 0) MUST detach before parent (id 9) */
    cel_mutate(s_editLayout) {
        this->showParent = false;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_destroys == 2);
    assert(s_destroyedIds[0] == 0 && s_destroyedIds[1] == 9);

    /* Remount and drop session while a different session is active on TLS */
    cel_mutate(s_editLayout) {
        this->showParent = true;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);

    CelSession other = {0};
    assert(Cel.Session.create(&other, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&other, CEL_ID("DefaultsRoot"), DefaultsAndZeroRoot, NULL) == CEL_OK);
    assert(Cel.Session.step(&other, 16.0f) == CEL_OK);
    assert(Cel.Session.current() == &other);

    const int beforeDrop = s_destroys;
    Cel.Session.drop(&s);
    assert(s_destroys == beforeDrop + 2);
    assert(s_destroyedIds[beforeDrop] == 0 && s_destroyedIds[beforeDrop + 1] == 9);
    assert(Cel.Session.current() == &other);

    Cel.Session.drop(&other);
}

/* ========================================================================= */
/* 4. Unmount / Remount State Cell Reclamation Without Leaking Cells         */
/* ========================================================================= */

CelData(ChurnGateState,
    (bool, mounted, true)
);

static ChurnGateState    *s_churnGate  = NULL;
static WindowConfigState *s_churnChild = NULL;

CelComposable(ChurnStatefulLeaf) {
    s_churnChild = cel_state(WindowConfigState);
}

CelComposition(ChurnReclaimRoot) {
    s_churnGate = cel_state(ChurnGateState);
    const ChurnGateState *g = (const ChurnGateState *)Cel.State.watch(s_churnGate);
    if (g != NULL && g->mounted) {
        cel_key(CEL_ID("ChurnLeafBranch")) {
            ChurnStatefulLeaf();
        }
    }
}

static void TestUnmountRemountStateCellReclamation(void) {
    s_churnGate  = NULL;
    s_churnChild = NULL;

    /* MICRO_16K has maxStates == 8; 32 mount/unmount cycles MUST reclaim retired cells! */
    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(s.maxStates == 8u);
    assert(Cel.Session.attachRoot(&s, CEL_ID("ChurnRoot"), ChurnReclaimRoot, NULL) == CEL_OK);

    for (uint32_t cycle = 0u; cycle < 32u; ++cycle) {
        if (cycle > 0u) {
            cel_mutate(s_churnGate) {
                this->mounted = true;
            }
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_churnChild != NULL);
        /* Every fresh mount must re-seed declared CelData defaults (800 x 600) */
        assert(s_churnChild->width == 800 && s_churnChild->height == 600);
        assert(s.stateCellCount <= 3u);

        cel_mutate(s_churnChild) {
            this->width = 1920;
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_churnChild->width == 1920);

        cel_mutate(s_churnGate) {
            this->mounted = false;
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    }
    assert(s.stateCellCount <= 3u);
}

static const TestCase s_stateLifetimeTests[] = {
    { "TestCelStateDefaultsAndZeroSafeOverrides", "CelData default seeding and zero-preserving cel_state overrides", TestCelStateDefaultsAndZeroSafeOverrides },
    { "TestDoubleBufferedStagingAndNoopSuppression", "Immutable mid-pass frontBuffer, atomic publication, and memcmp no-op suppression", TestDoubleBufferedStagingAndNoopSuppression },
    { "TestEditsPreserveResourcesAndSubscriptions", "Keyed sibling reordering preserves cel_remember slots, destructors, and watchers", TestEditsPreserveResourcesAndSubscriptions },
    { "TestChildBeforeParentLifoTeardown", "Child resources tear down before parent resources on unmount and drop", TestChildBeforeParentLifoTeardown },
    { "TestUnmountRemountStateCellReclamation", "32 unmount/remount cycles in an 8-state MICRO_16K session reclaim retired cells", TestUnmountRemountStateCellReclamation }
};

static const TestSuite s_stateLifetimeSuite = {
    .name        = "state_lifetime",
    .description = "CelData state seeding, double-buffered cel_mutate, LIFO slot destructors & cell reclamation",
    .tests       = s_stateLifetimeTests,
    .testCount   = sizeof(s_stateLifetimeTests) / sizeof(s_stateLifetimeTests[0])
};

const TestSuite *GetStateLifetimeTestSuite(void) {
    return &s_stateLifetimeSuite;
}
