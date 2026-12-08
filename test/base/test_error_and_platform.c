#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdarg.h>
#include <string.h>

#include "cels/version.h"
#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cli/test_cli.h"

const TestSuite *GetBaseTestSuite(void);

typedef struct BaseKwargsProbe {
    int32_t  width;
    int32_t  height;
    bool     fullscreen;
    uint32_t msaaSamples;
} BaseKwargsProbe;

#define MakeProbe(...) \
    CEL_OVERRIDE_INIT(BaseKwargsProbe, .width = 1280, .height = 720, .fullscreen = true, .msaaSamples = 4u, __VA_ARGS__)

#define MOCK_SESSION_MAGIC 0x53455353u
#define MOCK_ENGINE_MAGIC  0x454E4731u

typedef struct MockAutoSession {
    uint32_t magic;
    int     *dropCounter;
} MockAutoSession;

typedef struct MockAutoEngine {
    uint32_t magic;
    int     *dropCounter;
} MockAutoEngine;

static void MockSessionDrop(void *ptr) {
    MockAutoSession *const s = (MockAutoSession *)ptr;
    if (s != NULL && s->magic == MOCK_SESSION_MAGIC) {
        if (s->dropCounter != NULL) {
            *(s->dropCounter) += 1;
        }
        s->magic = 0u;
    }
}

static void MockEngineDrop(void *ptr) {
    MockAutoEngine *const e = (MockAutoEngine *)ptr;
    if (e != NULL && e->magic == MOCK_ENGINE_MAGIC) {
        if (e->dropCounter != NULL) {
            *(e->dropCounter) += 10;
        }
        e->magic = 0u;
    }
}

static int RunMockAutoScope(int *counter, bool earlyReturn) {
    cel_auto MockAutoSession sZero = { 0u, counter };
    cel_auto MockAutoSession sLive = { MOCK_SESSION_MAGIC, counter };
    cel_auto MockAutoEngine  eLive = { MOCK_ENGINE_MAGIC, counter };
    (void)sZero;
    (void)sLive;
    (void)eLive;
    if (earlyReturn) {
        return 7;
    }
    return 9;
}

static CelResult HelperReportViaVaList(CelResult code, const char *fmt, ...) CEL_PRINTF_FMT(2, 3);
static CelResult HelperReportViaVaList(CelResult code, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const CelResult r = CelError.reportV(code, "test.valist", cel_source_here(), fmt, args);
    va_end(args);
    return r;
}

static void TestVersionConstants(void) {
    assert(CELS_VERSION_MAJOR == 1);
    assert(CELS_VERSION_MINOR == 0);
    assert(CELS_VERSION_PATCH == 0);
    assert(CELS_VERSION_HEX == 0x01000000u);
    assert(CELS_VERSION_CODE == 0x01000000u);
    assert(strcmp(CELS_VERSION_STRING, "1.0.0") == 0);
    assert(strcmp(CelsGetVersionString(), "1.0.0") == 0);
    assert(CelsGetVersionCode() == 0x01000000u);
}

#define TEST_DISP_ONE(a)       ((a) * 2)
#define TEST_DISP_MANY(a, b)   ((a) + (b))
#define TEST_DISPATCH(...)     CEL_PP_DISPATCH_1_OR_MORE(TEST_DISP_ONE, TEST_DISP_MANY, __VA_ARGS__)

static void TestPlatformMacrosAndPreprocessor(void) {
    CEL_ALIGN16 uint8_t buf16[16];
    CEL_ALIGN64 uint8_t buf64[64];
    assert((((uintptr_t)buf16) % 16u) == 0u);
    assert((((uintptr_t)buf64) % 64u) == 0u);

    assert(CEL_KB(4) == 4096u);
    assert(CEL_MB(2) == 2097152u);

    assert(CEL_PP_HAS_COMMA(only_one) == 0);
    assert(CEL_PP_HAS_COMMA(one, two) == 1);
    assert(CEL_PP_NARG(a) == 1);
    assert(CEL_PP_NARG(a, b, c, d, e) == 5);

    assert(CEL_PP_IS_PAREN((int, x, 1)) == 1);
    assert(CEL_PP_IS_PAREN(plain_ident) == 0);
    assert(CEL_PP_IS_EMPTY() == 1);
    assert(CEL_PP_IS_EMPTY(non_empty) == 0);
    assert(CEL_PP_IS_EMPTY((tup)) == 0);
    assert(CEL_PP_IS_EMPTY(*) == 0);

    assert(TEST_DISPATCH(21) == 42);
    assert(TEST_DISPATCH(19, 23) == 42);

    const BaseKwargsProbe p = MakeProbe(.fullscreen = false, .msaaSamples = 0u);
    assert(p.width == 1280);
    assert(p.height == 720);
    assert(p.fullscreen == false);
    assert(p.msaaSamples == 0u);

    const CelSourceLoc loc = cel_source_here();
    assert(loc.file != NULL);
    assert(loc.line > 0u);
}

static void TestMagicTaggedCelAutoCleanup(void) {
    cel_detail_register_auto_hooks(
        MOCK_SESSION_MAGIC, MockSessionDrop,
        MOCK_ENGINE_MAGIC, MockEngineDrop);

    int counter = 0;
    assert(RunMockAutoScope(&counter, false) == 9);
    assert(counter == 11);

    counter = 0;
    assert(RunMockAutoScope(&counter, true) == 7);
    assert(counter == 11);

    /* Direct NULL and unknown magic tags must be safe no-ops */
    uint32_t unknownMagic = 0xDEADBEEFu;
    cel_detail_auto_cleanup(NULL);
    cel_detail_auto_cleanup(&unknownMagic);
    assert(unknownMagic == 0xDEADBEEFu);
}

static void TestCelErrorRecordingAndFormatting(void) {
    CelError.clear();
    assert(CelError.code() == CEL_OK);
    assert(CelError.message()[0] == '\0');

    const CelResult r1 = CelError.report(
        CEL_ERR_CAPACITY, "test.base", cel_source_here(),
        "Pool full (%u / %u)", 64u, 64u);
    assert(r1 == CEL_ERR_CAPACITY);
    assert(CelError.code() == CEL_ERR_CAPACITY);
    assert(strcmp(CelError.message(), "Pool full (64 / 64)") == 0);
    assert(strcmp(CelError.last()->domain, "test.base") == 0);
    assert(CelError.last()->loc.line > 0u);

    /* Reporting CEL_OK must NOT clobber the active error record */
    assert(CelError.report(CEL_OK, "ignored", cel_source_here(), "ignored") == CEL_OK);
    assert(CelError.code() == CEL_ERR_CAPACITY);

    /* reportV formatting */
    const CelResult r2 = HelperReportViaVaList(CEL_ERR_TIMEOUT, "Timed out after %d ms", 250);
    assert(r2 == CEL_ERR_TIMEOUT);
    assert(CelError.code() == CEL_ERR_TIMEOUT);
    assert(strcmp(CelError.message(), "Timed out after 250 ms") == 0);

    /* NULL domain and empty message fallback safety */
    const CelSourceLoc emptyLoc = CEL_LITERAL(CelSourceLoc, NULL, 0u, 0u);
    (void)CelError.report(CEL_ERR_INVALID_ARG, NULL, emptyLoc, "%s", "");
    assert(CelError.code() == CEL_ERR_INVALID_ARG);
    assert(strcmp(CelError.last()->domain, "<unknown>") == 0);
    assert(strcmp(CelError.message(), "<empty error>") == 0);

    /* Long formatted message truncation to 255 characters + NUL */
    char longInput[400];
    memset(longInput, 'X', sizeof(longInput) - 1u);
    longInput[sizeof(longInput) - 1u] = '\0';
    (void)CelError.report(CEL_ERR_IO, "test.io", cel_source_here(), "%s", longInput);
    assert(strlen(CelError.message()) == 255u);

    /* Canonical status code names */
    assert(strcmp(CelError.name(CEL_OK), "CEL_OK") == 0);
    assert(strcmp(CelError.name(CEL_ERR_INVALID_ARG), "CEL_ERR_INVALID_ARG") == 0);
    assert(strcmp(CelError.name(CEL_ERR_OUT_OF_MEMORY), "CEL_ERR_OUT_OF_MEMORY") == 0);
    assert(strcmp(CelError.name(CEL_ERR_CAPACITY), "CEL_ERR_CAPACITY") == 0);
    assert(strcmp(CelError.name(CEL_ERR_NOT_FOUND), "CEL_ERR_NOT_FOUND") == 0);
    assert(strcmp(CelError.name(CEL_ERR_STATE), "CEL_ERR_STATE") == 0);
    assert(strcmp(CelError.name(CEL_ERR_SCHEMA), "CEL_ERR_SCHEMA") == 0);
    assert(strcmp(CelError.name(CEL_ERR_IO), "CEL_ERR_IO") == 0);
    assert(strcmp(CelError.name(CEL_ERR_TIMEOUT), "CEL_ERR_TIMEOUT") == 0);
    assert(strcmp(CelError.name(CEL_ERR_THREAD), "CEL_ERR_THREAD") == 0);

    CelError.clear();
    assert(CelError.code() == CEL_OK);
    CelError.print(); /* Must be a quiet no-op when CEL_OK */
}

static const TestCase s_baseTests[] = {
    { "TestVersionConstants", "Semantic version 1.0.0 macros and inline getters", TestVersionConstants },
    { "TestPlatformMacrosAndPreprocessor", "ISO C99 alignment, CEL_PP_* variadic helpers, and CEL_OVERRIDE_INIT", TestPlatformMacrosAndPreprocessor },
    { "TestMagicTaggedCelAutoCleanup", "Polymorphic magic-tagged cel_auto cleanup on scope exit and early return", TestMagicTaggedCelAutoCleanup },
    { "TestCelErrorRecordingAndFormatting", "Quiet TLS CelError report/reportV, truncation, and status names", TestCelErrorRecordingAndFormatting }
};

static const TestSuite s_baseSuite = {
    .name        = "base",
    .description = "ISO C99 platform portability macros, magic-tagged cel_auto, and CelError diagnostics",
    .tests       = s_baseTests,
    .testCount   = sizeof(s_baseTests) / sizeof(s_baseTests[0])
};

const TestSuite *GetBaseTestSuite(void) {
    return &s_baseSuite;
}

#ifdef CELS_TEST_STANDALONE
int main(int argc, char **argv) {
    return TestCliRunSuite(GetBaseTestSuite(), argc, argv);
}
#endif
