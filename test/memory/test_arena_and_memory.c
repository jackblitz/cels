#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdint.h>
#include <string.h>

#include "cels/memory/memory.h"
#include "cli/test_cli.h"

const TestSuite *GetMemoryTestSuite(void);

static int HelperEarlyReturnFromCelArena(bool takeEarlyExit) {
    CelArena {
        uint64_t *const data = CelAllocArray(uint64_t, 128u);
        assert(data != NULL);
        data[0]   = 0x1122334455667788ULL;
        data[127] = 0x8877665544332211ULL;
        if (takeEarlyExit) {
            return 42;
        }
    }
    return 100;
}

typedef struct RetainedSummary {
    uint32_t sum;
    uint32_t count;
} RetainedSummary;

static CelResult BuildRetainedSummary(uint32_t n, RetainedSummary **outSummary, uint8_t **outScratchEscape) {
    CelArena {
        uint32_t *const tempValues = CelAllocArray(uint32_t, n);
        if (tempValues == NULL) {
            return CEL_ERR_OUT_OF_MEMORY;
        }
        *outScratchEscape = (uint8_t *)tempValues;

        uint32_t acc = 0u;
        for (uint32_t i = 0u; i < n; ++i) {
            tempValues[i] = i + 1u;
            acc += tempValues[i];
        }

        CelRetain {
            RetainedSummary *const res = CelAlloc(RetainedSummary);
            if (res == NULL) {
                return CEL_ERR_OUT_OF_MEMORY;
            }
            res->sum   = acc;
            res->count = n;
            *outSummary = res;
            return CEL_OK;
        }
    }
    return CEL_ERR_STATE;
}

static void TestCelMemLayoutVirtualCommitAndTrim(void) {
    assert(sizeof(CelMem) == 64u);
    assert(offsetof(CelMem, magic) == 0u);
    assert(offsetof(CelMem, mode) == 4u);

    /* Invalid creation and ambient allocation failure diagnostics */
    CelError.clear();
    const CelMem badZero = CelMemory.createWithMax(0u);
    assert(badZero.magic == 0u);
    assert(CelError.code() == CEL_ERR_INVALID_ARG);

    CelError.clear();
    assert(CelAlloc(uint64_t) == NULL);
    assert(CelError.code() == CEL_ERR_STATE);

    /* Virtual lazy 64 KiB page commit & > 1 MiB automatic trim on clear() */
    cel_auto CelMem mem = CelMemory.createWithMax(CEL_MB(4));
    assert(mem.magic == CEL_MEM_MAGIC);
    assert(mem.capacity == CEL_MB(4));
#if !defined(CELS_FREESTANDING)
    assert(mem.committed == 0u);
#endif

    uint8_t *const firstChunk = (uint8_t *)CelMemory.allocZeroed(&mem, 1024u);
    assert(firstChunk != NULL);
    assert((((uintptr_t)firstChunk) % 16u) == 0u);
#if !defined(CELS_FREESTANDING)
    assert(CelMemory.stats(&mem).committedBytes == CEL_KB(64));
#endif

    /* Allocate 2 MiB so committed exceeds the 1 MiB warm watermark */
    uint8_t *const bigChunk = (uint8_t *)CelMemory.allocAligned(&mem, CEL_MB(2), 64u);
    assert(bigChunk != NULL);
    assert((((uintptr_t)bigChunk) % 64u) == 0u);
    bigChunk[0]             = 0xABu;
    bigChunk[CEL_MB(2) - 1] = 0xCDu;
    assert(CelMemory.stats(&mem).committedBytes >= CEL_MB(2));

    CelMemory.clear(&mem);
    assert(CelMemory.stats(&mem).usedBytes == 0u);
#if !defined(CELS_FREESTANDING)
    assert(CelMemory.stats(&mem).committedBytes == CEL_MB(1));
#endif

    /* NULL and zeroed drop safety */
    CelMem uninit = { 0 };
    CelMemory.drop(NULL);
    CelMemory.drop(&uninit);
}

static void TestDualCelArenaEarlyReturnAndPoison(void) {
    assert(CelMemory.activeArena() == NULL);

    assert(HelperEarlyReturnFromCelArena(true) == 42);
    assert(CelMemory.activeArena() == NULL);

    assert(HelperEarlyReturnFromCelArena(false) == 100);
    assert(CelMemory.activeArena() == NULL);

    CelArena {
        CelMem *const outer = CelMemory.activeArena();
        assert(outer != NULL);
        assert(CelMemory.retainArena() == NULL);

        uint32_t *const outerVal = CelAlloc(uint32_t);
        assert(outerVal != NULL);
        *outerVal = 0xCAFEBABEu;

        uint8_t *innerEscaped = NULL;
        CelArena {
            CelMem *const inner = CelMemory.activeArena();
            assert(inner != NULL);
            assert(inner != outer); /* Dual scratch arenas never alias! */
            assert(CelMemory.retainArena() == outer);

            innerEscaped = CelAllocArray(uint8_t, 64u);
            assert(innerEscaped != NULL);
            memset(innerEscaped, 0x42, 64u);
        }

        /* Outer arena remains active and untouched; inner bytes are poisoned 0xDD in Debug */
        assert(CelMemory.activeArena() == outer);
        assert(*outerVal == 0xCAFEBABEu);
        assert(innerEscaped != NULL);
        if (_CelMemDebugPoisonActive()) {
            for (size_t i = 0u; i < 64u; ++i) {
                assert(innerEscaped[i] == 0xDDu);
            }
        }
    }

    assert(CelMemory.activeArena() == NULL);
}

static void TestCelRetainAndFailureWithoutParent(void) {
    /* Calling CelRetain with no enclosing parent arena must fail with CEL_ERR_STATE */
    CelError.clear();
    bool enteredInvalidRetain = false;
    CelRetain {
        enteredInvalidRetain = true;
    }
    assert(!enteredInvalidRetain);
    assert(CelError.code() == CEL_ERR_STATE);

    CelArena {
        RetainedSummary *summary      = NULL;
        uint8_t         *tempEscaped  = NULL;
        const CelResult  res          = BuildRetainedSummary(100u, &summary, &tempEscaped);
        assert(res == CEL_OK);
        assert(summary != NULL);
        assert(summary->count == 100u);
        assert(summary->sum == 5050u);

        /* Inner temporary buffer was rewound (and poisoned in Debug) while summary survived */
        assert(tempEscaped != NULL);
        if (_CelMemDebugPoisonActive()) {
            assert(tempEscaped[0] == 0xDDu);
        }
    }
}

static int HelperSlabEarlyReturn(void) {
    CelSlabArena(CEL_KB(4)) {
        uint64_t *const arr = CelAllocArray(uint64_t, 32u);
        assert(arr != NULL);
        assert((((uintptr_t)arr) % 16u) == 0u);
        arr[31] = 99u;
        return (int)arr[31];
    }
    return 0;
}

static void TestCelSlabArenaZeroSyscallAndBounds(void) {
    assert(HelperSlabEarlyReturn() == 99);
    assert(CelMemory.activeArena() == NULL);

    int breakSteps = 0;
    CelSlabArena(256u) {
        const CelMem *const slab = CelMemory.activeArena();
        assert(slab != NULL);
        assert(slab->mode == (uint32_t)CEL_MEM_SLAB);
        assert((((uintptr_t)slab->base) % 64u) == 0u);
        assert(slab->capacity == 256u);

        uint8_t *const ok = CelAllocArray(uint8_t, 128u);
        assert(ok != NULL);

        CelError.clear();
        uint8_t *const tooBig = CelAllocArray(uint8_t, 200u);
        assert(tooBig == NULL);
        assert(CelError.code() == CEL_ERR_OUT_OF_MEMORY);

        breakSteps = 1;
        break;
    }
    assert(breakSteps == 1);
    assert(CelMemory.activeArena() == NULL);
}

static const TestCase s_memoryTests[] = {
    { "TestCelMemLayoutVirtualCommitAndTrim", "64B CelMem layout, 64 KiB lazy virtual commit, and >1 MiB clear() trim", TestCelMemLayoutVirtualCommitAndTrim },
    { "TestDualCelArenaEarlyReturnAndPoison", "Dual alternating 64 MiB scratch arenas, early return, and 0xDD debug poison", TestDualCelArenaEarlyReturnAndPoison },
    { "TestCelRetainAndFailureWithoutParent", "Zero-copy surviving allocations via CelRetain and parentless error guard", TestCelRetainAndFailureWithoutParent },
    { "TestCelSlabArenaZeroSyscallAndBounds", "Single-line 64B-aligned C99 stack CelSlabArena, break/return, and OOM bounds", TestCelSlabArenaZeroSyscallAndBounds }
};

static const TestSuite s_memorySuite = {
    .name        = "memory",
    .description = "64B CelMem virtual/slab arenas, CelArena, CelRetain, CelSlabArena, and debug poisoning",
    .tests       = s_memoryTests,
    .testCount   = sizeof(s_memoryTests) / sizeof(s_memoryTests[0])
};

const TestSuite *GetMemoryTestSuite(void) {
    return &s_memorySuite;
}

#ifdef CELS_TEST_STANDALONE
int main(int argc, char **argv) {
    return TestCliRunSuite(GetMemoryTestSuite(), argc, argv);
}
#endif
