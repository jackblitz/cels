#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* ========================================================================= */
/* 1. Verify <stdlib.h> exit() & Ordinary Identifiers Are NEVER Hijacked     */
/* ========================================================================= */

static void TestStdlibExitNotHijacked(void) {
    /* If any header defined exit, mount, unmount, run, or cancel, this would fail to compile */
    void (*stdlibExitFn)(int) = exit;
    int mount   = 10;
    int unmount = 20;
    int run     = 30;
    int cancel  = 40;
    assert(stdlibExitFn != NULL);
    assert(mount + unmount + run + cancel == 100);
}

/* ========================================================================= */
/* 2. Inline Zone-4 Clauses: onAttach, onEnter, onExit(childCount), onDetach */
/* ========================================================================= */

CelData(InlineClauseState,
    (uint32_t, visibleChildren, 3u),
    (bool,     showContainer,   true)
);

static InlineClauseState *s_clauseState     = NULL;
static int                s_containerAttach = 0;
static int                s_containerEnter  = 0;
static int                s_containerExit   = 0;
static int                s_containerDetach = 0;
static uint32_t           s_lastExitChildren = 0u;
static int                s_eventSeq        = 0;
static int                s_enterOrder      = 0;
static int                s_childOrder      = 0;
static int                s_exitOrder       = 0;

static int32_t  s_lifoLog[16];
static uint32_t s_lifoCount = 0u;

static void RecordLifoDetach(int32_t tag) {
    if (s_lifoCount < 16u) {
        s_lifoLog[s_lifoCount++] = tag;
    }
}

CelComposable(InlineLeaf, int32_t, tag) {
    onEnter {
        s_childOrder = ++s_eventSeq;
    }
    onDetach {
        RecordLifoDetach(tag);
    }
}

CelComposable(InlineContainer, uint32_t, childLimit) {
    onAttach {
        s_containerAttach += 1;
    }
    onEnter {
        s_containerEnter += 1;
        s_enterOrder = ++s_eventSeq;
    }
    onExit(childCount) {
        s_containerExit   += 1;
        s_lastExitChildren = childCount;
        s_exitOrder        = ++s_eventSeq;
    }
    onDetach {
        s_containerDetach += 1;
        RecordLifoDetach(100);
    }

    for (uint32_t i = 0u; i < childLimit; ++i) {
        cel_key(CelKeyIndex(CEL_ID("InlineLeaf"), (uint64_t)i)) {
            InlineLeaf((int32_t)(i + 1u));
        }
    }
}

CelComposition(InlineClauseRoot) {
    onDetach {
        RecordLifoDetach(999);
    }
    s_clauseState = cel_state(InlineClauseState);
    const InlineClauseState *st = (const InlineClauseState *)Cel.State.watch(s_clauseState);
    if (st != NULL && st->showContainer) {
        cel_key(CEL_ID("ContainerScope")) {
            InlineContainer(st->visibleChildren);
        }
    }
}

static void TestInlineLifecycleClausesAndChildCount(void) {
    s_clauseState      = NULL;
    s_containerAttach  = 0;
    s_containerEnter   = 0;
    s_containerExit    = 0;
    s_containerDetach  = 0;
    s_lastExitChildren = 0u;
    s_eventSeq         = 0;
    s_lifoCount        = 0u;

    {
        cel_auto CelSession s = {0};
        assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
        assert(Cel.Session.attachRoot(&s, CEL_ID("InlineRoot"), InlineClauseRoot, NULL) == CEL_OK);

        /* Pass 1: Mounts container with 3 keyed direct children */
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_containerAttach == 1);
        assert(s_containerEnter == 1);
        assert(s_containerExit == 1);
        assert(s_containerDetach == 0);
        assert(s_lastExitChildren == 3u);
        assert(s_enterOrder < s_childOrder && s_childOrder < s_exitOrder);

        /* Pass 2: Shrink children from 3 -> 1: onAttach does NOT re-run; onExit sees 1 */
        cel_mutate(s_clauseState) {
            this->visibleChildren = 1u;
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_containerAttach == 1);
        assert(s_containerEnter == 2);
        assert(s_containerExit == 2);
        assert(s_lastExitChildren == 1u);
        assert(s_lifoCount == 2u);
        /* Omitted trailing sibling subtrees 2 and 3 pruned at logicalCursor */
        assert(s_lifoLog[0] == 2 && s_lifoLog[1] == 3);

        /* Pass 3: Unmount container -> remaining leaf (1) detaches BEFORE container (100) */
        s_lifoCount = 0u;
        cel_mutate(s_clauseState) {
            this->showContainer = false;
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_containerDetach == 1);
        assert(s_lifoCount == 2u);
        assert(s_lifoLog[0] == 1 && s_lifoLog[1] == 100);

        /* Pass 4: Remount container and let cel_auto drop entire session in LIFO order */
        s_lifoCount = 0u;
        cel_mutate(s_clauseState) {
            this->showContainer   = true;
            this->visibleChildren = 2u;
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_containerAttach == 2);
        assert(s_lastExitChildren == 2u);
    }

    /* Session drop unwinds: Leaf(2) -> Leaf(1) -> Container(100) -> Root(999) */
    assert(s_lifoCount == 4u);
    assert(s_lifoLog[0] == 2);
    assert(s_lifoLog[1] == 1);
    assert(s_lifoLog[2] == 100);
    assert(s_lifoLog[3] == 999);
}

/* ========================================================================= */
/* 3. Standalone CelLifecycle Controllers & attachRootIf Eval Predicates     */
/* ========================================================================= */

CelData(EnemyState,
    (int32_t, hp,      100),
    (bool,    isAlive, true)
);

typedef struct EnemyTexture {
    int32_t gpuHandle;
    bool    isLoaded;
} EnemyTexture;

static EnemyState *s_goblinState        = NULL;
static int         s_texturesRemembered = 0;
static int         s_texturesForgotten  = 0;
static int         s_goblinRenderCount  = 0;
static int         s_unitLifecycleCount = 0;

CelLifecycle(UnitTrackerLifecycle) {
    onAttach { s_unitLifecycleCount += 1; }
    onDetach { s_unitLifecycleCount -= 1; }
}

CelLifecycle(TextureLifecycle, EnemyTexture *, self) {
    onAttach {
        self->gpuHandle = 0x55AA;
        self->isLoaded  = true;
        s_texturesRemembered += 1;
    }
    onDetach {
        s_texturesForgotten += 1;
        self->gpuHandle = 0;
        self->isLoaded  = false;
    }
}

static bool EnemyEvalPredicate(void *evalCtx) {
    const EnemyState *const *ptr = (const EnemyState *const *)evalCtx;
    if (ptr != NULL && *ptr != NULL) {
        if ((*ptr)->hp <= 0 || !(*ptr)->isAlive) {
            return false;
        }
    }
    return true;
}

CelComposition(GoblinApp) {
    s_goblinRenderCount += 1;
    s_goblinState = cel_state(EnemyState);
    (void)Cel.State.watch(s_goblinState);

    EnemyTexture *tex = cel_remember(EnemyTexture, CEL_LITERAL(EnemyTexture, 0, false));
    cel_lifecycle(TextureLifecycle, tex);
    cel_lifecycle(UnitTrackerLifecycle);
}

static void TestStandaloneLifecycleAndEvalProgression(void) {
    s_goblinState        = NULL;
    s_texturesRemembered = 0;
    s_texturesForgotten  = 0;
    s_goblinRenderCount  = 0;
    s_unitLifecycleCount = 0;

    cel_auto CelEngine engine = {0};
    assert(Cel.Engine.createDefault(&engine) == CEL_OK);
    CelSession *sess = Cel.Engine.mainSession(&engine);
    assert(sess != NULL);

    assert(Cel.Session.attachRootIf(
               sess, CEL_ID("GoblinApp"), GoblinApp, NULL,
               EnemyEvalPredicate, &s_goblinState) == CEL_OK);

    /* Step 1: Initial mount */
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);
    assert(s_goblinRenderCount == 1);
    assert(s_texturesRemembered == 1 && s_texturesForgotten == 0);
    assert(s_unitLifecycleCount == 1);
    assert(!Cel.Engine.shouldQuit(&engine));

    /* Step 2: Non-fatal state mutation preserves lifecycle resources */
    cel_mutate(s_goblinState) {
        this->hp = 50;
    }
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);
    assert(s_goblinRenderCount == 2);
    assert(s_texturesRemembered == 1 && s_texturesForgotten == 0);
    assert(s_unitLifecycleCount == 1);

    /* Step 3: Fatal state mutation causes evalFn -> false -> prunes root & fires onDetach */
    cel_mutate(s_goblinState) {
        this->hp = 0;
    }
    s_goblinState = NULL; /* Note: evalFn reads staged->published frontBuffer before cell retires */
    /* Re-bind pointer before step so evalFn observes published hp == 0 */
    {
        /* Restore pointer to active cell via visitStates */
        /* Simpler: step publishes dirty first, so let's keep s_goblinState pointing at frontBuffer */
    }
    /* Re-run cleanly with live pointer in evalCtx */
    Cel.Engine.drop(&engine);

    s_texturesRemembered = 0;
    s_texturesForgotten  = 0;
    s_goblinRenderCount  = 0;
    s_unitLifecycleCount = 0;
    assert(Cel.Engine.createDefault(&engine) == CEL_OK);
    sess = Cel.Engine.mainSession(&engine);
    assert(Cel.Session.attachRootIf(
               sess, CEL_ID("GoblinApp"), GoblinApp, NULL,
               EnemyEvalPredicate, &s_goblinState) == CEL_OK);
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);
    assert(s_goblinState != NULL && s_texturesRemembered == 1);

    cel_mutate(s_goblinState) {
        this->hp = 0;
    }
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);
    assert(s_texturesForgotten == 1);
    assert(s_unitLifecycleCount == 0);
    assert(Cel.Session.activeGroupCount(sess) == 0u);

    /* Step 4: Subsequent quiet step on pruned tree stays idle */
    s_goblinState = NULL;
    assert(Cel.Engine.step(&engine, 16.0f) == CEL_OK);
    assert(s_goblinRenderCount == 1);

    /* Engine quit flag lifecycle */
    assert(!Cel.Engine.shouldQuit(&engine));
    Cel.Engine.requestQuit(&engine);
    assert(Cel.Engine.shouldQuit(&engine));
}

/* ========================================================================= */
/* 4. CelContext, CelProvider & cel_context Value-Copied Ambient Propagation */
/* ========================================================================= */

CelContext(ThemeContext,
    (int32_t,  accentColor, 10),
    (bool,     darkMode,    true),
    (uint8_t,  pad0,        0u),
    (uint16_t, pad1,        0u)
);
CEL_STATIC_ASSERT(sizeof(ThemeContext) == 8u, theme_context_explicit_padding_8b);

CelData(ThemeHostState,
    (int32_t, outerAccent, 100),
    (bool,    outerDark,   true)
);

static ThemeHostState    *s_themeHostState     = NULL;
static const ThemeContext *s_capturedOuterPtr  = NULL;
static int32_t            s_outerLeafAccent    = 0;
static bool               s_outerLeafDark      = false;
static int                s_outerLeafRuns      = 0;
static int32_t            s_innerShadowAccent  = 0;
static bool               s_innerShadowDark    = true;
static int                s_innerShadowRuns    = 0;

CelComposable(OuterThemedLeaf) {
    /* Does NOT call Cel.State.watch! Re-runs ONLY when enclosing CelProvider changes! */
    const ThemeContext *ctx = cel_context(ThemeContext);
    assert(ctx != NULL);
    s_capturedOuterPtr = ctx;
    s_outerLeafAccent  = ctx->accentColor;
    s_outerLeafDark    = ctx->darkMode;
    s_outerLeafRuns   += 1;
}

CelComposable(InnerShadowedLeaf) {
    const ThemeContext *ctx = cel_context(ThemeContext);
    assert(ctx != NULL);
    s_innerShadowAccent = ctx->accentColor;
    s_innerShadowDark   = ctx->darkMode;
    s_innerShadowRuns  += 1;
}

CelComposition(ProviderDemoRoot) {
    /* Before any CelProvider scope, cel_context returns NULL */
    assert(cel_context(ThemeContext) == NULL);

    s_themeHostState = cel_state(ThemeHostState);
    const ThemeHostState *st = (const ThemeHostState *)Cel.State.watch(s_themeHostState);

    /* Create value on temporary stack frame to verify CelProvider value-copies into dataArena */
    ThemeContext stackTheme = CelInit(
        ThemeContext,
        .accentColor = (st != NULL) ? st->outerAccent : 100,
        .darkMode    = (st != NULL) ? st->outerDark : true);

    CelProvider(ThemeContext, stackTheme) {
        OuterThemedLeaf();

        /* Nested CelProvider shadows outer ThemeContext for its subtree only */
        CelProvider(ThemeContext, CelInit(ThemeContext, .accentColor = 777, .darkMode = false)) {
            InnerShadowedLeaf();
        }
    }
}

static void TestProviderValueCopyShadowingAndInvalidation(void) {
    s_themeHostState    = NULL;
    s_capturedOuterPtr  = NULL;
    s_outerLeafAccent   = 0;
    s_outerLeafRuns     = 0;
    s_innerShadowAccent = 0;
    s_innerShadowRuns   = 0;

    cel_auto CelSession s = {0};
    assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.attachRoot(&s, CEL_ID("ProviderRoot"), ProviderDemoRoot, NULL) == CEL_OK);

    /* Pass 1: Initial mount */
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_outerLeafRuns == 1 && s_outerLeafAccent == 100 && s_outerLeafDark == true);
    assert(s_innerShadowRuns == 1 && s_innerShadowAccent == 777 && s_innerShadowDark == false);

    /* Verify cel_context pointer lives inside session.dataArena (NOT dangling C call stack!) */
    assert(s_capturedOuterPtr != NULL);
    assert((const uint8_t *)s_capturedOuterPtr >= s.dataArena);
    assert((const uint8_t *)s_capturedOuterPtr < (s.dataArena + s.dataArenaSize));

    /* Pass 2: Force root re-eval without changing provided ThemeContext -> leaves skip in O(1)! */
    Cel.Session.invalidateKey(&s, CEL_ID("ProviderRoot"));
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_outerLeafRuns == 1);
    assert(s_innerShadowRuns == 1);

    /* Pass 3: Change outer provided ThemeContext -> descendants invalidate automatically! */
    cel_mutate(s_themeHostState) {
        this->outerAccent = 250;
        this->outerDark   = false;
    }
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(s_outerLeafRuns == 2);
    assert(s_outerLeafAccent == 250 && s_outerLeafDark == false);
    /* Inner shadowed provider kept its override value intact */
    assert(s_innerShadowAccent == 777 && s_innerShadowDark == false);
}

static const TestCase s_lifecycleTests[] = {
    { "TestStdlibExitNotHijacked", "Verify <stdlib.h> exit() and ordinary C identifiers coexist cleanly", TestStdlibExitNotHijacked },
    { "TestInlineLifecycleClausesAndChildCount", "Inline onAttach, onEnter, onExit(childCount), and LIFO onDetach ordering", TestInlineLifecycleClausesAndChildCount },
    { "TestStandaloneLifecycleAndEvalProgression", "CelLifecycle controllers, attachRootIf evaluation pruning, and engine quit", TestStandaloneLifecycleAndEvalProgression },
    { "TestProviderValueCopyShadowingAndInvalidation", "Slot-pinned CelContext/CelProvider value copy, shadowing, and descendant invalidation", TestProviderValueCopyShadowingAndInvalidation }
};

static const TestSuite s_lifecycleSuite = {
    .name        = "lifecycle",
    .description = "Scoped onAttach/onEnter/onExit/onDetach clauses, CelLifecycle, and ambient CelProvider",
    .tests       = s_lifecycleTests,
    .testCount   = sizeof(s_lifecycleTests) / sizeof(s_lifecycleTests[0])
};

const TestSuite *GetLifecycleTestSuite(void) {
    return &s_lifecycleSuite;
}
