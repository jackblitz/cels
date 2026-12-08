#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include "cels/container/handle.h"
#include "cels/data/schema.h"
#include "cels/data/data_macros.h"
#include "cels/memory/memory.h"
#include "cels/text/format.h"
#include "cli/test_cli.h"

const TestSuite *GetDataTestSuite(void);

typedef struct CustomPair {
    int32_t a;
    int32_t b;
} CustomPair;

/* 0-field trigger CelData */
CelData(ResetTriggerSignal);

/* Rich multi-type CelData including custom structs and raw pointers */
CelData(AllTypesRecord,
    (int32_t,      i32Val,   -42),
    (uint32_t,     u32Val,   8080u),
    (int64_t,      i64Val,   -9000LL),
    (uint64_t,     u64Val,   123456789ULL),
    (size_t,       szVal,    64u),
    (float,        f32Val,   0.75f),
    (double,       f64Val,   3.125),
    (bool,         flagVal,  true),
    (CelStr,       strVal,   { "127.0.0.1", 9u }),
    (CelBytes,     bytesVal, { NULL, 0u }),
    (CelRawHandle, hdlVal,   { 3u, 1u }),
    (CustomPair,   pairVal,  { 10, 20 }),
    (const char *, cstrPtr,  "default_tag"),
    (int *,        intPtr,   NULL),
    (CustomPair *, pairPtr,  NULL)
);

/* Deliberately padded struct to verify deterministic padding zeroing */
CelData(PaddedAudioConfig,
    (bool,     enabled, true),
    (uint32_t, rateHz,  48000u),
    (bool,     stereo,  true),
    (float,    gain,    0.85f)
);

/* 2-arg X-macro table CelData */
#define WINDOW_SPEC_FIELDS(X) \
    X(uint32_t, width,  1920u) \
    X(uint32_t, height, 1080u) \
    X(bool,     vsync,  true)

CelData(WindowSpec, WINDOW_SPEC_FIELDS);

/* 64-field maximum arity CelData */
CelData(Max64Record,
    (int32_t, f01, 1),  (int32_t, f02, 2),  (int32_t, f03, 3),  (int32_t, f04, 4),
    (int32_t, f05, 5),  (int32_t, f06, 6),  (int32_t, f07, 7),  (int32_t, f08, 8),
    (int32_t, f09, 9),  (int32_t, f10, 10), (int32_t, f11, 11), (int32_t, f12, 12),
    (int32_t, f13, 13), (int32_t, f14, 14), (int32_t, f15, 15), (int32_t, f16, 16),
    (int32_t, f17, 17), (int32_t, f18, 18), (int32_t, f19, 19), (int32_t, f20, 20),
    (int32_t, f21, 21), (int32_t, f22, 22), (int32_t, f23, 23), (int32_t, f24, 24),
    (int32_t, f25, 25), (int32_t, f26, 26), (int32_t, f27, 27), (int32_t, f28, 28),
    (int32_t, f29, 29), (int32_t, f30, 30), (int32_t, f31, 31), (int32_t, f32, 32),
    (int32_t, f33, 33), (int32_t, f34, 34), (int32_t, f35, 35), (int32_t, f36, 36),
    (int32_t, f37, 37), (int32_t, f38, 38), (int32_t, f39, 39), (int32_t, f40, 40),
    (int32_t, f41, 41), (int32_t, f42, 42), (int32_t, f43, 43), (int32_t, f44, 44),
    (int32_t, f45, 45), (int32_t, f46, 46), (int32_t, f47, 47), (int32_t, f48, 48),
    (int32_t, f49, 49), (int32_t, f50, 50), (int32_t, f51, 51), (int32_t, f52, 52),
    (int32_t, f53, 53), (int32_t, f54, 54), (int32_t, f55, 55), (int32_t, f56, 56),
    (int32_t, f57, 57), (int32_t, f58, 58), (int32_t, f59, 59), (int32_t, f60, 60),
    (int32_t, f61, 61), (int32_t, f62, 62), (int32_t, f63, 63), (int32_t, f64, 64)
);

/* Migration evolution versions: v1 -> v2 (reordered + grown + shrunk + type-changed + pointer skipped) */
CelData(PlayerStateV1,
    (int32_t,      hp,       100),
    (float,        speed,    5.0f),
    (uint32_t,     ammo,     30u),
    (int32_t,      legacyXp, 999),
    (const char *, badgePtr, "old_unloaded_rodata"),
    (CelStr,       title,    { "old_slice", 9u })
);

CelData(PlayerStateV2,
    (float,        speed,    7.5f),        /* Reordered from offset 4 to 0 -> migrated! */
    (int32_t,      armor,    50),          /* Newly added -> keeps default 50!          */
    (int32_t,      hp,       120),         /* Reordered -> migrated!                    */
    (float,        ammo,     1.0f),        /* Type changed uint32_t -> float: skipped!  */
    (const char *, badgePtr, "safe_new"),  /* Pointer field: MUST NOT copy old pointer! */
    (CelStr,       title,    { "fresh", 5u })
);

typedef enum DemoQuality {
    DEMO_QUALITY_LOW  = 0,
    DEMO_QUALITY_HIGH = 1
} DemoQuality;

CEL_ENUM_SCHEMA(DemoQuality,
    { "DEMO_QUALITY_LOW",  DEMO_QUALITY_LOW },
    { "DEMO_QUALITY_HIGH", DEMO_QUALITY_HIGH }
);

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static void DirtyStackFrame(void) {
    volatile uint8_t trash[512];
    for (size_t i = 0u; i < sizeof(trash); ++i) {
        trash[i] = 0xAAu;
    }
    (void)trash;
}

static void TestZeroFieldAndAllTypesClassification(void) {
    const ResetTriggerSignal trig = CelInit(ResetTriggerSignal);
    assert(trig._cel_empty == 0u);
    const CelStructSchema *const trigSchema = cel_schema(ResetTriggerSignal);
    assert(trigSchema->fieldCount == 0u);
    assert(trigSchema->typeId != 0u);
    assert(trigSchema->layoutHash != 0u);
    assert(!trigSchema->hasPointerFields);
    assert(CelSchema.validate(trigSchema) == CEL_OK);

    const CelStructSchema *const s = cel_schema(AllTypesRecord);
    assert(CelSchema.validate(s) == CEL_OK);
    assert(s->fieldCount == 15u);
    assert(s->hasPointerFields == true);
    assert(CelSchema.hasPointerFields(s) == true);

    assert(CelSchema.findField(s, CelStr("i32Val"))->kind == CEL_FIELD_I32);
    assert(CelSchema.findField(s, CelStr("u32Val"))->kind == CEL_FIELD_U32);
    assert(CelSchema.findField(s, CelStr("i64Val"))->kind == CEL_FIELD_I64);
    assert(CelSchema.findField(s, CelStr("u64Val"))->kind == CEL_FIELD_U64);
    assert(CelSchema.findField(s, CelStr("f32Val"))->kind == CEL_FIELD_F32);
    assert(CelSchema.findField(s, CelStr("f64Val"))->kind == CEL_FIELD_F64);
    assert(CelSchema.findField(s, CelStr("flagVal"))->kind == CEL_FIELD_BOOL);
    assert(CelSchema.findField(s, CelStr("strVal"))->kind == CEL_FIELD_STR);
    assert(CelSchema.findField(s, CelStr("bytesVal"))->kind == CEL_FIELD_BYTES);
    assert(CelSchema.findField(s, CelStr("hdlVal"))->kind == CEL_FIELD_HANDLE);
    assert(CelSchema.findField(s, CelStr("pairVal"))->kind == CEL_FIELD_OPAQUE);
    assert(CelSchema.findField(s, CelStr("cstrPtr"))->kind == CEL_FIELD_PTR);
    assert(CelSchema.findField(s, CelStr("intPtr"))->kind == CEL_FIELD_PTR);
    assert(CelSchema.findField(s, CelStr("pairPtr"))->kind == CEL_FIELD_PTR);

    int localNum = 77;
    const AllTypesRecord rec = CelInit(AllTypesRecord,
        .u32Val  = 0u,
        .f32Val  = 0.0f,
        .flagVal = false,
        .intPtr  = &localNum
    );
    assert(rec.i32Val == -42);
    assert(rec.u32Val == 0u);
    assert(rec.f32Val == 0.0f);
    assert(rec.flagVal == false);
    assert(rec.pairVal.a == 10 && rec.pairVal.b == 20);
    assert(rec.intPtr == &localNum && *rec.intPtr == 77);
    assert(CelString.equals(rec.strVal, CelStr("127.0.0.1")));
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static void VerifyPaddingOnDirtyFrame(void) {
    const PaddedAudioConfig d1 = CelInit(PaddedAudioConfig);
    const PaddedAudioConfig d2 = CelInit(PaddedAudioConfig);
    assert(memcmp(&d1, &d2, sizeof(PaddedAudioConfig)) == 0);

    uint8_t dRaw[sizeof(PaddedAudioConfig)];
    memcpy(dRaw, &d1, sizeof(dRaw));
    assert(dRaw[1] == 0u && dRaw[2] == 0u && dRaw[3] == 0u);
    assert(dRaw[9] == 0u && dRaw[10] == 0u && dRaw[11] == 0u);

    const PaddedAudioConfig z1 = CelInit(PaddedAudioConfig, .enabled = false, .rateHz = 0u, .gain = 0.0f);
    assert(z1.enabled == false);
    assert(z1.rateHz == 0u);
    assert(z1.stereo == true); /* Omitted field keeps true default! */
    assert(z1.gain == 0.0f);

    /* Inspect raw padding bytes between enabled (offset 0) and rateHz (offset 4) */
    uint8_t raw[sizeof(PaddedAudioConfig)];
    memcpy(raw, &z1, sizeof(raw));
    assert(raw[1] == 0u && raw[2] == 0u && raw[3] == 0u);
    assert(raw[9] == 0u && raw[10] == 0u && raw[11] == 0u);
}

static void TestZeroSafeCelInitAndPaddingBytesZeroed(void) {
    DirtyStackFrame();
    VerifyPaddingOnDirtyFrame();
}

static void Test64FieldScaleXMacroAndCatalogs(void) {
    const CelStructSchema *const s64 = cel_schema(Max64Record);
    assert(s64->fieldCount == 64u);
    assert(CelSchema.validate(s64) == CEL_OK);

    const Max64Record m = CelInit(Max64Record, .f01 = 0, .f64 = -64);
    assert(m.f01 == 0);
    assert(m.f32 == 32);
    assert(m.f64 == -64);

    const WindowSpec ws = CelInit(WindowSpec, .vsync = false);
    assert(ws.width == 1920u && ws.height == 1080u && ws.vsync == false);
    assert(!cel_schema(WindowSpec)->hasPointerFields);

    assert(CelSchema.registerStruct(cel_schema(WindowSpec)) == CEL_OK);
    assert(CelSchema.registerStruct(cel_schema(WindowSpec)) == CEL_OK); /* Idempotent */
    assert(CelSchema.lookupStruct(CelStr("WindowSpec")) == cel_schema(WindowSpec));

    assert(CelSchema.registerEnum(CelGetEnumSchema_DemoQuality()) == CEL_OK);
    assert(CelSchema.lookupEnum(CelStr("DemoQuality")) == CelGetEnumSchema_DemoQuality());
}

static void TestDiffFieldsTransactionalPatchAndMigration(void) {
    const CelStructSchema  *const schema = cel_schema(PaddedAudioConfig);
    const PaddedAudioConfig       base   = CelInit(PaddedAudioConfig);
    const PaddedAudioConfig       edited = CelInit(PaddedAudioConfig, .rateHz = 96000u, .gain = 0.25f);

    CelArena {
        CelSchemaFieldPatch *patches = NULL;
        size_t               count   = 0u;
        assert(CelSchema.diffFields(schema, &base, &edited, &patches, &count) == CEL_OK);
        assert(count == 2u && patches != NULL);

        PaddedAudioConfig target = base;
        assert(CelSchema.applyPatch(schema, &target, sizeof(target), patches, count) == CEL_OK);
        assert(target.rateHz == 96000u && target.gain == 0.25f && target.enabled == true);

        /* Transactional rollback: patch #0 mutates rateHz, patch #1 injects NaN into gain */
        const uint32_t newRate = 44100u;
        const uint32_t nanBits = 0x7FC00001u;
        float          nanVal  = 0.0f;
        memcpy(&nanVal, &nanBits, sizeof(nanVal));

        const CelSchemaFieldPatch badBatch[2] = {
            { CelSchema.fieldId(schema, CelSchema.findField(schema, CelStr("rateHz"))), &newRate, sizeof(newRate) },
            { CelSchema.fieldId(schema, CelSchema.findField(schema, CelStr("gain"))),   &nanVal,  sizeof(nanVal) }
        };

        const PaddedAudioConfig snapshotBefore = target;
        CelError.clear();
        assert(CelSchema.applyPatch(schema, &target, sizeof(target), badBatch, 2u) == CEL_ERR_SCHEMA);
        assert(CelError.code() == CEL_ERR_SCHEMA);
        assert(memcmp(&target, &snapshotBefore, sizeof(target)) == 0); /* 0 bytes modified! */
    }

    /* Field migration across reorder, growth, shrink, type change, and pointer skip */
    const CelStructSchema *const s1 = cel_schema(PlayerStateV1);
    const CelStructSchema *const s2 = cel_schema(PlayerStateV2);
    assert(s1->layoutHash != s2->layoutHash);

    const PlayerStateV1 oldState = CelInit(PlayerStateV1,
        .hp       = 37,
        .speed    = 12.25f,
        .ammo     = 99u,
        .legacyXp = 5000,
        .badgePtr = "dangling_old_module_ptr",
        .title    = CelStr("dangling_slice")
    );
    PlayerStateV2 newState = CelInit(PlayerStateV2);

    const uint32_t migrated = CelSchema.migrateFields(s1, &oldState, s2, &newState);
    assert(migrated == 2u);            /* Only hp and speed match by (name, kind, size) and are POD! */
    assert(newState.hp == 37);         /* Migrated across offset change */
    assert(newState.speed == 12.25f);  /* Migrated across offset change */
    assert(newState.armor == 50);      /* New field preserved default */
    assert(newState.ammo == 1.0f);     /* Type-changed field preserved new default */
    assert(strcmp(newState.badgePtr, "safe_new") == 0); /* Pointer field skipped! */
    assert(CelString.equals(newState.title, CelStr("fresh"))); /* Slice pointer skipped! */
}

static const TestCase s_dataTests[] = {
    { "TestZeroFieldAndAllTypesClassification", "0-field trigger CelData and pure-C99 primitive/slice/struct/pointer classification", TestZeroFieldAndAllTypesClassification },
    { "TestZeroSafeCelInitAndPaddingBytesZeroed", "Zero-preserving CelInit overrides and dirty-stack padding zeroing", TestZeroSafeCelInitAndPaddingBytesZeroed },
    { "Test64FieldScaleXMacroAndCatalogs", "64-field CelData arity scale, X-macro tables, and struct/enum catalogs", Test64FieldScaleXMacroAndCatalogs },
    { "TestDiffFieldsTransactionalPatchAndMigration", "CelSchema diffFields, atomic applyPatch rollback, and pointer-safe migrateFields", TestDiffFieldsTransactionalPatchAndMigration }
};

static const TestSuite s_dataSuite = {
    .name        = "data",
    .description = "CelData struct/schema generator, zero-safe padding-clean CelInit, and CelSchema reflection",
    .tests       = s_dataTests,
    .testCount   = sizeof(s_dataTests) / sizeof(s_dataTests[0])
};

const TestSuite *GetDataTestSuite(void) {
    return &s_dataSuite;
}

#ifdef CELS_TEST_STANDALONE
int main(int argc, char **argv) {
    return TestCliRunSuite(GetDataTestSuite(), argc, argv);
}
#endif
