#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "cels/text/slice.h"
#include "cels/text/format.h"
#include "cli/test_cli.h"

const TestSuite *GetTextTestSuite(void);

typedef CelBytes (*BytesProducerFn)(int tag);

static CelBytes DummyBytesProducer(int tag) {
    static const uint8_t s_raw[4] = { 10u, 20u, 30u, 40u };
    return (tag > 0) ? CelBytes(s_raw, sizeof(s_raw)) : CelBytes(NULL, 0u);
}

static void TestSlicesPredicatesAndDeclaratorPassthrough(void) {
    const CelStr lit = CelStr("cels-1.0.0");
    assert(lit.length == 10u);
    assert(!CelString.isEmpty(lit));
    assert(CelString.isEmpty(CelStr("")));
    assert(CelString.isEmpty(CelStrCstr(NULL)));

    const char rawBuf[8] = { 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H' }; /* No NUL! */
    const CelStr sub = CelStr(rawBuf + 2, 4u);
    assert(sub.length == 4u);
    assert(CelString.equals(sub, CelStr("CDEF")));
    assert(CelString.equalsIgnoreCase(sub, CelStr("cDeF")));
    assert(CelString.startsWith(lit, CelStr("cels-")));
    assert(CelString.endsWith(lit, CelStr("1.0.0")));
    assert(CelString.contains(lit, CelStr("-1.0")));
    assert(!CelString.contains(lit, CelStr("2.0")));

    const CelStr clamped = CelString.subslice(lit, 5u, 99u);
    assert(CelString.equals(clamped, CelStr("1.0.0")));
    assert(CelString.isEmpty(CelString.subslice(lit, 50u, 3u)));

    const CelStr trimmed = CelString.trim(CelStr("  \t\n hello world \r\n "));
    assert(CelString.equals(trimmed, CelStr("hello world")));

    char fmtCheck[32];
    (void)snprintf(fmtCheck, sizeof(fmtCheck), "[%.*s]", CEL_STR_FMT(sub));
    assert(strcmp(fmtCheck, "[CDEF]") == 0);

    /* Verify 1-arg CelBytes (*fn)(...) declarator passthrough */
    const BytesProducerFn fn = DummyBytesProducer;
    const CelBytes        b  = fn(1);
    assert(b.length == 4u && b.data[2] == 30u);
}

static void TestFnv1a64TestVectorsAndCelId(void) {
    assert(CelString.hash64("", 0u) == 0xcbf29ce484222325ULL);
    assert(CelString.hashStr(CelStr("")) == 0xcbf29ce484222325ULL);
    assert(CelString.hashStr(CelStr("a")) == 0xaf63dc4c8601ec8cULL);
    assert(CelString.hashStr(CelStr("foobar")) == 0x85944171f73967e8ULL);
    assert(CEL_ID("foobar") == 0x85944171f73967e8ULL);

    const uint8_t raw[6] = { 'f', 'o', 'o', 'b', 'a', 'r' };
    assert(CelString.hashBytes(CelBytes(raw, 6u)) == 0x85944171f73967e8ULL);
}

static void TestScratchRingWraparoundCapsAndRetention(void) {
    CelString.resetScratch();

    /* 16 concurrent ~4 KiB formatted strings must coexist without clobbering */
    CelStr live[16];
    char   fill[4000];
    memset(fill, 'a', sizeof(fill) - 1u);
    fill[sizeof(fill) - 1u] = '\0';

    for (uint32_t i = 0u; i < 16u; ++i) {
        live[i] = CelString.format("%02u:%s", i, fill);
        assert(live[i].data != NULL);
        assert(live[i].length == 3u + (sizeof(fill) - 1u));
    }
    for (uint32_t i = 0u; i < 16u; ++i) {
        char prefix[4];
        (void)snprintf(prefix, sizeof(prefix), "%02u:", i);
        assert(CelString.startsWith(live[i], CelStrCstr(prefix)));
    }

    /* Push > 512 KiB through the 256 KiB ring to verify clean wraparound */
    for (uint32_t step = 0u; step < 200u; ++step) {
        const CelStr s = CelString.format("tick_%u_%s", step, fill);
        assert(s.data != NULL && s.length > 4000u);
    }

    /* Single transient string > 16 KiB must fail cleanly with CEL_ERR_CAPACITY */
    char huge[17000];
    memset(huge, 'Z', sizeof(huge) - 1u);
    huge[sizeof(huge) - 1u] = '\0';
    CelError.clear();
    const CelStr rejected = CelString.format("%s", huge);
    assert(rejected.data == NULL && rejected.length == 0u);
    assert(CelError.code() == CEL_ERR_CAPACITY);

    /* formatTo inside CelArena handles > 16 KiB without limit, and retain/retainTo persist */
    CelStr retainedInOuter = CEL_LITERAL(CelStr, NULL, 0u);
    CelArena {
        const CelStr bigOk = CelString.formatTo(NULL, "%s", huge);
        assert(bigOk.length == sizeof(huge) - 1u);

        CelArena {
            const CelStr transient = CelString.format("port=%u", 8080u);
            CelRetain {
                retainedInOuter = CelString.retain(transient);
            }
        }
        assert(CelString.equals(retainedInOuter, CelStr("port=8080")));
        assert(retainedInOuter.data[retainedInOuter.length] == '\0');
    }

    /* Explicit retainTo(&mem, s) */
    cel_auto CelMem cacheMem = CelMemory.createWithMax(CEL_KB(64));
    const CelStr cached = CelString.retainTo(&cacheMem, CelStr("cached-asset"));
    assert(CelString.equals(cached, CelStr("cached-asset")));
    assert(cached.data[cached.length] == '\0');

    /* All-or-nothing formatInto */
    char smallBuf[8] = { 'K', 'E', 'E', 'P', '\0', 'X', 'X', 'X' };
    CelError.clear();
    assert(CelString.formatInto(smallBuf, sizeof(smallBuf), "12345678") == CEL_ERR_CAPACITY);
    assert(CelError.code() == CEL_ERR_CAPACITY);
    assert(smallBuf[0] == '\0');
    assert(CelString.formatInto(smallBuf, sizeof(smallBuf), "1234567") == CEL_OK);
    assert(strcmp(smallBuf, "1234567") == 0);

    /* ASan-safe toCstr on exact-bound non-NUL slice */
    const char unterminated[4] = { 'R', 'U', 'S', 'T' };
    const char *cstr = CelString.toCstr(CelStr(unterminated, 4u));
    assert(cstr != NULL && strcmp(cstr, "RUST") == 0);
}

static void TestRfc3629Utf8ValidationAndScanning(void) {
    /* "Aé日🚀" -> U+0041 (1B), U+00E9 (2B), U+65E5 (3B), U+1F680 (4B) */
    const uint8_t validMix[] = {
        0x41u,
        0xC3u, 0xA9u,
        0xE6u, 0x97u, 0xA5u,
        0xF0u, 0x9Fu, 0x9Au, 0x80u
    };
    const CelStr mix = CelStr((const char *)validMix, sizeof(validMix));
    assert(CelString.utf8Valid(mix));
    assert(CelString.utf8Count(mix) == 4u);

    size_t   off = 0u;
    uint32_t cp  = 0u;
    assert(CelString.utf8Next(mix, &off, &cp) && cp == 0x0041u && off == 1u);
    assert(CelString.utf8Next(mix, &off, &cp) && cp == 0x00E9u && off == 3u);
    assert(CelString.utf8Next(mix, &off, &cp) && cp == 0x65E5u && off == 6u);
    assert(CelString.utf8Next(mix, &off, &cp) && cp == 0x1F680u && off == 10u);
    assert(!CelString.utf8Next(mix, &off, &cp) && off == 10u);

    /* Reject RFC 3629 illegal sequences */
    const uint8_t overlong2[]  = { 0xC0u, 0xAFu };
    const uint8_t overlong3[]  = { 0xE0u, 0x80u, 0xAFu };
    const uint8_t overlong4[]  = { 0xF0u, 0x80u, 0x80u, 0xAFu };
    const uint8_t surrogate1[] = { 0xEDu, 0xA0u, 0x80u }; /* U+D800 */
    const uint8_t surrogate2[] = { 0xEDu, 0xBFu, 0xBFu }; /* U+DFFF */
    const uint8_t aboveMax[]   = { 0xF4u, 0x90u, 0x80u, 0x80u }; /* U+110000 */
    const uint8_t truncated[]  = { 0xE6u, 0x97u };
    const uint8_t loneCont[]   = { 0x41u, 0x80u, 0x42u };

    assert(!CelString.utf8Valid(CelStr((const char *)overlong2, sizeof(overlong2))));
    assert(!CelString.utf8Valid(CelStr((const char *)overlong3, sizeof(overlong3))));
    assert(!CelString.utf8Valid(CelStr((const char *)overlong4, sizeof(overlong4))));
    assert(!CelString.utf8Valid(CelStr((const char *)surrogate1, sizeof(surrogate1))));
    assert(!CelString.utf8Valid(CelStr((const char *)surrogate2, sizeof(surrogate2))));
    assert(!CelString.utf8Valid(CelStr((const char *)aboveMax, sizeof(aboveMax))));
    assert(!CelString.utf8Valid(CelStr((const char *)truncated, sizeof(truncated))));
    assert(!CelString.utf8Valid(CelStr((const char *)loneCont, sizeof(loneCont))));

    /* ioOffset must not advance past an invalid byte */
    size_t badOff = 0u;
    const CelStr loneSlice = CelStr((const char *)loneCont, sizeof(loneCont));
    assert(CelString.utf8Next(loneSlice, &badOff, &cp) && cp == 0x41u && badOff == 1u);
    assert(!CelString.utf8Next(loneSlice, &badOff, &cp) && badOff == 1u);
}

static const TestCase s_textTests[] = {
    { "TestSlicesPredicatesAndDeclaratorPassthrough", "CelStr/CelBytes O(1) literals, subslices, predicates, and CEL_STR_FMT", TestSlicesPredicatesAndDeclaratorPassthrough },
    { "TestFnv1a64TestVectorsAndCelId", "64-bit FNV-1a reference vectors and CEL_ID hashing", TestFnv1a64TestVectorsAndCelId },
    { "TestScratchRingWraparoundCapsAndRetention", "256 KiB TLS text ring wraparound, 16 KiB cap, formatInto, and retain/retainTo", TestScratchRingWraparoundCapsAndRetention },
    { "TestRfc3629Utf8ValidationAndScanning", "RFC 3629 UTF-8 codepoint iteration and overlong/surrogate/range rejection", TestRfc3629Utf8ValidationAndScanning }
};

static const TestSuite s_textSuite = {
    .name        = "text",
    .description = "Immutable CelStr/CelBytes slices, 256 KiB TLS scratch formatting, FNV-1a, and RFC 3629 UTF-8",
    .tests       = s_textTests,
    .testCount   = sizeof(s_textTests) / sizeof(s_textTests[0])
};

const TestSuite *GetTextTestSuite(void) {
    return &s_textSuite;
}

#ifdef CELS_TEST_STANDALONE
int main(int argc, char **argv) {
    return TestCliRunSuite(GetTextTestSuite(), argc, argv);
}
#endif
