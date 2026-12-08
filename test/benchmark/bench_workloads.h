/**
 * @file bench_workloads.h
 * @brief CELS 1.0 reactive tree mount, O(1) skip, targeted leaf state mutation,
 *        and zero-malloc keyed reorder benchmark workloads.
 */
#ifndef CELS_BENCH_WORKLOADS_H
#define CELS_BENCH_WORKLOADS_H

#include <stdbool.h>
#include <stddef.h>
#include "bench_timer.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Workload 1: Multi-session mount & round-robin recomposition scale. */
BenchmarkResult BenchRunMultiSessionScale(size_t sessions, size_t iterations, bool verbose);

/** Workload 2: Unmutated steady-state O(1) subtree skip throughput. */
BenchmarkResult BenchRunSteadyStateSkip(size_t iterations, bool verbose);

/** Workload 3: Targeted leaf cel_state mutation via Cel.State.watch(ptr) skipping clean siblings. */
BenchmarkResult BenchRunTargetedLeafMutation(size_t iterations, bool verbose);

/** Workload 4: 100-item keyed sibling reorder exercising zero-malloc reorderScratch. */
BenchmarkResult BenchRunKeyedListReorder(size_t iterations, bool verbose);

#ifdef __cplusplus
}
#endif

#endif /* CELS_BENCH_WORKLOADS_H */
