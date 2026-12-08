#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include "cli/test_cli.h"

static void TestCliCaseInsensitiveMatching(void) {
    assert(TestCliStringEqualsIgnoreCase("slab", "slab"));
    assert(TestCliStringEqualsIgnoreCase("slab", "SLAB"));
    assert(TestCliStringEqualsIgnoreCase("Slab", "sLAb"));
    assert(TestCliStringEqualsIgnoreCase("TestDefaultSlab", "testdefaultslab"));
    assert(!TestCliStringEqualsIgnoreCase("slab", "slab2"));
    assert(!TestCliStringEqualsIgnoreCase("slab2", "slab"));
    assert(!TestCliStringEqualsIgnoreCase(NULL, "slab"));
    assert(!TestCliStringEqualsIgnoreCase("slab", NULL));
}

static void TestCliCaseFindSuite(void) {
    const TestSuite *sampleSuites[] = {
        GetCliTestSuite(),
        GetBaseTestSuite(),
        GetSlabTestSuite(),
        GetStateMigrationTestSuite()
    };
    const size_t count = sizeof(sampleSuites) / sizeof(sampleSuites[0]);

    const TestSuite *foundSlab = TestCliFindSuite(sampleSuites, count, "slab");
    assert(foundSlab != NULL);
    assert(strcmp(foundSlab->name, "slab") == 0);

    const TestSuite *foundBaseUpper = TestCliFindSuite(sampleSuites, count, "BASE");
    assert(foundBaseUpper != NULL);
    assert(strcmp(foundBaseUpper->name, "base") == 0);

    const TestSuite *foundCliUpper = TestCliFindSuite(sampleSuites, count, "CLI");
    assert(foundCliUpper != NULL);
    assert(strcmp(foundCliUpper->name, "cli") == 0);

    const TestSuite *notFound = TestCliFindSuite(sampleSuites, count, "nonexistent");
    assert(notFound == NULL);
}

static void TestCliCaseFindCase(void) {
    const TestSuite *slabSuite = GetSlabTestSuite();
    assert(slabSuite != NULL);

    const TestCase *tc = TestCliFindCase(slabSuite, "TestDefaultSlab");
    assert(tc != NULL);
    assert(strcmp(tc->name, "TestDefaultSlab") == 0);

    const TestCase *tcLower = TestCliFindCase(slabSuite, "testdefaultslab");
    assert(tcLower != NULL);
    assert(tcLower == tc);

    const TestCase *tcMissing = TestCliFindCase(slabSuite, "TestNonExistent");
    assert(tcMissing == NULL);
}

static void TestCliSuiteCount(void) {
    const TestSuite *suites[] = {
        GetCliTestSuite(),
        GetBaseTestSuite(),
        GetMemoryTestSuite(),
        GetTextTestSuite(),
        GetDataTestSuite(),
        GetContainerTestSuite(),
        GetSlabTestSuite(),
        GetTreeTestSuite(),
        GetLifecycleTestSuite(),
        GetStateLifetimeTestSuite(),
        GetStateHoistingTestSuite(),
        GetStateMigrationTestSuite(),
        GetEventTestSuite(),
        GetTransactionTestSuite(),
        GetTransitionTestSuite(),
        GetTaskTestSuite(),
        GetBenchmarkTestSuite()
    };
    const size_t count = sizeof(suites) / sizeof(suites[0]);
    assert(count == 17u);

    for (size_t i = 0u; i < count; ++i) {
        assert(suites[i] != NULL);
        assert(suites[i]->name != NULL);
        assert(suites[i]->testCount > 0u);
        assert(suites[i]->tests != NULL);
    }
}

static const TestCase s_cliTests[] = {
    { "TestCliCaseInsensitiveMatching", "Case-insensitive string comparison helper", TestCliCaseInsensitiveMatching },
    { "TestCliCaseFindSuite", "Suite lookup by name across registry", TestCliCaseFindSuite },
    { "TestCliCaseFindCase", "Test case lookup within suites", TestCliCaseFindCase },
    { "TestCliSuiteCount", "Verify all 17 registered CELS 1.0 suites and test counts", TestCliSuiteCount }
};

static const TestSuite s_cliSuite = {
    .name        = "cli",
    .description = "Test CLI framework, argument dispatch and suite registry",
    .tests       = s_cliTests,
    .testCount   = sizeof(s_cliTests) / sizeof(s_cliTests[0])
};

const TestSuite *GetCliTestSuite(void) {
    return &s_cliSuite;
}

int main(int argc, char **argv) {
    const TestSuite *suites[] = {
        GetCliTestSuite(),
        GetBaseTestSuite(),
        GetMemoryTestSuite(),
        GetTextTestSuite(),
        GetDataTestSuite(),
        GetContainerTestSuite(),
        GetSlabTestSuite(),
        GetTreeTestSuite(),
        GetLifecycleTestSuite(),
        GetStateLifetimeTestSuite(),
        GetStateHoistingTestSuite(),
        GetStateMigrationTestSuite(),
        GetEventTestSuite(),
        GetTransactionTestSuite(),
        GetTransitionTestSuite(),
        GetTaskTestSuite(),
        GetBenchmarkTestSuite()
    };
    const size_t suiteCount = sizeof(suites) / sizeof(suites[0]);
    return TestCliRunAll(suites, suiteCount, argc, argv);
}
