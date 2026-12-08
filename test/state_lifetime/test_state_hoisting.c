#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* ========================================================================= */
/* 1. Targeted O(1) Leaf Recomposition via Hoisted cel_state Pointers        */
/* ========================================================================= */

CelData(HoistedPaneState,
    (int32_t, width,  800),
    (int32_t, height, 600),
    (bool,    isOpen, true)
);

CelData(TeardownToggleState,
    (bool, enable, true)
);

static HoistedPaneState *s_paneA            = NULL;
static HoistedPaneState *s_paneB            = NULL;
static int               s_rootRuns         = 0;
static int               s_middlePanelRuns  = 0;
static int               s_cleanToolbarRuns = 0;
static int               s_leafARuns        = 0;
static int               s_leafBRuns        = 0;
static int32_t           s_leafALastWidth   = 0;
static int32_t           s_leafBLastWidth   = 0;

CelComposable(CleanToolbar) {
    s_cleanToolbarRuns += 1;
}

CelComposable(HoistedLeafA, const HoistedPaneState *, st) {
    const HoistedPaneState *watched = (const HoistedPaneState *)Cel.State.watch(st);
    assert(watched == st);
    s_leafARuns     += 1;
    s_leafALastWidth = watched->width;
}

CelComposable(HoistedLeafB, const HoistedPaneState *, other) {
    const HoistedPaneState *watched = (const HoistedPaneState *)Cel.State.watch(other);
    assert(watched == other);
    s_leafBRuns     += 1;
    s_leafBLastWidth = watched->width;
}

CelComposable(IntermediateSplitPanel, const HoistedPaneState *, stA, const HoistedPaneState *, stB) {
    /* Does NOT call Cel.State.watch; must skip its own body unless props change,
     * while traversing directly to whichever leaf watcher is invalidated! */
    s_middlePanelRuns += 1;
    HoistedLeafA(stA);
    HoistedLeafB(stB);
}

CelComposition(HoistedDashboardRoot) {
    s_rootRuns += 1;
    s_paneA     = cel_state(HoistedPaneState);
    s_paneB     = cel_state(HoistedPaneState, .width = 1920, .height = 1080);

    CleanToolbar();
    IntermediateSplitPanel(s_paneA, s_paneB);
}

static void TestStateHoistingTargetedLeafO1Skip(void) {
    s_paneA            = NULL;
    s_paneB            = NULL;
    s_rootRuns         = 0;
    s_middlePanelRuns  = 0;
    s_cleanToolbarRuns = 0;
    s_leafARuns        = 0;
    s_leafBRuns        = 0;
    s_leafALastWidth   = 0;
    s_leafBLastWidth   = 0;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("HoistedDashboardRoot"), HoistedDashboardRoot, NULL) == CEL_OK);

    /* Frame 1: Initial mount evaluates entire hierarchy once */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_paneA != NULL && s_paneB != NULL && s_paneA != s_paneB);
    assert(s_rootRuns == 1 && s_middlePanelRuns == 1 && s_cleanToolbarRuns == 1);
    assert(s_leafARuns == 1 && s_leafALastWidth == 800);
    assert(s_leafBRuns == 1 && s_leafBLastWidth == 1920);

    /* Frame 2: Mutate ONLY s_paneA -> LeafA recomposes; CleanToolbar & LeafB skip in O(1)! */
    cel_mutate(s_paneA) {
        this->width = 1280;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_leafARuns == 2 && s_leafALastWidth == 1280);
    assert(s_leafBRuns == 1 && s_leafBLastWidth == 1920);
    assert(s_cleanToolbarRuns == 1);

    /* Frame 3: Mutate ONLY s_paneB -> LeafB recomposes; CleanToolbar & LeafA skip in O(1)! */
    cel_mutate(s_paneB) {
        this->width = 2560;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_leafARuns == 2 && s_leafALastWidth == 1280);
    assert(s_leafBRuns == 2 && s_leafBLastWidth == 2560);
    assert(s_cleanToolbarRuns == 1);

    /* Frame 4: Quiet step with zero mutations skips entire root in O(1) */
    const int prevRootRuns   = s_rootRuns;
    const int prevMiddleRuns = s_middlePanelRuns;
    assert(Cel.Session.needsStep(&s) == false);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_rootRuns == prevRootRuns);
    assert(s_middlePanelRuns == prevMiddleRuns);
    assert(s_leafARuns == 2 && s_leafBRuns == 2 && s_cleanToolbarRuns == 1);
}

/* ========================================================================= */
/* 2. Multiple Distinct Instances Across Keyed Branches Without String IDs   */
/* ========================================================================= */

static HoistedPaneState *s_branchInstances[3];
static int               s_branchConsumerRuns[3];

CelComposable(KeyedPaneConsumer, int32_t, slotIdx, const HoistedPaneState *, pane) {
    (void)Cel.State.watch(pane);
    s_branchConsumerRuns[slotIdx] += 1;
}

CelComposable(KeyedPaneOwner, int32_t, slotIdx) {
    HoistedPaneState *pane = cel_state(HoistedPaneState, .width = (slotIdx + 1) * 320);
    s_branchInstances[slotIdx] = pane;
    KeyedPaneConsumer(slotIdx, pane);
}

CelComposition(HoistedMultiBranchRoot) {
    for (int32_t i = 0; i < 3; ++i) {
        cel_key(CelKeyIndex(CEL_ID("PaneBranch"), (uint64_t)i)) {
            KeyedPaneOwner(i);
        }
    }
}

static void TestStateHoistingMultipleBranchInstances(void) {
    memset(s_branchInstances, 0, sizeof(s_branchInstances));
    memset(s_branchConsumerRuns, 0, sizeof(s_branchConsumerRuns));

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("MultiBranchRoot"), HoistedMultiBranchRoot, NULL) == CEL_OK);

    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_branchInstances[0] != NULL && s_branchInstances[1] != NULL && s_branchInstances[2] != NULL);
    assert(s_branchInstances[0] != s_branchInstances[1]);
    assert(s_branchInstances[1] != s_branchInstances[2]);
    assert(s_branchInstances[0]->width == 320);
    assert(s_branchInstances[1]->width == 640);
    assert(s_branchInstances[2]->width == 960);
    assert(s_branchConsumerRuns[0] == 1 && s_branchConsumerRuns[1] == 1 && s_branchConsumerRuns[2] == 1);

    /* Mutate middle branch instance only */
    cel_mutate(s_branchInstances[1]) {
        this->width = 777;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_branchInstances[1]->width == 777);
    assert(s_branchConsumerRuns[0] == 1);
    assert(s_branchConsumerRuns[1] == 2);
    assert(s_branchConsumerRuns[2] == 1);
}

/* ========================================================================= */
/* 3. Automatic State Cell Retirement & Stale-Mutation Rejection on Unmount  */
/* ========================================================================= */

static TeardownToggleState *s_capturedToggle      = NULL;
static HoistedPaneState    *s_capturedTeardownWin = NULL;
static int                  s_teardownChildRuns   = 0;

CelComposable(HoistedTeardownChild) {
    HoistedPaneState *win = cel_state(HoistedPaneState, .width = 640);
    s_capturedTeardownWin = win;
    s_teardownChildRuns  += 1;
}

CelComposition(HoistedTeardownRoot) {
    TeardownToggleState *toggle = cel_state(TeardownToggleState);
    (void)Cel.State.watch(toggle);
    s_capturedToggle = toggle;

    if (toggle->enable) {
        cel_key(CEL_ID("TeardownChildBranch")) {
            HoistedTeardownChild();
        }
    }
}

static void TestStateHoistingAutomaticTeardown(void) {
    s_capturedToggle      = NULL;
    s_capturedTeardownWin = NULL;
    s_teardownChildRuns   = 0;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("TeardownRoot"), HoistedTeardownRoot, NULL) == CEL_OK);

    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_teardownChildRuns == 1);
    assert(s_capturedTeardownWin != NULL);

    CelStateCell *targetCell = NULL;
    for (uint32_t i = 0u; i < s.stateCellCount; ++i) {
        if (s.stateCells[i].frontBuffer == s_capturedTeardownWin) {
            targetCell = &s.stateCells[i];
            break;
        }
    }
    assert(targetCell != NULL && targetCell->inUse == true);

    /* Unmount child -> retires cell & clears header sentinel so stale mutations fail cleanly */
    HoistedPaneState *staleWinPtr = s_capturedTeardownWin;
    cel_mutate(s_capturedToggle) {
        this->enable = false;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_teardownChildRuns == 1);
    assert(targetCell->inUse == false);

    CelError.clear();
    assert(CelStateMutateInstance(staleWinPtr) == NULL);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);
}

static const TestCase s_stateHoistingTests[] = {
    { "TestStateHoistingTargetedLeafO1Skip", "Hoisted cel_state recomposes only watching LeafA while skipping clean siblings in O(1)", TestStateHoistingTargetedLeafO1Skip },
    { "TestStateHoistingMultipleBranchInstances", "Distinct cel_state instances across keyed branches without string collisions", TestStateHoistingMultipleBranchInstances },
    { "TestStateHoistingAutomaticTeardown", "Automatic cell retirement and stale-pointer mutation rejection on composable unmount", TestStateHoistingAutomaticTeardown }
};

static const TestSuite s_stateHoistingSuite = {
    .name        = "state_hoisting",
    .description = "Pointer-hoisted cel_state, Cel.State.watch(ptr) targeted O(1) leaf updates & teardown",
    .tests       = s_stateHoistingTests,
    .testCount   = sizeof(s_stateHoistingTests) / sizeof(s_stateHoistingTests[0])
};

const TestSuite *GetStateHoistingTestSuite(void) {
    return &s_stateHoistingSuite;
}
