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
#include "bench_workloads.h"

/* ========================================================================= */
/* Shared CELS 1.0 Dashboard & Keyed List Composable Models                  */
/* ========================================================================= */

CelData(BenchDashboardState,
    (int32_t, activeTab,     1),
    (bool,    showSidePanel, true),
    (int32_t, itemCount,     12)
);

CelData(BenchLeafMetricState,
    (int32_t, tickValue, 0)
);

CelData(BenchOrderState,
    (bool, reversed, false)
);

typedef struct BenchDashboardBinding {
    BenchDashboardState  *dashState;
    BenchLeafMetricState *leafState;
} BenchDashboardBinding;

CelComposable(BenchLogo) {}

CelComposable(BenchSearchField) {
    int32_t *pinned = cel_remember(int32_t, 999);
    assert(pinned != NULL);
}

CelComposable(BenchUserAvatar) {}

CelComposable(BenchNavigationBar) {
    BenchLogo();
    BenchSearchField();
    BenchUserAvatar();
}

CelComposable(BenchNavButton, int32_t, idx) {
    int32_t *val = cel_remember(int32_t, idx * 10);
    assert(val != NULL);
}

CelComposable(BenchSidebarPanel) {
    for (int32_t i = 0; i < 4; ++i) {
        cel_key(CelKeyIndex(CEL_ID("BenchNavButton"), (uint64_t)i)) {
            BenchNavButton(i);
        }
    }
}

CelComposable(BenchGridRow, int32_t, rowIdx, int32_t, activeTab) {
    int32_t *val = cel_remember(int32_t, rowIdx * 100 + activeTab);
    assert(val != NULL);
}

CelComposable(BenchMainGrid, int32_t, itemCount, int32_t, activeTab) {
    for (int32_t i = 0; i < itemCount; ++i) {
        cel_key(CelKeyIndex(CEL_ID("BenchGridRow"), (uint64_t)i)) {
            BenchGridRow(i, activeTab);
        }
    }
}

CelComposable(BenchTargetedTickerLeaf, const BenchLeafMetricState *, leaf) {
    const BenchLeafMetricState *w = (const BenchLeafMetricState *)Cel.State.watch(leaf);
    assert(w != NULL && w->tickValue >= 0);
}

CelComposable(BenchStatusBar, int32_t, count, const BenchLeafMetricState *, leaf) {
    int32_t *v = cel_remember(int32_t, count);
    assert(v != NULL);
    BenchTargetedTickerLeaf(leaf);
}

CelComposition(BenchDashboardRoot, BenchDashboardBinding *, binding) {
    assert(binding != NULL);
    binding->dashState = cel_state(BenchDashboardState);
    binding->leafState = cel_state(BenchLeafMetricState);

    const BenchDashboardState *st = (const BenchDashboardState *)Cel.State.watch(binding->dashState);
    const int32_t activeTab = (st != NULL) ? st->activeTab : 1;
    const bool    showSide  = (st != NULL) ? st->showSidePanel : true;
    const int32_t itemCount = (st != NULL) ? st->itemCount : 12;

    BenchNavigationBar();
    if (showSide) {
        cel_key(CEL_ID("BenchSidebarBranch")) {
            BenchSidebarPanel();
        }
    }
    BenchMainGrid(itemCount, activeTab);
    BenchStatusBar(itemCount, binding->leafState);
}

#define BENCH_REORDER_COUNT 80u

CelComposable(BenchReorderItem, uint32_t, itemId, uint32_t, epoch) {
    (void)epoch;
    uint32_t *slot = cel_remember(uint32_t, itemId);
    assert(slot != NULL && *slot == itemId);
}

CelComposition(BenchKeyedReorderRoot, BenchOrderState **, outStatePtr) {
    BenchOrderState *ord = cel_state(BenchOrderState);
    if (outStatePtr != NULL) {
        *outStatePtr = ord;
    }
    const BenchOrderState *w = (const BenchOrderState *)Cel.State.watch(ord);
    const bool     rev   = (w != NULL && w->reversed);
    const uint32_t epoch = rev ? 2u : 1u;

    for (uint32_t i = 0u; i < BENCH_REORDER_COUNT; ++i) {
        const uint32_t id = rev ? (BENCH_REORDER_COUNT - 1u - i) : i;
        cel_key(CelKeyIndex(CEL_ID("BenchReorderItem"), (uint64_t)id)) {
            BenchReorderItem(id, epoch);
        }
    }
}

/* ========================================================================= */
/* 1. Multi-Session Mount & Round-Robin Recomposition                        */
/* ========================================================================= */

BenchmarkResult BenchRunMultiSessionScale(size_t sessions, size_t iterations, bool verbose) {
    BenchmarkResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.name, sizeof(res.name), "MultiSession_Scale");
    snprintf(res.description, sizeof(res.description),
             "Mount & recompose across %zu independent ~2.8 KiB sessions", sessions);
    res.sessions   = sessions;
    res.iterations = iterations;

    if (verbose) {
        printf("\n>>> [Benchmark 1/4] %s (%zu sessions, %zu iterations)\n",
               res.name, sessions, iterations);
    }

    CelArena {
        uint64_t              *samples  = CelAllocArray(uint64_t, iterations);
        CelSession            *pool     = (CelSession *)CelMemory.allocAligned(
            NULL, sessions * sizeof(CelSession), 64u);
        BenchDashboardBinding *bindings = CelAllocArray(BenchDashboardBinding, sessions);
        assert(samples != NULL && pool != NULL && bindings != NULL);
        memset(pool, 0, sessions * sizeof(CelSession));

        for (size_t s = 0u; s < sessions; ++s) {
            assert(Cel.Session.create(&pool[s], .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
            assert(Cel.Session.attachRoot(
                       &pool[s], CEL_ID("BenchDash"), BenchDashboardRoot, &bindings[s]) == CEL_OK);
            assert(Cel.Session.step(&pool[s], 16.0f) == CEL_OK);
        }

        const uint64_t startTotal = BenchGetTimeNs();
        for (size_t it = 0u; it < iterations; ++it) {
            const size_t   sIdx = it % sessions;
            const uint64_t t0   = BenchGetTimeNs();

            cel_mutate(bindings[sIdx].dashState) {
                this->activeTab = (int32_t)(it % 4u);
            }
            (void)Cel.Session.step(&pool[sIdx], 16.0f);

            samples[it] = BenchGetTimeNs() - t0;
        }
        const uint64_t endTotal   = BenchGetTimeNs();
        const uint64_t elapsedNs  = (endTotal > startTotal) ? (endTotal - startTotal) : 1u;

        res.totalTimeMs        = (double)elapsedNs / 1000000.0;
        res.opsPerSec          = ((double)iterations / (double)elapsedNs) * 1000000000.0;
        res.activeGroupsPeak   = Cel.Session.activeGroupCount(&pool[0]);
        res.dataArenaPeakBytes = pool[0].dataGapStart;
        BenchCalculateStats(samples, iterations, &res.latency);

        for (size_t s = 0u; s < sessions; ++s) {
            Cel.Session.drop(&pool[s]);
        }
    }

    if (verbose) {
        printf("    PASSED: %.1f ops/sec | Mean: %.2f us | p99: %.2f us\n",
               res.opsPerSec, res.latency.meanUs, res.latency.p99Us);
    }
    return res;
}

/* ========================================================================= */
/* 2. Steady-State O(1) Quiet Skip                                           */
/* ========================================================================= */

BenchmarkResult BenchRunSteadyStateSkip(size_t iterations, bool verbose) {
    BenchmarkResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.name, sizeof(res.name), "SteadyState_QuietSkipO1");
    snprintf(res.description, sizeof(res.description),
             "Unmutated steady-state step check with O(1) clean-tree skip");
    res.sessions   = 1u;
    res.iterations = iterations;

    if (verbose) {
        printf("\n>>> [Benchmark 2/4] %s (%zu iterations)\n", res.name, iterations);
    }

    CelArena {
        uint64_t              *samples = CelAllocArray(uint64_t, iterations);
        BenchDashboardBinding  binding = { NULL, NULL };
        cel_auto CelSession    session = {0};
        assert(samples != NULL);

        assert(Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
        assert(Cel.Session.attachRoot(
                   &session, CEL_ID("BenchDash"), BenchDashboardRoot, &binding) == CEL_OK);
        assert(Cel.Session.step(&session, 16.0f) == CEL_OK);

        const uint64_t startTotal = BenchGetTimeNs();
        for (size_t it = 0u; it < iterations; ++it) {
            const uint64_t t0 = BenchGetTimeNs();
            (void)Cel.Session.step(&session, 16.0f);
            samples[it] = BenchGetTimeNs() - t0;
        }
        const uint64_t endTotal  = BenchGetTimeNs();
        const uint64_t elapsedNs = (endTotal > startTotal) ? (endTotal - startTotal) : 1u;

        res.totalTimeMs        = (double)elapsedNs / 1000000.0;
        res.opsPerSec          = ((double)iterations / (double)elapsedNs) * 1000000000.0;
        res.activeGroupsPeak   = Cel.Session.activeGroupCount(&session);
        res.dataArenaPeakBytes = session.dataGapStart;
        BenchCalculateStats(samples, iterations, &res.latency);
    }

    if (verbose) {
        printf("    PASSED: %.1f ops/sec | Mean: %.2f us | p99: %.2f us\n",
               res.opsPerSec, res.latency.meanUs, res.latency.p99Us);
    }
    return res;
}

/* ========================================================================= */
/* 3. Targeted Hoisted Leaf State Mutation (O(1) Clean Sibling Skip)         */
/* ========================================================================= */

BenchmarkResult BenchRunTargetedLeafMutation(size_t iterations, bool verbose) {
    BenchmarkResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.name, sizeof(res.name), "TargetedLeaf_StateMutation");
    snprintf(res.description, sizeof(res.description),
             "Hoisted cel_state + Cel.State.watch(ptr) recomposing 1 leaf in a 40-node tree");
    res.sessions   = 1u;
    res.iterations = iterations;

    if (verbose) {
        printf("\n>>> [Benchmark 3/4] %s (%zu iterations)\n", res.name, iterations);
    }

    CelArena {
        uint64_t              *samples = CelAllocArray(uint64_t, iterations);
        BenchDashboardBinding  binding = { NULL, NULL };
        cel_auto CelSession    session = {0};
        assert(samples != NULL);

        assert(Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
        assert(Cel.Session.attachRoot(
                   &session, CEL_ID("BenchDash"), BenchDashboardRoot, &binding) == CEL_OK);
        assert(Cel.Session.step(&session, 16.0f) == CEL_OK);

        const uint64_t startTotal = BenchGetTimeNs();
        for (size_t it = 0u; it < iterations; ++it) {
            const uint64_t t0 = BenchGetTimeNs();
            cel_mutate(binding.leafState) {
                this->tickValue = (int32_t)(it + 1u);
            }
            (void)Cel.Session.step(&session, 16.0f);
            samples[it] = BenchGetTimeNs() - t0;
        }
        const uint64_t endTotal  = BenchGetTimeNs();
        const uint64_t elapsedNs = (endTotal > startTotal) ? (endTotal - startTotal) : 1u;

        res.totalTimeMs        = (double)elapsedNs / 1000000.0;
        res.opsPerSec          = ((double)iterations / (double)elapsedNs) * 1000000000.0;
        res.activeGroupsPeak   = Cel.Session.activeGroupCount(&session);
        res.dataArenaPeakBytes = session.dataGapStart;
        BenchCalculateStats(samples, iterations, &res.latency);
    }

    if (verbose) {
        printf("    PASSED: %.1f ops/sec | Mean: %.2f us | p99: %.2f us\n",
               res.opsPerSec, res.latency.meanUs, res.latency.p99Us);
    }
    return res;
}

/* ========================================================================= */
/* 4. Keyed List Reversal (> 64 Siblings via Zero-Heap reorderScratch)       */
/* ========================================================================= */

BenchmarkResult BenchRunKeyedListReorder(size_t iterations, bool verbose) {
    BenchmarkResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.name, sizeof(res.name), "KeyedList_ReorderScratch");
    snprintf(res.description, sizeof(res.description),
             "80-item keyed sibling reversal exercising zero-malloc reorderScratch");
    res.sessions   = 1u;
    res.iterations = iterations;

    if (verbose) {
        printf("\n>>> [Benchmark 4/4] %s (%zu iterations)\n", res.name, iterations);
    }

    CelArena {
        uint64_t            *samples  = CelAllocArray(uint64_t, iterations);
        BenchOrderState     *ordState = NULL;
        cel_auto CelSession  session  = {0};
        assert(samples != NULL);

        assert(Cel.Session.create(&session, .profile = CEL_PROFILE_TUI_256K) == CEL_OK);
        assert(Cel.Session.attachRoot(
                   &session, CEL_ID("BenchReorder"), BenchKeyedReorderRoot, &ordState) == CEL_OK);
        assert(Cel.Session.step(&session, 16.0f) == CEL_OK);
        assert(ordState != NULL);

        const uint64_t startTotal = BenchGetTimeNs();
        for (size_t it = 0u; it < iterations; ++it) {
            const uint64_t t0 = BenchGetTimeNs();
            cel_mutate(ordState) {
                this->reversed = ((it & 1u) == 0u);
            }
            (void)Cel.Session.step(&session, 16.0f);
            samples[it] = BenchGetTimeNs() - t0;
        }
        const uint64_t endTotal  = BenchGetTimeNs();
        const uint64_t elapsedNs = (endTotal > startTotal) ? (endTotal - startTotal) : 1u;

        res.totalTimeMs        = (double)elapsedNs / 1000000.0;
        res.opsPerSec          = ((double)iterations / (double)elapsedNs) * 1000000000.0;
        res.activeGroupsPeak   = Cel.Session.activeGroupCount(&session);
        res.dataArenaPeakBytes = session.dataGapStart;
        BenchCalculateStats(samples, iterations, &res.latency);
    }

    if (verbose) {
        printf("    PASSED: %.1f ops/sec | Mean: %.2f us | p99: %.2f us\n",
               res.opsPerSec, res.latency.meanUs, res.latency.p99Us);
    }
    return res;
}
