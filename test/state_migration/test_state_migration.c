/**
 * @file test_state_migration.c
 * @brief In-memory session rebinding (invalidateAll), state introspection (visitStates),
 *        validated POD hydration (hydrateState), automatic CelSchema field migration
 *        (16B -> 32B growth, reordering, 32B -> 12B shrinkage, pointer-field reset),
 *        and custom Cel.Session.setMigrateHook verification.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"

/* V1: 16 bytes (nominal "PlayerHudState") */
typedef struct PlayerHudV1 {
    int32_t  hp;
    float    speed;
    uint32_t ammo;
    uint32_t _pad0;
} PlayerHudV1;
CEL_STATIC_ASSERT(sizeof(PlayerHudV1) == 16u, player_hud_v1_16b);

static const PlayerHudV1 k_playerV1Defaults = { 100, 5.0f, 30u, 0u };
static CelFieldDesc s_playerV1Fields[] = {
    CEL_FIELD_DESC(PlayerHudV1, hp,    int32_t,  CEL_FIELD_I32, CEL_FIELD_FLAG_NONE,   0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV1, speed, float,    CEL_FIELD_F32, CEL_FIELD_FLAG_FINITE, 0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV1, ammo,  uint32_t, CEL_FIELD_U32, CEL_FIELD_FLAG_NONE,   0.0, 0.0)
};
static CelStructSchema s_playerV1Schema = {
    "PlayerHudState", 0u, 0u, sizeof(PlayerHudV1), 4u, 3u, false, s_playerV1Fields, &k_playerV1Defaults
};

/* V2: 32 bytes (growth 16B -> 32B + field reordering + new fields + ammo removed) */
typedef struct PlayerHudV2 {
    double   stamina;   /* NEW field at offset 0 (default 90.0) */
    float    speed;     /* Reordered from offset 4 -> offset 8  */
    int32_t  shield;    /* NEW field at offset 12 (default 75)  */
    int32_t  hp;        /* Reordered from offset 0 -> offset 16 */
    uint32_t level;     /* NEW field at offset 20 (default 3u)  */
    uint32_t armor;     /* NEW field at offset 24 (default 50u) */
    bool     sprinting; /* NEW field at offset 28 (default true)*/
    uint8_t  _pad0[3];
} PlayerHudV2;
CEL_STATIC_ASSERT(sizeof(PlayerHudV2) == 32u, player_hud_v2_32b);

static const PlayerHudV2 k_playerV2Defaults = { 90.0, 5.0f, 75, 100, 3u, 50u, true, { 0u, 0u, 0u } };
static CelFieldDesc s_playerV2Fields[] = {
    CEL_FIELD_DESC(PlayerHudV2, stamina,   double,   CEL_FIELD_F64,  CEL_FIELD_FLAG_FINITE, 0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV2, speed,     float,    CEL_FIELD_F32,  CEL_FIELD_FLAG_FINITE, 0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV2, shield,    int32_t,  CEL_FIELD_I32,  CEL_FIELD_FLAG_NONE,   0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV2, hp,        int32_t,  CEL_FIELD_I32,  CEL_FIELD_FLAG_NONE,   0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV2, level,     uint32_t, CEL_FIELD_U32,  CEL_FIELD_FLAG_NONE,   0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV2, armor,     uint32_t, CEL_FIELD_U32,  CEL_FIELD_FLAG_NONE,   0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV2, sprinting, bool,     CEL_FIELD_BOOL, CEL_FIELD_FLAG_NONE,   0.0, 0.0)
};
static CelStructSchema s_playerV2Schema = {
    "PlayerHudState", 0u, 0u, sizeof(PlayerHudV2), 8u, 7u, false, s_playerV2Fields, &k_playerV2Defaults
};

/* V3: 12 bytes (shrinkage 32B -> 12B keeping hp, shield, speed) */
typedef struct PlayerHudV3 {
    int32_t hp;
    int32_t shield;
    float   speed;
} PlayerHudV3;
CEL_STATIC_ASSERT(sizeof(PlayerHudV3) == 12u, player_hud_v3_12b);

static const PlayerHudV3 k_playerV3Defaults = { 100, 50, 5.0f };
static CelFieldDesc s_playerV3Fields[] = {
    CEL_FIELD_DESC(PlayerHudV3, hp,     int32_t, CEL_FIELD_I32, CEL_FIELD_FLAG_NONE,   0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV3, shield, int32_t, CEL_FIELD_I32, CEL_FIELD_FLAG_NONE,   0.0, 0.0),
    CEL_FIELD_DESC(PlayerHudV3, speed,  float,   CEL_FIELD_F32, CEL_FIELD_FLAG_FINITE, 0.0, 0.0)
};
static CelStructSchema s_playerV3Schema = {
    "PlayerHudState", 0u, 0u, sizeof(PlayerHudV3), 4u, 3u, false, s_playerV3Fields, &k_playerV3Defaults
};

/* Pointer-bearing schemas ("BannerHud") verifying borrowed pointer reset on migration */
typedef struct BannerHudV1 { CelStr label; int32_t hits; int32_t _pad0; } BannerHudV1;
typedef struct BannerHudV2 { CelStr label; int32_t hits; int32_t badgeCount; int64_t revision; } BannerHudV2;

static const BannerHudV1 k_bannerV1Defaults = { { "V1_RODATA", 9u }, 1, 0 };
static CelFieldDesc s_bannerV1Fields[] = {
    CEL_FIELD_DESC(BannerHudV1, label, CelStr,  CEL_FIELD_STR, CEL_FIELD_FLAG_BORROWED_PTR, 0.0, 0.0),
    CEL_FIELD_DESC(BannerHudV1, hits,  int32_t, CEL_FIELD_I32, CEL_FIELD_FLAG_NONE,         0.0, 0.0)
};
static CelStructSchema s_bannerV1Schema = {
    "BannerHud", 0u, 0u, sizeof(BannerHudV1), 8u, 2u, true, s_bannerV1Fields, &k_bannerV1Defaults
};

static const BannerHudV2 k_bannerV2Defaults = { { "V2_SAFE_DEFAULT", 15u }, 1, 7, 42 };
static CelFieldDesc s_bannerV2Fields[] = {
    CEL_FIELD_DESC(BannerHudV2, label,      CelStr,  CEL_FIELD_STR, CEL_FIELD_FLAG_BORROWED_PTR, 0.0, 0.0),
    CEL_FIELD_DESC(BannerHudV2, hits,       int32_t, CEL_FIELD_I32, CEL_FIELD_FLAG_NONE,         0.0, 0.0),
    CEL_FIELD_DESC(BannerHudV2, badgeCount, int32_t, CEL_FIELD_I32, CEL_FIELD_FLAG_NONE,         0.0, 0.0),
    CEL_FIELD_DESC(BannerHudV2, revision,   int64_t, CEL_FIELD_I64, CEL_FIELD_FLAG_NONE,         0.0, 0.0)
};
static CelStructSchema s_bannerV2Schema = {
    "BannerHud", 0u, 0u, sizeof(BannerHudV2), 8u, 4u, true, s_bannerV2Fields, &k_bannerV2Defaults
};

static void EnsureMigrationSchemasInitialized(void) {
    if (s_playerV1Schema.typeId == 0u) { _CelSchemaInitLazy(&s_playerV1Schema, s_playerV1Fields); }
    if (s_playerV2Schema.typeId == 0u) { _CelSchemaInitLazy(&s_playerV2Schema, s_playerV2Fields); }
    if (s_playerV3Schema.typeId == 0u) { _CelSchemaInitLazy(&s_playerV3Schema, s_playerV3Fields); }
    if (s_bannerV1Schema.typeId == 0u) { _CelSchemaInitLazy(&s_bannerV1Schema, s_bannerV1Fields); }
    if (s_bannerV2Schema.typeId == 0u) { _CelSchemaInitLazy(&s_bannerV2Schema, s_bannerV2Fields); }
}

static int          s_attachCalls      = 0;
static int          s_detachV1Calls    = 0;
static int          s_detachV2Calls    = 0;
static int          s_childWatchRuns   = 0;
static int32_t      s_observedChildHp  = 0;
static PlayerHudV1 *s_liveV1           = NULL;
static PlayerHudV2 *s_liveV2           = NULL;
static PlayerHudV3 *s_liveV3           = NULL;
static BannerHudV1 *s_bannerV1         = NULL;
static BannerHudV2 *s_bannerV2         = NULL;
static int32_t     *s_siblingSlotA     = NULL;
static int32_t     *s_siblingSlotB     = NULL;

static void AttachOnceHook(void *inst, CelSession *s) { (void)inst; (void)s; s_attachCalls += 1; }
static void DetachHookV1(void *inst, CelSession *s)   { (void)inst; (void)s; s_detachV1Calls += 1; }
static void DetachHookV2(void *inst, CelSession *s)   { (void)inst; (void)s; s_detachV2Calls += 1; }

CelComposable(HudWatcherV1, const PlayerHudV1 *, st) {
    const PlayerHudV1 *w = (const PlayerHudV1 *)Cel.State.watch(st);
    assert(w == st);
    s_childWatchRuns += 1;
    s_observedChildHp = w->hp;
}

CelComposable(HudWatcherV2, const PlayerHudV2 *, st) {
    const PlayerHudV2 *w = (const PlayerHudV2 *)Cel.State.watch(st);
    assert(w == st);
    s_childWatchRuns += 1;
    s_observedChildHp = w->hp;
}

CelComposition(ReloadRootV1) {
    CelSession *sess = Cel.Session.current();
    s_siblingSlotA = cel_remember(int32_t, 111);
    s_liveV1 = (PlayerHudV1 *)CelStateResolveInstance(
        sess, CelSchema.typeId(&s_playerV1Schema), sizeof(PlayerHudV1),
        &k_playerV1Defaults, &s_playerV1Schema);
    s_bannerV1 = (BannerHudV1 *)CelStateResolveInstance(
        sess, CelSchema.typeId(&s_bannerV1Schema), sizeof(BannerHudV1),
        &k_bannerV1Defaults, &s_bannerV1Schema);
    s_siblingSlotB = cel_remember(int32_t, 222);
    CelSessionBindLifecycle(sess, (void *)(uintptr_t)1u, AttachOnceHook, NULL, DetachHookV1);
    HudWatcherV1(s_liveV1);
}

CelComposition(ReloadRootV2) {
    CelSession *sess = Cel.Session.current();
    s_siblingSlotA = cel_remember(int32_t, 111);
    s_liveV2 = (PlayerHudV2 *)CelStateResolveInstance(
        sess, CelSchema.typeId(&s_playerV2Schema), sizeof(PlayerHudV2),
        &k_playerV2Defaults, &s_playerV2Schema);
    s_bannerV2 = (BannerHudV2 *)CelStateResolveInstance(
        sess, CelSchema.typeId(&s_bannerV2Schema), sizeof(BannerHudV2),
        &k_bannerV2Defaults, &s_bannerV2Schema);
    s_siblingSlotB = cel_remember(int32_t, 222);
    CelSessionBindLifecycle(sess, (void *)(uintptr_t)1u, AttachOnceHook, NULL, DetachHookV2);
    HudWatcherV2(s_liveV2);
}

CelComposition(ReloadRootV3) {
    CelSession *sess = Cel.Session.current();
    s_siblingSlotA = cel_remember(int32_t, 111);
    s_liveV3 = (PlayerHudV3 *)CelStateResolveInstance(
        sess, CelSchema.typeId(&s_playerV3Schema), sizeof(PlayerHudV3),
        &k_playerV3Defaults, &s_playerV3Schema);
    s_bannerV2 = (BannerHudV2 *)CelStateResolveInstance(
        sess, CelSchema.typeId(&s_bannerV2Schema), sizeof(BannerHudV2),
        &k_bannerV2Defaults, &s_bannerV2Schema);
    s_siblingSlotB = cel_remember(int32_t, 222);
    CelSessionBindLifecycle(sess, (void *)(uintptr_t)1u, AttachOnceHook, NULL, DetachHookV2);
}

static void TestInvalidateAllLifecycleRefreshAndSchemaMigration(void) {
    EnsureMigrationSchemasInitialized();
    s_attachCalls = 0;
    s_detachV1Calls = 0;
    s_detachV2Calls = 0;
    s_childWatchRuns = 0;
    s_observedChildHp = 0;

    CelSession session = {0};
    assert(Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);

    const CelId rootKey = CEL_ID("GameRoot");
    assert(Cel.Session.attachRoot(&session, rootKey, ReloadRootV1, NULL) == CEL_OK);
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(s_attachCalls == 1 && s_childWatchRuns == 1 && s_observedChildHp == 100);

    int32_t *const pinnedA = s_siblingSlotA;
    int32_t *const pinnedB = s_siblingSlotB;
    *pinnedA = 777;
    *pinnedB = 888;

    PlayerHudV1 *const oldV1Ptr = s_liveV1;
    cel_mutate(s_liveV1)   { this->hp = 42; this->speed = 12.5f; this->ammo = 9u; }
    cel_mutate(s_bannerV1) { this->label = CelStr("UNLOADED_DANGEROUS_PTR"); this->hits = 64; }
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(s_liveV1->hp == 42 && s_observedChildHp == 42 && s_bannerV1->hits == 64);

    /* Reload V1 (16B) -> V2 (32B, reordered + added fields) + pointer-field reset */
    assert(Cel.Session.attachRoot(&session, rootKey, ReloadRootV2, NULL) == CEL_OK);
    Cel.Session.invalidateAll(&session);
    assert(Cel.Session.step(&session, 0.0f) == CEL_OK);

    assert(s_attachCalls == 1);
    assert(s_siblingSlotA == pinnedA && *s_siblingSlotA == 777);
    assert(s_siblingSlotB == pinnedB && *s_siblingSlotB == 888);
    assert(s_liveV2 != NULL && s_liveV2->hp == 42 && s_liveV2->speed == 12.5f);
    assert(s_liveV2->stamina == 90.0 && s_liveV2->shield == 75 && s_liveV2->level == 3u);
    assert(s_liveV2->armor == 50u && s_liveV2->sprinting == true);

    assert(s_bannerV2 != NULL && s_bannerV2->hits == 64 && s_bannerV2->badgeCount == 7);
    assert(CelString.equals(s_bannerV2->label, CelStr("V2_SAFE_DEFAULT")));

    CelError.clear();
    assert(CelStateMutateInstance(oldV1Ptr) == NULL);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);

    /* Shrinkage V2 (32B) -> V3 (12B) */
    cel_mutate(s_liveV2) { this->shield = 99; }
    assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
    assert(Cel.Session.attachRoot(&session, rootKey, ReloadRootV3, NULL) == CEL_OK);
    Cel.Session.invalidateAll(&session);
    assert(Cel.Session.step(&session, 0.0f) == CEL_OK);
    assert(s_liveV3 != NULL && s_liveV3->hp == 42 && s_liveV3->shield == 99 && s_liveV3->speed == 12.5f);

    Cel.Session.drop(&session);
    assert(s_detachV1Calls == 0 && s_detachV2Calls == 1);
}

static bool CustomUpgradeHook(const CelStateMigrateContext *ctx, void *userData) {
    if (!(*(const bool *)userData)) {
        return false;
    }
    if (ctx->typeId == CelSchema.typeId(&s_playerV2Schema)) {
        PlayerHudV2 *v2 = (PlayerHudV2 *)ctx->newBytes;
        assert(ctx->autoMigratedFieldCount == 2u);
        v2->hp    *= 2;
        v2->shield = 250;
    } else if (ctx->typeId == CelSchema.typeId(&s_bannerV2Schema)) {
        assert(ctx->autoMigratedFieldCount == 1u);
    }
    return true;
}

static void TestCustomMigrateHookTransformAndFallbackReset(void) {
    EnsureMigrationSchemasInitialized();
    const CelId rootKey = CEL_ID("MigrateHookRoot");

    for (int mode = 0; mode < 2; ++mode) {
        bool allow = (mode == 0);
        cel_auto CelSession s = {0};
        assert(Cel.Session.create(&s, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
        Cel.Session.setMigrateHook(&s, CustomUpgradeHook, &allow);
        assert(Cel.Session.attachRoot(&s, rootKey, ReloadRootV1, NULL) == CEL_OK);
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);
        cel_mutate(s_liveV1) { this->hp = 30; this->speed = 9.0f; }
        assert(Cel.Session.step(&s, 16.0f) == CEL_OK);

        assert(Cel.Session.attachRoot(&s, rootKey, ReloadRootV2, NULL) == CEL_OK);
        Cel.Session.invalidateAll(&s);
        assert(Cel.Session.step(&s, 0.0f) == CEL_OK);
        if (allow) {
            assert(s_liveV2->hp == 60 && s_liveV2->speed == 9.0f && s_liveV2->shield == 250);
        } else {
            assert(s_liveV2->hp == 100 && s_liveV2->speed == 5.0f && s_liveV2->shield == 75);
        }
    }
}

typedef struct SnapshotCapture {
    uint64_t    podPathKey;
    uint64_t    podTypeId;
    PlayerHudV1 podPayload;
    uint64_t    ptrPathKey;
    uint64_t    ptrTypeId;
    uint32_t    visitedCount;
} SnapshotCapture;

static bool SnapshotVisitor(const CelStateView *view, void *userData) {
    SnapshotCapture *cap = (SnapshotCapture *)userData;
    assert(view != NULL && view->data != NULL && view->schema != NULL);
    cap->visitedCount += 1u;
    if (view->typeId == CelSchema.typeId(&s_playerV1Schema)) {
        assert(view->size == sizeof(PlayerHudV1) && view->schema == &s_playerV1Schema);
        assert((view->flags & (uint32_t)CEL_STATE_FLAG_HAS_POINTERS) == 0u);
        cap->podPathKey = view->pathKey;
        cap->podTypeId  = view->typeId;
        memcpy(&cap->podPayload, view->data, sizeof(PlayerHudV1));
    } else if (view->typeId == CelSchema.typeId(&s_bannerV1Schema)) {
        assert((view->flags & (uint32_t)CEL_STATE_FLAG_HAS_POINTERS) != 0u);
        cap->ptrPathKey = view->pathKey;
        cap->ptrTypeId  = view->typeId;
    }
    return true;
}

static bool EarlyStopVisitor(const CelStateView *view, void *userData) {
    (void)view;
    *(uint32_t *)userData += 1u;
    return false;
}

static void TestVisitStatesHydrateStateAndRejections(void) {
    EnsureMigrationSchemasInitialized();
    cel_auto CelSession sessionA = {0};
    cel_auto CelSession sessionB = {0};
    assert(Cel.Session.create(&sessionA, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
    assert(Cel.Session.create(&sessionB, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);

    const CelId rootKey = CEL_ID("SnapshotRoot");
    assert(Cel.Session.attachRoot(&sessionA, rootKey, ReloadRootV1, NULL) == CEL_OK);
    assert(Cel.Session.attachRoot(&sessionB, rootKey, ReloadRootV1, NULL) == CEL_OK);
    assert(Cel.Session.step(&sessionB, 16.0f) == CEL_OK);
    assert(Cel.Session.step(&sessionA, 16.0f) == CEL_OK);

    cel_mutate(s_liveV1) { this->hp = 7; this->speed = 21.0f; this->ammo = 3u; }
    assert(Cel.Session.step(&sessionA, 16.0f) == CEL_OK);

    SnapshotCapture snap;
    memset(&snap, 0, sizeof(snap));
    assert(Cel.Session.visitStates(&sessionA, SnapshotVisitor, &snap) == 2u);
    assert(snap.visitedCount == 2u && snap.podPayload.hp == 7);

    uint32_t stopCount = 0u;
    assert(Cel.Session.visitStates(&sessionA, EarlyStopVisitor, &stopCount) == 1u && stopCount == 1u);

    s_childWatchRuns = 0;
    s_observedChildHp = 0;
    assert(Cel.Session.hydrateState(
               &sessionB, snap.podPathKey, snap.podTypeId,
               CelBytes(&snap.podPayload, sizeof(snap.podPayload))) == CEL_OK);
    assert(Cel.Session.step(&sessionB, 16.0f) == CEL_OK);
    assert(s_childWatchRuns == 1 && s_observedChildHp == 7);

    CelError.clear();
    assert(Cel.Session.hydrateState(
               &sessionB, 0xDEADBEEFCAFEBABEULL, snap.podTypeId,
               CelBytes(&snap.podPayload, sizeof(snap.podPayload))) == CEL_ERR_NOT_FOUND);
    assert(Cel.Session.hydrateState(
               &sessionB, snap.podPathKey, snap.podTypeId ^ 1ULL,
               CelBytes(&snap.podPayload, sizeof(snap.podPayload))) == CEL_ERR_SCHEMA_MISMATCH);
    assert(Cel.Session.hydrateState(
               &sessionB, snap.podPathKey, snap.podTypeId,
               CelBytes(&snap.podPayload, 4u)) == CEL_ERR_SCHEMA_MISMATCH);

    {
        PlayerHudV1 nanPayload = snap.podPayload;
        uint32_t    nanBits    = 0x7FC00001u;
        memcpy(&nanPayload.speed, &nanBits, sizeof(nanBits));
        assert(Cel.Session.hydrateState(
                   &sessionB, snap.podPathKey, snap.podTypeId,
                   CelBytes(&nanPayload, sizeof(nanPayload))) == CEL_ERR_SCHEMA);
    }
    {
        BannerHudV1 dummyBanner = k_bannerV1Defaults;
        assert(Cel.Session.hydrateState(
                   &sessionB, snap.ptrPathKey, snap.ptrTypeId,
                   CelBytes(&dummyBanner, sizeof(dummyBanner))) == CEL_ERR_UNSUPPORTED);
    }
}

static const TestCase s_stateMigrationTests[] = {
    { "TestInvalidateAllLifecycleRefreshAndSchemaMigration",
      "invalidateAll refreshes hooks without re-firing onAttach and migrates 16B->32B->12B + pointer reset",
      TestInvalidateAllLifecycleRefreshAndSchemaMigration },
    { "TestCustomMigrateHookTransformAndFallbackReset",
      "Cel.Session.setMigrateHook custom post-transform and false-return fallback reset",
      TestCustomMigrateHookTransformAndFallbackReset },
    { "TestVisitStatesHydrateStateAndRejections",
      "Cross-session visitStates -> hydrateState plus pathKey/typeId/size/NaN/pointer error rejections",
      TestVisitStatesHydrateStateAndRejections }
};

static const TestSuite s_stateMigrationSuite = {
    .name        = "state_migration",
    .description = "Pure in-memory session rebinding, state visitor, hydration & CelSchema field migration",
    .tests       = s_stateMigrationTests,
    .testCount   = sizeof(s_stateMigrationTests) / sizeof(s_stateMigrationTests[0])
};

const TestSuite *GetStateMigrationTestSuite(void) {
    return &s_stateMigrationSuite;
}
