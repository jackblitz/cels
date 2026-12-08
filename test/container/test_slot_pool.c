#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include "cels/container/handle.h"
#include "cels/container/slot_pool.h"
#include "cli/test_cli.h"

const TestSuite *GetContainerTestSuite(void);

/* No trailing semicolon required under -Wpedantic / -Wextra-semi */
CEL_DEFINE_HANDLE(TextureHandle)

typedef struct TextureRecord {
    uint32_t width;
    uint32_t height;
    uint32_t mipLevels;
    uint32_t formatTag;
} TextureRecord;

static void TestHandleNullEqualityAndPack64(void) {
    const TextureHandle nullH = TextureHandle_null();
    assert(sizeof(TextureHandle) == 8u);
    assert(TextureHandle_isNull(nullH));
    assert(TextureHandle_isNull(CEL_LITERAL(TextureHandle, 5u, 0u)));
    assert(TextureHandle_isNull(CEL_LITERAL(TextureHandle, 0u, 5u)));

    const TextureHandle h1 = CEL_LITERAL(TextureHandle, 42u, 7u);
    const TextureHandle h2 = CEL_LITERAL(TextureHandle, 42u, 7u);
    const TextureHandle h3 = CEL_LITERAL(TextureHandle, 42u, 8u);
    assert(!TextureHandle_isNull(h1));
    assert(TextureHandle_equals(h1, h2));
    assert(!TextureHandle_equals(h1, h3));

    const uint64_t      packed   = TextureHandle_pack64(h1);
    const TextureHandle unpacked = TextureHandle_unpack64(packed);
    assert(TextureHandle_equals(h1, unpacked));

    const CelRawHandle raw = TextureHandle_toRaw(h1);
    assert(raw.id == 42u && raw.generation == 7u);
    assert(TextureHandle_equals(TextureHandle_fromRaw(raw), h1));
}

static void TestPoolAmbientArenaAndExplicitMem(void) {
    /* Passing NULL memory outside any CelArena must fail cleanly with CEL_ERR_STATE */
    CelSlotPool failPool;
    CelError.clear();
    assert(CelPoolInit(&failPool, NULL, TextureRecord, 8u) == CEL_ERR_STATE);
    assert(CelError.code() == CEL_ERR_STATE);

    /* Ambient CelArena-backed pool */
    CelArena {
        CelSlotPool pool;
        assert(CelPoolInit(&pool, NULL, TextureRecord, 16u) == CEL_OK);
        assert((((uintptr_t)pool.payloads) % 16u) == 0u);

        const TextureRecord initVal = { 1024u, 512u, 10u, 3u };
        const TextureHandle h = CelPoolAdd(&pool, TextureHandle, TextureRecord, &initVal);
        assert(!TextureHandle_isNull(h));
        assert(h.id == 1u && h.generation == 1u);
        assert(pool.liveCount == 1u);

        const TextureRecord *const ro = CelPoolGet(&pool, TextureHandle, TextureRecord, h);
        assert(ro != NULL && ro->width == 1024u && ro->height == 512u);

        TextureRecord *const mut = CelPoolGetMut(&pool, TextureHandle, TextureRecord, h);
        assert(mut != NULL);
        mut->mipLevels = 11u;
        assert(CelPoolGet(&pool, TextureHandle, TextureRecord, h)->mipLevels == 11u);

        /* NULL initialValue must zero-initialize the acquired slot */
        const TextureHandle hZero = CelPoolAdd(&pool, TextureHandle, TextureRecord, NULL);
        const TextureRecord *const z = CelPoolGet(&pool, TextureHandle, TextureRecord, hZero);
        assert(z != NULL && z->width == 0u && z->height == 0u && z->mipLevels == 0u);
    }

    /* Explicit cel_auto CelMem-backed pool */
    cel_auto CelMem mem = CelMemory.createWithMax(CEL_KB(64));
    CelSlotPool     persistentPool;
    assert(CelPoolInit(&persistentPool, &mem, TextureRecord, 4u) == CEL_OK);
    const TextureRecord rec = { 64u, 64u, 1u, 1u };
    const TextureHandle ph  = CelPoolAdd(&persistentPool, TextureHandle, TextureRecord, &rec);
    assert(CelPoolGet(&persistentPool, TextureHandle, TextureRecord, ph)->width == 64u);
}

static void TestGenerationBumpStaleRejectionAndFreeListReuse(void) {
    CelArena {
        CelSlotPool pool;
        assert(CelPoolInit(&pool, NULL, TextureRecord, 4u) == CEL_OK);

        const TextureRecord r1 = { 100u, 100u, 1u, 1u };
        const TextureRecord r2 = { 200u, 200u, 2u, 2u };
        const TextureRecord r3 = { 300u, 300u, 3u, 3u };

        const TextureHandle h1 = CelPoolAdd(&pool, TextureHandle, TextureRecord, &r1);
        const TextureHandle h2 = CelPoolAdd(&pool, TextureHandle, TextureRecord, &r2);
        const TextureHandle h3 = CelPoolAdd(&pool, TextureHandle, TextureRecord, &r3);
        assert(h1.id == 1u && h2.id == 2u && h3.id == 3u);
        assert(pool.liveCount == 3u);

        /* Free middle slot #2: payload zeroed, generation bumped to 2, stale lookups NULL */
        const uint8_t *const slot2Raw = pool.payloads + (size_t)pool.elemStride;
        assert(CelPoolFree(&pool, TextureHandle, h2) == CEL_OK);
        assert(pool.liveCount == 2u);
        for (uint32_t b = 0u; b < pool.elemStride; ++b) {
            assert(slot2Raw[b] == 0u);
        }
        assert(CelPoolGet(&pool, TextureHandle, TextureRecord, h2) == NULL);
        assert(CelPoolGetMut(&pool, TextureHandle, TextureRecord, h2) == NULL);

        /* Double-free of stale h2 must fail with CEL_ERR_NOT_FOUND */
        CelError.clear();
        assert(CelPoolFree(&pool, TextureHandle, h2) == CEL_ERR_NOT_FOUND);
        assert(CelError.code() == CEL_ERR_NOT_FOUND);

        /* Next add must reuse slot #2 from free list with generation == 2 */
        const TextureRecord r4    = { 400u, 400u, 4u, 4u };
        const TextureHandle h2New = CelPoolAdd(&pool, TextureHandle, TextureRecord, &r4);
        assert(h2New.id == 2u && h2New.generation == 2u);
        assert(pool.liveCount == 3u);

        /* Stale h2 (gen 1) must still return NULL and must NOT free live h2New (gen 2) */
        assert(CelPoolGet(&pool, TextureHandle, TextureRecord, h2) == NULL);
        assert(CelPoolFree(&pool, TextureHandle, h2) == CEL_ERR_NOT_FOUND);
        assert(CelPoolGet(&pool, TextureHandle, TextureRecord, h2New)->width == 400u);
    }
}

static void TestGenerationWraparoundCapacityAndClear(void) {
    CelArena {
        CelSlotPool pool;
        assert(CelPoolInit(&pool, NULL, TextureRecord, 2u) == CEL_OK);

        const TextureRecord rec = { 16u, 16u, 1u, 1u };
        const TextureHandle h1  = CelPoolAdd(&pool, TextureHandle, TextureRecord, &rec);
        const TextureHandle h2  = CelPoolAdd(&pool, TextureHandle, TextureRecord, &rec);
        assert(!TextureHandle_isNull(h1) && !TextureHandle_isNull(h2));

        /* Capacity exhaustion on 3rd add */
        CelError.clear();
        const TextureHandle hOverflow = CelPoolAdd(&pool, TextureHandle, TextureRecord, &rec);
        assert(TextureHandle_isNull(hOverflow));
        assert(CelError.code() == CEL_ERR_CAPACITY);

        /* Simulate generation == UINT32_MAX before release -> wraps to 1u, never 0u */
        pool.generations[0] = UINT32_MAX;
        const TextureHandle hMax = CEL_LITERAL(TextureHandle, 1u, UINT32_MAX);
        assert(CelPoolFree(&pool, TextureHandle, hMax) == CEL_OK);

        const TextureHandle hWrapped = CelPoolAdd(&pool, TextureHandle, TextureRecord, &rec);
        assert(hWrapped.id == 1u && hWrapped.generation == 1u);
        assert(!TextureHandle_isNull(hWrapped));

        /* Clear invalidates all pre-clear handles */
        _CelSlotPoolClear(&pool);
        assert(pool.liveCount == 0u);
        assert(CelPoolGet(&pool, TextureHandle, TextureRecord, hWrapped) == NULL);
        assert(CelPoolGet(&pool, TextureHandle, TextureRecord, h2) == NULL);

        const TextureHandle hAfterClear = CelPoolAdd(&pool, TextureHandle, TextureRecord, &rec);
        assert(hAfterClear.id == 1u && hAfterClear.generation == 2u);
    }
}

static const TestCase s_containerTests[] = {
    { "TestHandleNullEqualityAndPack64", "CEL_DEFINE_HANDLE strong handle null/equality/pack64 invariants", TestHandleNullEqualityAndPack64 },
    { "TestPoolAmbientArenaAndExplicitMem", "CelSlotPool initialization in CelArena vs explicit CelMem and const/mut lookup", TestPoolAmbientArenaAndExplicitMem },
    { "TestGenerationBumpStaleRejectionAndFreeListReuse", "ABA generation bump, payload zero-on-free, stale handle & double-free rejection", TestGenerationBumpStaleRejectionAndFreeListReuse },
    { "TestGenerationWraparoundCapacityAndClear", "UINT32_MAX -> 1u generation wraparound, capacity exhaustion, and pool clear()", TestGenerationWraparoundCapacityAndClear }
};

static const TestSuite s_containerSuite = {
    .name        = "container",
    .description = "Strong 64-bit generation-checked handles and O(1) inline-resolved CelSlotPool",
    .tests       = s_containerTests,
    .testCount   = sizeof(s_containerTests) / sizeof(s_containerTests[0])
};

const TestSuite *GetContainerTestSuite(void) {
    return &s_containerSuite;
}

#ifdef CELS_TEST_STANDALONE
int main(int argc, char **argv) {
    return TestCliRunSuite(GetContainerTestSuite(), argc, argv);
}
#endif
