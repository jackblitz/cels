#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* ========================================================================= */
/* 1. Conditional Branching & cel_key Pruning Fixtures                       */
/* ========================================================================= */

CelData(TreeNavState,
    (bool, showOptionalSidebar, true),
    (bool, showSubMenu,         true),
    (bool, useAltBranch,        false)
);

typedef struct SidebarResource {
    int32_t resourceHandle;
} SidebarResource;

static SidebarResource *s_lastSidebarRes = NULL;
static int              s_branchAttachA  = 0;
static int              s_branchDetachA  = 0;
static int              s_branchAttachB  = 0;
static int              s_branchDetachB  = 0;
static TreeNavState    *s_navState       = NULL;

CelLifecycle(SidebarLifecycle, SidebarResource *, self) {
    onAttach {
        self->resourceHandle = 0xABCD;
    }
    onDetach {
        self->resourceHandle = 0;
    }
}

CelComposable(SettingsItem) {}

CelComposable(SubMenu) {
    SettingsItem();
}

CelComposable(ProfileWidget) {}

CelComposable(Sidebar, const TreeNavState *, nav) {
    SidebarResource *res = cel_remember(SidebarResource, CEL_LITERAL(SidebarResource, 0));
    s_lastSidebarRes = res;
    cel_lifecycle(SidebarLifecycle, res);
    ProfileWidget();

    const TreeNavState *watched = (const TreeNavState *)Cel.State.watch(nav);
    if (watched != NULL && watched->showSubMenu) {
        cel_key(CEL_ID("Branch_SubMenu")) {
            SubMenu();
        }
    }
}

CelComposable(BranchViewA) {
    onAttach { s_branchAttachA += 1; }
    onDetach { s_branchDetachA += 1; }
    int32_t *stateA = cel_state_raw(int32_t, NULL);
    assert(stateA != NULL);
}

CelComposable(BranchViewB) {
    onAttach { s_branchAttachB += 1; }
    onDetach { s_branchDetachB += 1; }
    int32_t *stateB = cel_state_raw(int32_t, NULL);
    assert(stateB != NULL);
}

CelComposable(ContentArea, const TreeNavState *, nav) {
    const TreeNavState *watched = (const TreeNavState *)Cel.State.watch(nav);
    if (watched != NULL && watched->useAltBranch) {
        cel_key(CEL_ID("Content_AltBranch")) {
            BranchViewB();
        }
    } else {
        cel_key(CEL_ID("Content_PrimaryBranch")) {
            BranchViewA();
        }
    }
}

CelComposable(MainBody, const TreeNavState *, nav) {
    ContentArea(nav);
    const TreeNavState *watched = (const TreeNavState *)Cel.State.watch(nav);
    if (watched != NULL && watched->showOptionalSidebar) {
        cel_key(CEL_ID("Branch_Sidebar")) {
            Sidebar(nav);
        }
    }
}

CelComposable(CloseButton) {}

CelComposable(TitleLabel) {
    int32_t *val = cel_remember(int32_t, 42);
    assert(val != NULL && *val == 42);
}

CelComposable(HeaderBar) {
    TitleLabel();
    CloseButton();
}

CelComposition(RootWindow) {
    s_navState = cel_state(TreeNavState);
    HeaderBar();
    MainBody(s_navState);
}

static void TestTreeInitialMountAndBranchPruning(void) {
    s_lastSidebarRes = NULL;
    s_branchAttachA = 0;
    s_branchDetachA = 0;
    s_branchAttachB = 0;
    s_branchDetachB = 0;
    s_navState      = NULL;

    cel_auto CelSession session = {0};
    assert(Cel.Session.createDefault(&session) == CEL_OK);
    assert(Cel.Session.attachRoot(&session, CEL_ID("RootWindow"), RootWindow, NULL) == CEL_OK);

    /* Pass 1: Full hierarchy mounted (14 groups including cel_key branch scopes) */
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    const uint32_t fullCount = Cel.Session.activeGroupCount(&session);
    assert(fullCount == 14u);
    assert(s_lastSidebarRes != NULL && s_lastSidebarRes->resourceHandle == 0xABCD);
    assert(s_branchAttachA == 1 && s_branchDetachA == 0);
    assert(s_branchAttachB == 0 && s_branchDetachB == 0);

    /* Pass 2: Toggle showSubMenu = false -> prunes Branch_SubMenu + SubMenu + SettingsItem (3 groups) */
    cel_mutate(s_navState) {
        this->showSubMenu = false;
    }
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(Cel.Session.activeGroupCount(&session) == 11u);
    assert(s_lastSidebarRes->resourceHandle == 0xABCD);

    /* Pass 3: Toggle showOptionalSidebar = false -> prunes Branch_Sidebar + Sidebar + ProfileWidget */
    cel_mutate(s_navState) {
        this->showOptionalSidebar = false;
    }
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(Cel.Session.activeGroupCount(&session) == 8u);
    assert(s_lastSidebarRes->resourceHandle == 0);

    /* Pass 4: Swap if/else branch via cel_key -> BranchViewA detaches, BranchViewB attaches */
    cel_mutate(s_navState) {
        this->useAltBranch = true;
    }
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(Cel.Session.activeGroupCount(&session) == 8u);
    assert(s_branchAttachA == 1 && s_branchDetachA == 1);
    assert(s_branchAttachB == 1 && s_branchDetachB == 0);

    /* Pass 5: Re-enable optional sidebar */
    cel_mutate(s_navState) {
        this->showOptionalSidebar = true;
    }
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(Cel.Session.activeGroupCount(&session) == 11u);
    assert(s_lastSidebarRes->resourceHandle == 0xABCD);
}

/* ========================================================================= */
/* 2. Parameterized CelComposable (0..4 Args) & O(1) memcmp Skip             */
/* ========================================================================= */

CelData(PaddedBadgeStyle,
    (int32_t,  weight, 400),
    (uint16_t, flags,  1u),
    (uint8_t,  tag,    3u),
    (uint8_t,  _pad0,  0u)
);
CEL_STATIC_ASSERT(sizeof(PaddedBadgeStyle) == 8u, badge_style_explicit_padding_8b);

typedef struct ParamRootContext {
    uint8_t          a1;
    int64_t          a2;
    bool             a3;
    PaddedBadgeStyle a4;
    int32_t          extVal;
} ParamRootContext;

static int s_runsArity0   = 0;
static int s_runsArity1   = 0;
static int s_runsArity2   = 0;
static int s_runsArity3   = 0;
static int s_runsArity4   = 0;
static int s_runsExternal = 0;

CelComposableDecl(ExternalLinkedWidget, int32_t, code);

CelComposableDef(ExternalLinkedWidget, int32_t, code) {
    assert(code >= 0);
    s_runsExternal += 1;
}

CelComposable(WidgetArity0) {
    s_runsArity0 += 1;
}

CelComposable(WidgetArity1, uint8_t, v1) {
    (void)v1;
    s_runsArity1 += 1;
}

CelComposable(WidgetArity2, uint8_t, v1, int64_t, v2) {
    (void)v1;
    (void)v2;
    s_runsArity2 += 1;
}

CelComposable(WidgetArity3, uint8_t, v1, int64_t, v2, bool, v3) {
    (void)v1;
    (void)v2;
    (void)v3;
    s_runsArity3 += 1;
}

CelComposable(WidgetArity4, uint8_t, v1, int64_t, v2, bool, v3, PaddedBadgeStyle, v4) {
    (void)v1;
    (void)v2;
    (void)v3;
    assert(v4.weight >= 0);
    s_runsArity4 += 1;
}

CelComposition(ParameterizedTreeRoot, ParamRootContext *, ctx) {
    assert(ctx != NULL);
    WidgetArity0();
    WidgetArity1(ctx->a1);
    WidgetArity2(ctx->a1, ctx->a2);
    WidgetArity3(ctx->a1, ctx->a2, ctx->a3);
    WidgetArity4(ctx->a1, ctx->a2, ctx->a3, ctx->a4);
    ExternalLinkedWidget(ctx->extVal);
}

static void TestComposableAritiesAndMemoizationSkip(void) {
    s_runsArity0   = 0;
    s_runsArity1   = 0;
    s_runsArity2   = 0;
    s_runsArity3   = 0;
    s_runsArity4   = 0;
    s_runsExternal = 0;

    ParamRootContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.a1     = 10u;
    ctx.a2     = 2500;
    ctx.a3     = true;
    ctx.a4     = CelInit(PaddedBadgeStyle);
    ctx.extVal = 7;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    const CelId rootKey = CEL_ID("ParameterizedTreeRoot");
    assert(Cel.Session.attachRoot(&s, rootKey, ParameterizedTreeRoot, &ctx) == CEL_OK);

    /* Frame 1: Initial mount evaluates all 6 child composables */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_runsArity0 == 1 && s_runsArity1 == 1 && s_runsArity2 == 1);
    assert(s_runsArity3 == 1 && s_runsArity4 == 1 && s_runsExternal == 1);

    /* Frame 2: Invalidate ONLY root with identical args -> all 6 children skip in O(1)! */
    Cel.Session.invalidateKey(&s, rootKey);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_runsArity0 == 1 && s_runsArity1 == 1 && s_runsArity2 == 1);
    assert(s_runsArity3 == 1 && s_runsArity4 == 1 && s_runsExternal == 1);

    /* Frame 3: Mutate 4th arg CelData struct -> ONLY WidgetArity4 re-evaluates! */
    ctx.a4 = CelInit(PaddedBadgeStyle, .weight = 700);
    Cel.Session.invalidateKey(&s, rootKey);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_runsArity0 == 1 && s_runsArity1 == 1 && s_runsArity2 == 1 && s_runsArity3 == 1);
    assert(s_runsArity4 == 2 && s_runsExternal == 1);

    /* Frame 4: Mutate a2 and extVal -> WidgetArity2, WidgetArity3, WidgetArity4, External run */
    ctx.a2     = 9000;
    ctx.extVal = 8;
    Cel.Session.invalidateKey(&s, rootKey);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_runsArity0 == 1 && s_runsArity1 == 1);
    assert(s_runsArity2 == 2 && s_runsArity3 == 2 && s_runsArity4 == 3 && s_runsExternal == 2);
}

/* ========================================================================= */
/* 3. 100-Item Keyed List Reversal (> 64 Siblings via Zero-Heap Scratch)     */
/* ========================================================================= */

#define REORDER_ITEM_COUNT 100u

CelData(ListOrderState,
    (bool, reversed, false)
);

static ListOrderState *s_listOrderState                 = NULL;
static uint32_t       *s_pinnedSlots[REORDER_ITEM_COUNT];
static uint32_t        s_evalSequence[REORDER_ITEM_COUNT];
static uint32_t        s_evalCursor                     = 0u;

CelComposable(KeyedRowItem, uint32_t, itemId, uint32_t, passNonce) {
    (void)passNonce;
    uint32_t *slot = cel_remember(uint32_t, itemId * 100u + 7u);
    assert(slot != NULL);
    assert(*slot == itemId * 100u + 7u);
    s_pinnedSlots[itemId] = slot;
    if (s_evalCursor < REORDER_ITEM_COUNT) {
        s_evalSequence[s_evalCursor++] = itemId;
    }
}

CelComposition(HundredItemListRoot) {
    s_listOrderState = cel_state(ListOrderState);
    const ListOrderState *ord = (const ListOrderState *)Cel.State.watch(s_listOrderState);
    const uint32_t        nonce = (ord != NULL && ord->reversed) ? 2u : 1u;

    for (uint32_t i = 0u; i < REORDER_ITEM_COUNT; ++i) {
        const uint32_t id = (ord != NULL && ord->reversed) ? (REORDER_ITEM_COUNT - 1u - i) : i;
        cel_key(CelKeyIndex(CEL_ID("KeyedRowItem"), (uint64_t)id)) {
            KeyedRowItem(id, nonce);
        }
    }
}

static void TestHundredItemKeyedListReversalZeroHeap(void) {
    /* Static 256 KiB slab proves > 64-sibling reorderScratch performs ZERO malloc calls */
    CEL_ALIGN64 static uint8_t s_listSlab[CEL_KB(256)];
    uint32_t                  *initialPtrs[REORDER_ITEM_COUNT];

    memset(s_pinnedSlots, 0, sizeof(s_pinnedSlots));
    memset(s_evalSequence, 0, sizeof(s_evalSequence));
    s_evalCursor = 0u;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(
               &s,
               .profile   = CEL_PROFILE_CUSTOM,
               .slab      = s_listSlab,
               .slabBytes = sizeof(s_listSlab)) == CEL_OK);
    assert(s.mem.mode == (uint32_t)CEL_MEM_SLAB);

    assert(Cel.Session.attachRoot(&s, CEL_ID("HundredList"), HundredItemListRoot, NULL) == CEL_OK);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);

    assert(s_evalCursor == REORDER_ITEM_COUNT);
    const uint32_t mountedGroups = Cel.Session.activeGroupCount(&s);
    assert(mountedGroups == 1u + (2u * REORDER_ITEM_COUNT));

    for (uint32_t i = 0u; i < REORDER_ITEM_COUNT; ++i) {
        assert(s_evalSequence[i] == i);
        assert(s_pinnedSlots[i] != NULL);
        initialPtrs[i] = s_pinnedSlots[i];
    }

    /* Reverse all 100 items on frame 2 -> exercises reorderScratch (> 64 siblings) */
    s_evalCursor = 0u;
    cel_mutate(s_listOrderState) {
        this->reversed = true;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);

    assert(s_evalCursor == REORDER_ITEM_COUNT);
    assert(Cel.Session.activeGroupCount(&s) == mountedGroups);
    for (uint32_t i = 0u; i < REORDER_ITEM_COUNT; ++i) {
        assert(s_evalSequence[i] == (REORDER_ITEM_COUNT - 1u - i));
        assert(s_pinnedSlots[i] == initialPtrs[i]);
        assert(*s_pinnedSlots[i] == i * 100u + 7u);
    }
}

/* ========================================================================= */
/* 4. Deep Hierarchy Mount & LIFO Prune                                      */
/* ========================================================================= */

#define DEEP_CHAIN_LEVELS 24

CelData(DeepGateState,
    (bool, mounted, true)
);

static DeepGateState *s_deepGate                    = NULL;
static int32_t        s_deepDetachOrder[DEEP_CHAIN_LEVELS];
static uint32_t       s_deepDetachCount             = 0u;

static void DeepChainNode(int32_t level);

CelComposable(DeepChainComposable, int32_t, level) {
    onDetach {
        if (s_deepDetachCount < (uint32_t)DEEP_CHAIN_LEVELS) {
            s_deepDetachOrder[s_deepDetachCount++] = level;
        }
    }
    if (level < DEEP_CHAIN_LEVELS) {
        DeepChainNode(level + 1);
    }
}

static void DeepChainNode(int32_t level) {
    cel_key(CelKeyIndex(CEL_ID("DeepLevel"), (uint64_t)level)) {
        DeepChainComposable(level);
    }
}

CelComposition(DeepHierarchyRoot) {
    s_deepGate = cel_state(DeepGateState);
    const DeepGateState *gate = (const DeepGateState *)Cel.State.watch(s_deepGate);
    if (gate != NULL && gate->mounted) {
        DeepChainNode(1);
    }
}

static void TestDeepHierarchyMountAndPrune(void) {
    s_deepGate        = NULL;
    s_deepDetachCount = 0u;
    memset(s_deepDetachOrder, 0, sizeof(s_deepDetachOrder));

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("DeepRoot"), DeepHierarchyRoot, NULL) == CEL_OK);

    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(Cel.Session.activeGroupCount(&s) == 1u + (2u * (uint32_t)DEEP_CHAIN_LEVELS));
    assert(s_deepDetachCount == 0u);

    /* Prune entire 24-level subtree and verify deepest leaf detaches first (24 -> 1) */
    cel_mutate(s_deepGate) {
        this->mounted = false;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(Cel.Session.activeGroupCount(&s) == 1u);
    assert(s_deepDetachCount == (uint32_t)DEEP_CHAIN_LEVELS);

    for (uint32_t i = 0u; i < (uint32_t)DEEP_CHAIN_LEVELS; ++i) {
        assert(s_deepDetachOrder[i] == (DEEP_CHAIN_LEVELS - (int32_t)i));
    }
}

static const TestCase s_treeTests[] = {
    { "TestTreeInitialMountAndBranchPruning", "CelComposition hierarchy, cel_key if/else switching, and subtree pruning", TestTreeInitialMountAndBranchPruning },
    { "TestComposableAritiesAndMemoizationSkip", "0..4-arg CelComposable & CelComposableDef O(1) memcmp parameter-equality skipping", TestComposableAritiesAndMemoizationSkip },
    { "TestHundredItemKeyedListReversalZeroHeap", "100-item keyed list reversal (> 64 siblings) via zero-malloc reorderScratch", TestHundredItemKeyedListReversalZeroHeap },
    { "TestDeepHierarchyMountAndPrune", "24-level deep hierarchy mount and strict LIFO leaf-to-root pruning", TestDeepHierarchyMountAndPrune }
};

static const TestSuite s_treeSuite = {
    .name        = "tree",
    .description = "Composable tree hierarchy, 0..4-arg O(1) skip, cel_key branching & >64-item reorderScratch",
    .tests       = s_treeTests,
    .testCount   = sizeof(s_treeTests) / sizeof(s_treeTests[0])
};

const TestSuite *GetTreeTestSuite(void) {
    return &s_treeSuite;
}
