#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* Compile-time verification that CelSession & CelEngine sit safely on any C thread stack */
CEL_STATIC_ASSERT(sizeof(CelSession) <= 4096u, test_cel_session_stack_safe_4k);
CEL_STATIC_ASSERT(sizeof(CelEngine) <= 4096u, test_cel_engine_stack_safe_4k);

CelData(SlabCounterState,
    (int32_t, count, 42),
    (bool,    active, true)
);

static int             s_slabAutoDetachCount = 0;
static SlabCounterState *s_slabCapturedState = NULL;

CelComposable(SlabChildItem, int32_t, idx) {
    int32_t *slot = cel_remember(int32_t, idx * 10);
    assert(slot != NULL);
    assert(*slot == idx * 10);
}

CelComposition(SlabSmokeRoot) {
    onDetach {
        s_slabAutoDetachCount += 1;
    }
    s_slabCapturedState = cel_state(SlabCounterState);
    assert(s_slabCapturedState != NULL);
    for (int32_t i = 0; i < 4; ++i) {
        cel_key(CelKeyIndex(CEL_ID("SlabChildItem"), (uint64_t)i)) {
            SlabChildItem(i);
        }
    }
}

CelComposition(SlabOverflowRoot) {
    for (uint32_t i = 0u; i < 12u; ++i) {
        cel_key(CelKeyIndex(CEL_ID("OverflowItem"), (uint64_t)i)) {
            SlabChildItem((int32_t)i);
        }
    }
}

static void TestDefaultSlab(void) {
    CelSession session = {0};
    assert(Cel.Session.createDefault(&session) == CEL_OK);
    assert(session.magic == CEL_SESSION_MAGIC);
    assert(session.profile == CEL_PROFILE_APP_1M);
    assert(session.ownsMem == true);
    assert(session.maxGroups == 2048u);
    assert(session.maxSlots == 2048u);
    assert(session.maxStates == 512u);
    assert(session.maxCleanups == 2048u);
    assert(session.dataArena != NULL);
    assert(session.dataArenaSize >= CEL_KB(128));
    assert((((uintptr_t)session.dataArena) % 64u) == 0u);

    Cel.Session.drop(&session);
    assert(session.magic == 0u);
    assert(session.dataArena == NULL);

    /* Zero-capacity CEL_PROFILE_CUSTOM kwargs also defaults to APP_1M */
    assert(Cel.Session.create(&session, .profile = CEL_PROFILE_CUSTOM) == CEL_OK);
    assert(session.magic == CEL_SESSION_MAGIC);
    assert(session.profile == CEL_PROFILE_APP_1M);
    assert(session.maxGroups == 2048u);
    Cel.Session.drop(&session);
    assert(session.magic == 0u);
}

static void TestCanonicalCapacityProfiles(void) {
    typedef struct ProfileExpectation {
        CelProfile profile;
        uint32_t   maxGroups;
        uint32_t   maxSlots;
        uint32_t   maxStates;
        uint32_t   maxCleanups;
    } ProfileExpectation;

    static const ProfileExpectation k_profiles[4] = {
        { CEL_PROFILE_MICRO_16K,   32u,   48u,    8u,   32u },
        { CEL_PROFILE_TUI_256K,   512u,  512u,  128u,  512u },
        { CEL_PROFILE_APP_1M,    2048u, 2048u,  512u, 2048u },
        { CEL_PROFILE_GAME_8M,   8192u, 8192u, 2048u, 8192u }
    };

    for (size_t i = 0u; i < 4u; ++i) {
        cel_auto CelSession s = {0};
        assert(Cel.Session.create(&s, .profile = k_profiles[i].profile) == CEL_OK);
        assert(s.profile == k_profiles[i].profile);
        assert(s.maxGroups == k_profiles[i].maxGroups);
        assert(s.maxSlots == k_profiles[i].maxSlots);
        assert(s.maxStates == k_profiles[i].maxStates);
        assert(s.maxCleanups == k_profiles[i].maxCleanups);
        assert((((uintptr_t)s.dataArena) % 64u) == 0u);

        assert(Cel.Session.attachRoot(&s, CEL_ID("SlabSmokeRoot"), SlabSmokeRoot, NULL) == CEL_OK);
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_slabCapturedState != NULL && s_slabCapturedState->count == 42);
    }
}

static void TestZeroHeapStaticByteArraySlab(void) {
    CEL_ALIGN64 static uint8_t s_staticSlab[CEL_KB(32)];
    assert((((uintptr_t)s_staticSlab) % 64u) == 0u);

    s_slabAutoDetachCount = 0;
    s_slabCapturedState   = NULL;

    for (uint32_t pass = 0u; pass < 2u; ++pass) {
        CelSession s = {0};
        assert(Cel.Session.create(
                   &s,
                   .profile   = CEL_PROFILE_CUSTOM,
                   .slab      = s_staticSlab,
                   .slabBytes = sizeof(s_staticSlab)) == CEL_OK);

        assert(s.mem.mode == (uint32_t)CEL_MEM_SLAB);
        assert(s.mem.base == s_staticSlab);
        assert(s.mem.capacity == sizeof(s_staticSlab));
        assert(s.dataArena >= s_staticSlab);
        assert((s.dataArena + s.dataArenaSize) <= (s_staticSlab + sizeof(s_staticSlab)));
        assert((((uintptr_t)s.dataArena) % 64u) == 0u);

        assert(Cel.Session.attachRoot(&s, CEL_ID("StaticRoot"), SlabSmokeRoot, NULL) == CEL_OK);
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_slabCapturedState != NULL && s_slabCapturedState->count == 42);
        assert(Cel.Session.activeGroupCount(&s) == 9u);

        cel_mutate(s_slabCapturedState) {
            this->count = 99;
        }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(s_slabCapturedState->count == 99);

        Cel.Session.drop(&s);
        assert(s.magic == 0u);
    }
    assert(s_slabAutoDetachCount == 2);
}

static void TestExplicitCelMemBackedSession(void) {
    cel_auto CelMem backing = CelMemory.createWithMax(CEL_KB(128));
    assert(backing.magic == CEL_MEM_MAGIC);

    s_slabAutoDetachCount = 0;
    {
        cel_auto CelSession s = {0};
        assert(Cel.Session.create(&s, .profile = CEL_PROFILE_MICRO_16K, .memory = &backing) == CEL_OK);
        assert(s.ownsMem == false);
        assert(backing.offset > 0u);

        assert(Cel.Session.attachRoot(&s, CEL_ID("MemBackedRoot"), SlabSmokeRoot, NULL) == CEL_OK);
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        assert(Cel.Session.activeGroupCount(&s) == 9u);
    }
    /* Session dropped at scope exit, firing LIFO detach without dropping caller's CelMem */
    assert(s_slabAutoDetachCount == 1);
    assert(backing.magic == CEL_MEM_MAGIC);

    CelMemory.clear(&backing);
    assert(backing.offset == 0u);
}

static int HelperCelAutoScope(bool earlyReturn) {
    cel_auto CelSession uninitializedSess = {0};
    cel_auto CelSession liveSess          = {0};
    (void)uninitializedSess;

    assert(Cel.Session.create(&liveSess, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    assert(Cel.Session.attachRoot(&liveSess, CEL_ID("AutoRoot"), SlabSmokeRoot, NULL) == CEL_OK);
    assert(Cel.Session.step(&liveSess, 16.0f) == CEL_OK);

    if (earlyReturn) {
        return 10;
    }
    return 20;
}

static void TestCelAutoSessionCleanup(void) {
    s_slabAutoDetachCount = 0;
    assert(HelperCelAutoScope(false) == 20);
    assert(s_slabAutoDetachCount == 1);

    assert(HelperCelAutoScope(true) == 10);
    assert(s_slabAutoDetachCount == 2);
}

static void TestSlabAndCapacityErrorDiagnostics(void) {
    CEL_ALIGN64 uint8_t smallBuf[CEL_KB(8)];
    CelSession          s = {0};

    /* 1. NULL outSession pointer */
    CelError.clear();
    assert(_CelSessionCreateDefault(NULL) == CEL_ERR_INVALID_ARG);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);

    /* 2. Misaligned caller slab pointer */
    CelError.clear();
    assert(Cel.Session.create(&s, .slab = smallBuf + 8u, .slabBytes = CEL_KB(4)) == CEL_ERR_INVALID_ARG);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);
    assert(s.magic == 0u);

    /* 3. Undersized caller slab (< 4 KiB minimum) */
    CelError.clear();
    assert(Cel.Session.create(&s, .slab = smallBuf, .slabBytes = 2048u) == CEL_ERR_INVALID_ARG);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);

    /* 4. Uninitialized explicit CelMem rejected */
    CelMem badMem = {0};
    CelError.clear();
    assert(Cel.Session.create(&s, .memory = &badMem) == CEL_ERR_INVALID_ARG);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);

    /* 5. Insufficient slab bytes for requested table overrides -> CEL_ERR_OUT_OF_MEMORY */
    CelError.clear();
    assert(Cel.Session.create(
               &s,
               .slab      = smallBuf,
               .slabBytes = sizeof(smallBuf),
               .maxGroups = 1024u) == CEL_ERR_OUT_OF_MEMORY);
    assert(CelError.code() == CEL_ERR_OUT_OF_MEMORY);
    assert(s.magic == 0u);

    /* 6. Runtime group capacity overflow reports CEL_ERR_CAPACITY on EVERY overflow (no latch) */
    assert(Cel.Session.create(
               &s,
               .slab      = smallBuf,
               .slabBytes = sizeof(smallBuf),
               .maxGroups = 8u) == CEL_OK);
    assert(s.maxGroups == 8u);
    assert(Cel.Session.attachRoot(&s, CEL_ID("OverflowRoot"), SlabOverflowRoot, NULL) == CEL_OK);

    CelError.clear();
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(CelError.code() == CEL_ERR_CAPACITY);
    assert(Cel.Session.activeGroupCount(&s) == 8u);

    CelError.clear();
    Cel.Session.invalidateAll(&s);
    assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
    assert(CelError.code() == CEL_ERR_CAPACITY);

    Cel.Session.drop(&s);
}

static const TestCase s_slabTests[] = {
    { "TestDefaultSlab", "Stack-safe <= 4 KiB CelSession default creation and 64-byte alignment", TestDefaultSlab },
    { "TestCanonicalCapacityProfiles", "Canonical MICRO_16K, TUI_256K, APP_1M, and GAME_8M profile tiers", TestCanonicalCapacityProfiles },
    { "TestZeroHeapStaticByteArraySlab", "Zero-heap caller static byte-array slab mode and reuse", TestZeroHeapStaticByteArraySlab },
    { "TestExplicitCelMemBackedSession", "Explicit caller-owned CelMem backing without transferring ownership", TestExplicitCelMemBackedSession },
    { "TestCelAutoSessionCleanup", "Magic-tagged cel_auto CelSession LIFO drop on normal and early return", TestCelAutoSessionCleanup },
    { "TestSlabAndCapacityErrorDiagnostics", "Actionable CelError diagnostics on misaligned, undersized, OOM, and overflowed slabs", TestSlabAndCapacityErrorDiagnostics }
};

static const TestSuite s_slabSuite = {
    .name        = "slab",
    .description = "Stack-safe CelSession slab partitioning, CelProfile tiers, CelMem backing & OOM diagnostics",
    .tests       = s_slabTests,
    .testCount   = sizeof(s_slabTests) / sizeof(s_slabTests[0])
};

const TestSuite *GetSlabTestSuite(void) {
    return &s_slabSuite;
}
