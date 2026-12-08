/**
 * @file test_state_watch.c
 * @brief Pointer-validated Cel.State.watch ownership, boundary, off-thread,
 *        capacity, and unmount retirement regression checks (active in Release).
 */
#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

#ifdef cel_watch
#error "The retired cel_watch spelling must not be exposed"
#endif
#ifdef cel_watch_state
#error "The retired cel_watch_state spelling must not be exposed"
#endif

CelData(WatchSettings,
    (int32_t, value, 7)
);

static WatchSettings       *s_state              = NULL;
static const WatchSettings *s_foreignState       = NULL;
static CelSession          *s_foreignSessionPtr  = NULL;
static int                  s_pointerEvaluations = 0;
static int                  s_compositions       = 0;

static const WatchSettings *StateArgument(void) {
    ++s_pointerEvaluations;
    return s_state;
}

CelComposition(ForeignOwnerRoot) {
    s_foreignState = cel_state(WatchSettings, .value = 100);
    CHECK(s_foreignState != NULL);
}

CelComposition(WatchRoot) {
    ++s_compositions;
    s_state = cel_state(WatchSettings);
    CHECK(s_state != NULL);

    /* Single evaluation of watched pointer expression + idempotent duplicate watch */
    CHECK(Cel.State.watch(StateArgument()) == s_state);
    CHECK(Cel.State.watch(s_state) == s_state);
    CHECK(CelsApiV1()->State.watch(s_state) == s_state);

    /* 1. NULL pointer returns NULL quietly without subscribing */
    CelError.clear();
    CHECK(Cel.State.watch(NULL) == NULL);

    /* 2. Stack pointer rejected with CEL_ERR_INVALID_ARG (never dereferenced) */
    {
        const WatchSettings stackLocal = { 7 };
        CelError.clear();
        CHECK(Cel.State.watch(&stackLocal) == NULL);
        CHECK(CelError.code() == CEL_ERR_INVALID_ARG);
    }

    /* 3. Heap pointer rejected with CEL_ERR_INVALID_ARG */
    {
        WatchSettings *heapPtr = (WatchSettings *)malloc(sizeof(WatchSettings));
        CHECK(heapPtr != NULL);
        heapPtr->value = 77;
        CelError.clear();
        CHECK(Cel.State.watch(heapPtr) == NULL);
        CHECK(CelError.code() == CEL_ERR_INVALID_ARG);
        free(heapPtr);
    }

    /* 4. Foreign-session pointer & interior pointer rejected */
    CelError.clear();
    CHECK(Cel.State.watch(s_foreignState) == NULL);
    CHECK(CelError.code() == CEL_ERR_INVALID_ARG);

    CelError.clear();
    CHECK(CelStateWatchInstance(s_foreignSessionPtr, s_foreignState) == NULL);
    CHECK(CelError.code() == CEL_ERR_STATE);

    CelError.clear();
    CHECK(Cel.State.watch((const uint8_t *)s_state + 1u) == NULL);
    CHECK(CelError.code() == CEL_ERR_INVALID_ARG);

    /* 5. Locate active cell and verify backBuffer pointer is rejected */
    CelSession   *session = Cel.Session.current();
    CelStateCell *cell    = NULL;
    CHECK(session != NULL);
    for (uint32_t i = 0u; i < session->stateCellCount; ++i) {
        if (session->stateCells[i].frontBuffer == s_state) {
            cell = &session->stateCells[i];
            break;
        }
    }
    CHECK(cell != NULL && cell->watcherCount == 1u);

    CelError.clear();
    CHECK(Cel.State.watch(cell->backBuffer) == NULL);
    CHECK(CelError.code() == CEL_ERR_INVALID_ARG);

    /* 6. Exhausted CEL_MAX_WATCHERS capacity reports CEL_ERR_CAPACITY (zero fabricated success) */
    {
        uint64_t       savedKeys[CEL_MAX_WATCHERS];
        const uint16_t savedCount = cell->watcherCount;
        memcpy(savedKeys, cell->watcherKeys, sizeof(savedKeys));
        memset(cell->watcherKeys, 0, sizeof(cell->watcherKeys));
        cell->watcherCount = CEL_MAX_WATCHERS;

        CelError.clear();
        CHECK(Cel.State.watch(s_state) == NULL);
        CHECK(CelError.code() == CEL_ERR_CAPACITY);
        CHECK(cell->watcherCount == CEL_MAX_WATCHERS);

        memcpy(cell->watcherKeys, savedKeys, sizeof(savedKeys));
        cell->watcherCount = savedCount;
        CHECK(Cel.State.watch(s_state) == s_state);
    }

    /* 7. Retired storage is rejected by registry membership, not header probing */
    cell->inUse = false;
    CelError.clear();
    CHECK(Cel.State.watch(s_state) == NULL);
    CHECK(CelError.code() == CEL_ERR_INVALID_ARG);
    cell->inUse = true;
}

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
typedef struct OffThreadWatchProbeCtx {
    CelSession          *ownerSession;
    const WatchSettings *targetState;
    bool                 ambientRejected;
    bool                 explicitRejected;
} OffThreadWatchProbeCtx;

static void OffThreadWatchProbeFn(void *arg) {
    OffThreadWatchProbeCtx *ctx = (OffThreadWatchProbeCtx *)arg;
    CelError.clear();
    const void *r1 = Cel.State.watch(ctx->targetState);
    ctx->ambientRejected = (r1 == NULL && CelError.code() == CEL_ERR_STATE);

    CelError.clear();
    const void *r2 = CelStateWatchInstance(ctx->ownerSession, ctx->targetState);
    ctx->explicitRejected = (r2 == NULL && CelError.code() == CEL_ERR_STATE);
}
#endif

static void TestCheckedStateWatch(void) {
    /* Both sessions live directly on the C call stack (~5.6 KiB total, zero calloc) */
    cel_auto CelSession session        = {0};
    cel_auto CelSession foreignSession = {0};

    CHECK(Cel.Session.create(&foreignSession, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);
    CHECK(Cel.Session.attachRoot(&foreignSession, CEL_ID("ForeignRoot"), ForeignOwnerRoot, NULL) == CEL_OK);
    CHECK(Cel.Session.step(&foreignSession, 16.0f) == CEL_OK);
    CHECK(s_foreignState != NULL && s_foreignState->value == 100);
    s_foreignSessionPtr = &foreignSession;

    CHECK(Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    s_pointerEvaluations = 0;
    s_compositions       = 0;
    CHECK(Cel.Session.attachRoot(&session, CEL_ID("WatchRoot"), WatchRoot, NULL) == CEL_OK);
    CHECK(Cel.Session.step(&session, 16.0f) == CEL_OK);
    CHECK(s_pointerEvaluations == 1 && s_compositions == 1);
    CHECK(s_state != NULL && s_state->value == 7);

    /* Outside active composable render pass -> rejected with CEL_ERR_STATE */
    CelError.clear();
    CHECK(Cel.State.watch(s_state) == NULL);
    CHECK(CelError.code() == CEL_ERR_STATE);
    CelError.clear();
    CHECK(CelStateWatchInstance(&session, s_state) == NULL);
    CHECK(CelError.code() == CEL_ERR_STATE);

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    {
        OffThreadWatchProbeCtx probe = { &session, s_state, false, false };
        CelThread              worker = { {0} };
        CHECK(Cel.Thread.spawn(&worker, OffThreadWatchProbeFn, &probe) == CEL_OK);
        Cel.Thread.join(&worker);
        CHECK(probe.ambientRejected && probe.explicitRejected);
    }
#endif

    cel_mutate(s_state) {
        this->value = 9;
    }
    CHECK(Cel.Session.step(&session, 16.0f) == CEL_OK);
    CHECK(s_state->value == 9 && s_compositions == 2 && s_pointerEvaluations == 2);

    CHECK(Cel.Session.step(&session, 16.0f) == CEL_OK);
    CHECK(s_compositions == 2);

    s_state             = NULL;
    s_foreignState      = NULL;
    s_foreignSessionPtr = NULL;
}

static bool                 s_childMounted = true;
static bool                 s_checkRetired = false;
static const WatchSettings *s_retiredState = NULL;

CelComposable(RetiringChild) {
    s_retiredState = cel_state(WatchSettings, .value = 1);
    CHECK(Cel.State.watch(s_retiredState) == s_retiredState);
}

CelComposition(RetiringRoot) {
    if (s_childMounted) {
        cel_key(CEL_ID("RetiringChildBranch")) {
            RetiringChild();
        }
    } else if (s_checkRetired) {
        CelError.clear();
        CHECK(s_retiredState != NULL && Cel.State.watch(s_retiredState) == NULL);
        CHECK(CelError.code() == CEL_ERR_INVALID_ARG);
    }
}

static void TestWatchAfterUnmount(void) {
    cel_auto CelSession session = {0};
    CHECK(Cel.Session.create(&session, .profile = CEL_PROFILE_MICRO_16K) == CEL_OK);

    s_childMounted = true;
    s_checkRetired = false;
    s_retiredState = NULL;

    const CelId rootKey = CEL_ID("RetiringRoot");
    CHECK(Cel.Session.attachRoot(&session, rootKey, RetiringRoot, NULL) == CEL_OK);
    CHECK(Cel.Session.step(&session, 16.0f) == CEL_OK);
    CHECK(s_retiredState != NULL);

    s_childMounted = false;
    Cel.Session.invalidateKey(&session, rootKey);
    CHECK(Cel.Session.step(&session, 16.0f) == CEL_OK);

    s_checkRetired = true;
    Cel.Session.invalidateKey(&session, rootKey);
    CHECK(Cel.Session.step(&session, 16.0f) == CEL_OK);

    for (uint32_t i = 0u; i < session.stateCellCount; ++i) {
        if (session.stateCells[i].frontBuffer == s_retiredState) {
            CHECK(!session.stateCells[i].inUse);
            CHECK(session.stateCells[i].watcherCount == 0u);
        }
    }
    s_retiredState = NULL;
}

int main(void) {
    CHECK(Cel.abiVersion == 1u && Cel.structSize == sizeof(CelsApi));
    CHECK(CelsApiV1() == CelsApiV1());
    CHECK(CelApiV1() == CelsApiV1());
    CHECK(strcmp(CelsGetVersionString(), "1.0.0") == 0);
    CHECK(CelsGetVersionCode() == 0x01000000u);

    TestCheckedStateWatch();
    TestWatchAfterUnmount();
    puts("Checked pointer Cel.State.watch safety suite passed.");

    if (TestCliRunSuite(GetStateLifetimeTestSuite(), 0, NULL) != 0) {
        return 1;
    }
    return TestCliRunSuite(GetStateHoistingTestSuite(), 0, NULL);
}
