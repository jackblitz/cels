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
#include "bench_timer.h"
#include "bench_json.h"
#include "bench_html.h"
#include "bench_workloads.h"

static void DisplayPreviousSummary(const PreviousRunData *prev) {
    if (prev == NULL || !prev->valid) {
        printf("----------------------------------------------------------------------\n");
        printf(" No previous benchmark run detected (Fresh baseline run)\n");
        printf("----------------------------------------------------------------------\n");
        return;
    }

    printf("======================================================================\n");
    printf(" PREVIOUS BENCHMARK RECORD: CELS v%s (%s)\n", prev->versionString, prev->dateIso);
    printf("----------------------------------------------------------------------\n");
    printf(" %-30s %-16s %-12s %-10s\n", "Benchmark", "Throughput", "Mean", "p99");
    for (size_t i = 0u; i < prev->count; ++i) {
        printf(" %-30s %10.1f ops/s %8.2f us %8.2f us\n",
               prev->entries[i].name,
               prev->entries[i].opsPerSec,
               prev->entries[i].meanUs,
               prev->entries[i].p99Us);
    }
    printf("======================================================================\n");
}

static void DisplayComparisonTable(
    const BenchmarkResult *results,
    size_t                 count,
    const PreviousRunData *prev)
{
    printf("\n======================================================================\n");
    printf(" CELS v%s BENCHMARK SUMMARY & RELEASE COMPARISON\n", CELS_VERSION_STRING);
    if (prev != NULL && prev->valid) {
        printf(" Compared Baseline: %s\n", prev->label);
    } else {
        printf(" Compared Baseline: None (Fresh baseline run)\n");
    }
    printf("----------------------------------------------------------------------\n");
    printf(" %-28s %-14s %-14s %-10s\n", "Benchmark", "Current Ops/s", "Prev Ops/s", "Delta");
    printf("----------------------------------------------------------------------\n");

    for (size_t i = 0u; i < count; ++i) {
        const BenchmarkResult        *r  = &results[i];
        const PreviousBenchmarkEntry *pe = NULL;

        if (prev != NULL && prev->valid) {
            for (size_t p = 0u; p < prev->count; ++p) {
                if (strcmp(prev->entries[p].name, r->name) == 0) {
                    pe = &prev->entries[p];
                    break;
                }
            }
        }

        if (pe != NULL && pe->opsPerSec > 0.0) {
            const double deltaPct = ((r->opsPerSec - pe->opsPerSec) / pe->opsPerSec) * 100.0;
            printf(" %-28s %12.1f   %12.1f   %+6.1f%% (%s)\n",
                   r->name,
                   r->opsPerSec,
                   pe->opsPerSec,
                   deltaPct,
                   (deltaPct >= 0.0) ? "FASTER" : "SLOWER");
        } else {
            printf(" %-28s %12.1f   %12s   [NEW]\n",
                   r->name,
                   r->opsPerSec,
                   "-");
        }
    }
    printf("======================================================================\n");
}

int main(int argc, char **argv) {
    bool        onlyView    = false;
    bool        quickMode   = false;
    bool        ciNoExport  = false;
    bool        verbose     = true;
    bool        listHistory = false;
    const char *compareFile = NULL;
    const char *filterName  = NULL;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--view") == 0 || strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "view") == 0) {
            onlyView = true;
        } else if (strcmp(argv[i], "--history") == 0 || strcmp(argv[i], "--list-runs") == 0 ||
                   strcmp(argv[i], "history") == 0) {
            listHistory = true;
        } else if ((strcmp(argv[i], "--compare") == 0 || strcmp(argv[i], "-c") == 0) && (i + 1) < argc) {
            compareFile = argv[++i];
        } else if (strcmp(argv[i], "--quick") == 0 || strcmp(argv[i], "-q") == 0) {
            quickMode = true;
        } else if (strcmp(argv[i], "--ci") == 0) {
            quickMode  = true;
            ciNoExport = true;
        } else if ((strcmp(argv[i], "--out") == 0 || strcmp(argv[i], "--output") == 0 ||
                    strcmp(argv[i], "-o") == 0) && (i + 1) < argc) {
            BenchSetOutputDir(argv[++i]);
        } else if (strcmp(argv[i], "--no-tree") == 0 || strcmp(argv[i], "--quiet") == 0) {
            verbose = false;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: benchmark [OPTIONS] [WORKLOAD_NAME]\n\n");
            printf("Options:\n");
            printf("  --quick, -q            Run fast benchmark pass with reduced iterations\n");
            printf("  --ci                   Run fast CI verification pass without writing disk exports\n");
            printf("  --view, -v             View previous benchmark results without running\n");
            printf("  --history, --list-runs List all recorded benchmark run versions\n");
            printf("  --compare, -c <file>   Compare results against a specific previous JSON run\n");
            printf("  --out <dir>            Set custom output directory\n");
            printf("  --no-tree, --quiet     Suppress per-workload progress lines\n");
            printf("  --list, -l             List available CELS 1.0 workloads\n");
            printf("  --help, -h             Show this help screen\n");
            return 0;
        } else if (strcmp(argv[i], "--list") == 0 || strcmp(argv[i], "-l") == 0) {
            printf("Available Benchmark Workloads in CELS 1.0:\n");
            printf("  - MultiSession_Scale\n");
            printf("  - SteadyState_QuietSkipO1\n");
            printf("  - TargetedLeaf_StateMutation\n");
            printf("  - KeyedList_ReorderScratch\n");
            return 0;
        } else {
            filterName = argv[i];
        }
    }

    if (listHistory) {
        PreviousRunData histRuns[32];
        const size_t    histCount = BenchLoadAllHistoricalRuns(BenchGetOutputDir(), histRuns, 32u);
        printf("\n======================================================================\n");
        printf(" RECORDED BENCHMARK RUNS IN %s (%zu found)\n", BenchGetOutputDir(), histCount);
        printf("----------------------------------------------------------------------\n");
        for (size_t h = 0u; h < histCount; ++h) {
            printf(" [%zu]  %-32s v%-9s %s\n",
                   h, histRuns[h].sourceFilename, histRuns[h].versionString, histRuns[h].dateIso);
        }
        printf("======================================================================\n");
        return 0;
    }

    printf("======================================================================\n");
    printf(" CELS PERFORMANCE BENCHMARK SUITE v%s (Code: 0x%08X)\n",
           CELS_VERSION_STRING, (unsigned int)CELS_VERSION_CODE);
    printf("======================================================================\n");

    PreviousRunData prevData;
    bool            hasPrev = false;
    if (compareFile != NULL) {
        char tryPath[256];
        if (strchr(compareFile, '/') != NULL || strchr(compareFile, '\\') != NULL) {
            snprintf(tryPath, sizeof(tryPath), "%s", compareFile);
        } else {
            snprintf(tryPath, sizeof(tryPath), "%s/%s", BenchGetOutputDir(), compareFile);
        }
        hasPrev = BenchLoadRunFromJsonFile(tryPath, &prevData);
        if (!hasPrev) {
            hasPrev = BenchLoadRunFromJsonFile(compareFile, &prevData);
        }
        if (!hasPrev) {
            hasPrev = BenchLoadPreviousResults(&prevData);
        }
    } else {
        hasPrev = BenchLoadPreviousResults(&prevData);
    }

    if (onlyView) {
        DisplayPreviousSummary(&prevData);
        return 0;
    }

    DisplayPreviousSummary(&prevData);

    const size_t iterMulti   = quickMode ? 500u  : 8000u;
    const size_t iterQuiet   = quickMode ? 2000u : 40000u;
    const size_t iterLeaf    = quickMode ? 1000u : 15000u;
    const size_t iterReorder = quickMode ? 250u  : 3000u;

    BenchmarkResult results[4];
    size_t          resultCount = 0u;

    if (filterName == NULL || strstr(filterName, "Multi") != NULL || strstr(filterName, "multi") != NULL) {
        results[resultCount++] = BenchRunMultiSessionScale(16u, iterMulti, verbose);
    }
    if (filterName == NULL || strstr(filterName, "Quiet") != NULL || strstr(filterName, "quiet") != NULL ||
        strstr(filterName, "steady") != NULL) {
        results[resultCount++] = BenchRunSteadyStateSkip(iterQuiet, verbose);
    }
    if (filterName == NULL || strstr(filterName, "Leaf") != NULL || strstr(filterName, "leaf") != NULL ||
        strstr(filterName, "target") != NULL) {
        results[resultCount++] = BenchRunTargetedLeafMutation(iterLeaf, verbose);
    }
    if (filterName == NULL || strstr(filterName, "Keyed") != NULL || strstr(filterName, "keyed") != NULL ||
        strstr(filterName, "reorder") != NULL) {
        results[resultCount++] = BenchRunKeyedListReorder(iterReorder, verbose);
    }

    assert(resultCount > 0u);
    DisplayComparisonTable(results, resultCount, hasPrev ? &prevData : NULL);

    /* Skip mutating tracked repository files unless --out was explicitly passed or non-quick run */
    if (!ciNoExport && (!quickMode || g_benchOutputDir != NULL)) {
        char         releaseJsonPath[256];
        char         htmlPath[256];
        const time_t now = time(NULL);
        snprintf(releaseJsonPath, sizeof(releaseJsonPath), "%s/benchmark_v%s_%ld.json",
                 BenchGetOutputDir(), CELS_VERSION_STRING, (long)now);
        snprintf(htmlPath, sizeof(htmlPath), "%s/report.html", BenchGetOutputDir());

        (void)BenchSaveResultsJson(results, resultCount, releaseJsonPath);
        BenchGenerateHtmlReport(results, resultCount, hasPrev ? &prevData : NULL, htmlPath);
        printf("\n[Export] JSON saved to: %s\n", releaseJsonPath);
        printf("[Export] HTML dashboard: %s\n", htmlPath);
    }

    printf("======================================================================\n");
    printf(" Benchmark execution completed successfully!\n");
    printf("======================================================================\n");
    return 0;
}
