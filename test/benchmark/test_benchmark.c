#ifdef NDEBUG
#undef NDEBUG
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <cels/cels.h>
#include "cli/test_cli.h"
#include "bench_timer.h"
#include "bench_json.h"
#include "bench_html.h"

#if defined(_WIN32)
#define BENCH_RMDIR(p) _rmdir(p)
#else
#include <unistd.h>
#define BENCH_RMDIR(p) rmdir(p)
#endif

static const char *GetIsolatedBenchScratchDir(void) {
#if defined(_WIN32)
    return "bench_test_tmp_out";
#else
    return "/tmp/cels_1_0_bench_test_out";
#endif
}

static void CleanupIsolatedBenchScratchDir(void) {
    char        path[256];
    const char *dir = GetIsolatedBenchScratchDir();

    snprintf(path, sizeof(path), "%s/test_output.json", dir);
    (void)remove(path);
    snprintf(path, sizeof(path), "%s/latest.json", dir);
    (void)remove(path);
    snprintf(path, sizeof(path), "%s/test_report.html", dir);
    (void)remove(path);
    snprintf(path, sizeof(path), "%s/benchmark_v1.0.0_1.json", dir);
    (void)remove(path);
    (void)BENCH_RMDIR(dir);
    BenchSetOutputDir(NULL);
}

static void TestBenchmarkTimerPrecision(void) {
    const uint64_t t1 = BenchGetTimeNs();
    for (volatile int i = 0; i < 100000; ++i) {}
    const uint64_t t2 = BenchGetTimeNs();
    assert(t2 >= t1);

    {
        uint64_t     samples[5] = { 1000u, 2000u, 3000u, 4000u, 5000u };
        LatencyStats stats;
        BenchCalculateStats(samples, 5u, &stats);
        assert(stats.minUs >= 0.99 && stats.minUs <= 1.01);
        assert(stats.maxUs >= 4.99 && stats.maxUs <= 5.01);
        assert(stats.meanUs >= 2.99 && stats.meanUs <= 3.01);
        assert(stats.p50Us >= 2.99 && stats.p50Us <= 3.01);
    }
}

static void TestBenchmarkDirectoryResolution(void) {
    const char *dir = GetIsolatedBenchScratchDir();
    BenchSetOutputDir(dir);
    assert(strcmp(BenchGetOutputDir(), dir) == 0);
    BenchEnsureResultsDir();
    assert(BenchDirExists(dir));
    CleanupIsolatedBenchScratchDir();
}

static void TestBenchmarkJsonSerialization(void) {
    BenchmarkResult dummyResults[1];
    char            testJsonPath[256];
    PreviousRunData loaded;
    const char     *dir = GetIsolatedBenchScratchDir();

    BenchSetOutputDir(dir);
    memset(&dummyResults[0], 0, sizeof(BenchmarkResult));
    snprintf(dummyResults[0].name, sizeof(dummyResults[0].name), "TargetedLeaf_StateMutation");
    snprintf(dummyResults[0].description, sizeof(dummyResults[0].description), "Targeted O(1) leaf update");
    dummyResults[0].sessions           = 1u;
    dummyResults[0].iterations         = 100u;
    dummyResults[0].totalTimeMs        = 1.25;
    dummyResults[0].opsPerSec          = 80000.0;
    dummyResults[0].latency.minUs      = 0.01;
    dummyResults[0].latency.meanUs     = 0.02;
    dummyResults[0].latency.p50Us      = 0.02;
    dummyResults[0].latency.p90Us      = 0.03;
    dummyResults[0].latency.p95Us      = 0.04;
    dummyResults[0].latency.p99Us      = 0.05;
    dummyResults[0].latency.maxUs      = 0.10;
    dummyResults[0].activeGroupsPeak   = 10u;
    dummyResults[0].dataArenaPeakBytes = 128u;

    snprintf(testJsonPath, sizeof(testJsonPath), "%s/test_output.json", dir);
    assert(BenchSaveResultsJson(dummyResults, 1u, testJsonPath));
    assert(BenchLoadRunFromJsonFile(testJsonPath, &loaded));
    assert(loaded.valid && loaded.count == 1u);
    assert(strcmp(loaded.versionString, "1.0.0") == 0);

    CleanupIsolatedBenchScratchDir();
}

static void TestBenchmarkHtmlGeneration(void) {
    BenchmarkResult dummyResults[1];
    char            testHtmlPath[256];
    char            line[128];
    FILE           *f;
    const char     *dir = GetIsolatedBenchScratchDir();

    BenchSetOutputDir(dir);
    BenchEnsureResultsDir();
    memset(&dummyResults[0], 0, sizeof(BenchmarkResult));
    snprintf(dummyResults[0].name, sizeof(dummyResults[0].name), "SteadyState_QuietSkipO1");
    dummyResults[0].sessions    = 1u;
    dummyResults[0].iterations  = 50u;
    dummyResults[0].totalTimeMs = 0.5;
    dummyResults[0].opsPerSec   = 100000.0;

    snprintf(testHtmlPath, sizeof(testHtmlPath), "%s/test_report.html", dir);
    BenchGenerateHtmlReport(dummyResults, 1u, NULL, testHtmlPath);

    f = fopen(testHtmlPath, "r");
    assert(f != NULL);
    assert(fgets(line, sizeof(line), f) != NULL);
    assert(strstr(line, "<!DOCTYPE html>") != NULL);
    fclose(f);

    CleanupIsolatedBenchScratchDir();
}

static void TestBenchmarkHistoricalScanning(void) {
    BenchmarkResult dummyResults[1];
    PreviousRunData runs[16];
    char            snapPath[256];
    const char     *dir = GetIsolatedBenchScratchDir();

    BenchSetOutputDir(dir);
    memset(&dummyResults[0], 0, sizeof(BenchmarkResult));
    snprintf(dummyResults[0].name, sizeof(dummyResults[0].name), "KeyedList_ReorderScratch");
    dummyResults[0].sessions   = 1u;
    dummyResults[0].iterations = 32u;
    dummyResults[0].opsPerSec  = 250000.0;

    snprintf(snapPath, sizeof(snapPath), "%s/benchmark_v1.0.0_1.json", dir);
    assert(BenchSaveResultsJson(dummyResults, 1u, snapPath));

    {
        const size_t loaded = BenchLoadAllHistoricalRuns(dir, runs, 16u);
        assert(loaded >= 1u);
        assert(runs[0].valid);
        assert(strcmp(runs[0].versionString, "1.0.0") == 0);
    }

    CleanupIsolatedBenchScratchDir();
}

static const TestCase s_benchmarkTests[] = {
    { "TestBenchmarkTimerPrecision", "Monotonic timer precision and latency percentile statistics", TestBenchmarkTimerPrecision },
    { "TestBenchmarkDirectoryResolution", "Output directory resolution and creation", TestBenchmarkDirectoryResolution },
    { "TestBenchmarkJsonSerialization", "JSON v1.0.0 metrics serialization and round-trip parsing", TestBenchmarkJsonSerialization },
    { "TestBenchmarkHtmlGeneration", "Self-contained HTML dashboard generation and structure", TestBenchmarkHtmlGeneration },
    { "TestBenchmarkHistoricalScanning", "Historical snapshot scanning and comparison loading", TestBenchmarkHistoricalScanning }
};

static const TestSuite s_benchmarkSuite = {
    .name        = "benchmark",
    .description = "Benchmark monotonic timing, JSON v1.0.0 serialization, and HTML dashboard export",
    .tests       = s_benchmarkTests,
    .testCount   = sizeof(s_benchmarkTests) / sizeof(s_benchmarkTests[0])
};

const TestSuite *GetBenchmarkTestSuite(void) {
    return &s_benchmarkSuite;
}
