/**
 * @file bench_json.h
 * @brief JSON export and previous-run comparison for CELS 1.0 benchmarks.
 */
#ifndef CELS_BENCH_JSON_H
#define CELS_BENCH_JSON_H

#include "bench_timer.h"
#include <cels/version.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#define BENCH_MKDIR(path) _mkdir(path)
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#define BENCH_MKDIR(path) mkdir(path, 0755)
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PreviousBenchmarkEntry {
    char   name[64];
    char   description[128];
    double opsPerSec;
    double meanUs;
    double p99Us;
} PreviousBenchmarkEntry;

typedef struct PreviousRunData {
    bool                   valid;
    char                   id[64];
    char                   label[128];
    char                   sourceFilename[64];
    char                   versionString[32];
    uint32_t               versionCode;
    long                   timestamp;
    char                   dateIso[32];
    char                   compiler[64];
    char                   os[32];
    size_t                 count;
    PreviousBenchmarkEntry entries[32];
} PreviousRunData;

static CEL_MAYBE_UNUSED const char *g_benchOutputDir = NULL;

static inline void BenchSetOutputDir(const char *dir) {
    g_benchOutputDir = dir;
}

static inline bool BenchDirExists(const char *path) {
#if defined(_WIN32)
    struct _stat st;
    return (_stat(path, &st) == 0 && (st.st_mode & _S_IFDIR) != 0);
#else
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
#endif
}

static inline const char *BenchGetOutputDir(void) {
    if (g_benchOutputDir != NULL && g_benchOutputDir[0] != '\0') {
        return g_benchOutputDir;
    }
    if (BenchDirExists("test/benchmark")) {
        return "test/benchmark/out";
    }
    if (BenchDirExists("benchmark")) {
        return "benchmark/out";
    }
    if (BenchDirExists("../test/benchmark")) {
        return "../test/benchmark/out";
    }
    if (BenchDirExists("../../test/benchmark")) {
        return "../../test/benchmark/out";
    }
    if (BenchDirExists("../../../test/benchmark")) {
        return "../../../test/benchmark/out";
    }
    return "test/benchmark/out";
}

static inline void BenchEnsureDir(const char *path) {
    if (path == NULL || path[0] == '\0') {
        return;
    }
    {
        char   temp[256];
        size_t len;
        snprintf(temp, sizeof(temp), "%s", path);
        len = strlen(temp);
        for (size_t i = 1u; i < len; ++i) {
            if (temp[i] == '/' || temp[i] == '\\') {
                char prev = temp[i];
                temp[i] = '\0';
                (void)BENCH_MKDIR(temp);
                temp[i] = prev;
            }
        }
        (void)BENCH_MKDIR(temp);
    }
}

static inline void BenchEnsureResultsDir(void) {
    BenchEnsureDir(BenchGetOutputDir());
}

static inline void BenchGetIsoDate(char *outBuf, size_t bufSize) {
    time_t     now    = time(NULL);
    struct tm *tmInfo = gmtime(&now);
    if (tmInfo != NULL) {
        strftime(outBuf, bufSize, "%Y-%m-%dT%H:%M:%SZ", tmInfo);
    } else {
        snprintf(outBuf, bufSize, "unknown");
    }
}

static inline bool BenchLoadRunFromJsonFile(const char *filePath, PreviousRunData *outData) {
    FILE  *f;
    long   size;
    char  *buf;
    size_t readBytes;

    if (filePath == NULL || outData == NULL) {
        return false;
    }
    memset(outData, 0, sizeof(PreviousRunData));

    f = fopen(filePath, "rb");
    if (f == NULL) {
        return false;
    }

    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size <= 0 || size > 500000L) {
        fclose(f);
        return false;
    }

    buf = (char *)malloc((size_t)size + 1u);
    if (buf == NULL) {
        fclose(f);
        return false;
    }

    readBytes = fread(buf, 1u, (size_t)size, f);
    buf[readBytes] = '\0';
    fclose(f);

    {
        const char *slash  = strrchr(filePath, '/');
        const char *bslash = strrchr(filePath, '\\');
        const char *base   = (slash != NULL) ? (slash + 1) : ((bslash != NULL) ? (bslash + 1) : filePath);
        snprintf(outData->sourceFilename, sizeof(outData->sourceFilename), "%s", base);
        snprintf(outData->id, sizeof(outData->id), "%s", base);
    }

    {
        char *vStr = strstr(buf, "\"string\": \"");
        if (vStr != NULL) {
            char *end;
            vStr += 11;
            end = strchr(vStr, '"');
            if (end != NULL) {
                size_t len = (size_t)(end - vStr);
                if (len >= sizeof(outData->versionString)) {
                    len = sizeof(outData->versionString) - 1u;
                }
                memcpy(outData->versionString, vStr, len);
                outData->versionString[len] = '\0';
            }
        }
    }

    {
        char *codeStr = strstr(buf, "\"code\":");
        if (codeStr != NULL) {
            outData->versionCode = (uint32_t)strtoul(codeStr + 7, NULL, 10);
        }
    }
    {
        char *tsStr = strstr(buf, "\"timestamp\":");
        if (tsStr != NULL) {
            outData->timestamp = strtol(tsStr + 12, NULL, 10);
        }
    }
    {
        char *dStr = strstr(buf, "\"iso_date\": \"");
        if (dStr != NULL) {
            char *end;
            dStr += 13;
            end = strchr(dStr, '"');
            if (end != NULL) {
                size_t len = (size_t)(end - dStr);
                if (len >= sizeof(outData->dateIso)) {
                    len = sizeof(outData->dateIso) - 1u;
                }
                memcpy(outData->dateIso, dStr, len);
                outData->dateIso[len] = '\0';
            }
        }
    }
    {
        char *compStr = strstr(buf, "\"compiler\": \"");
        if (compStr != NULL) {
            char *end;
            compStr += 13;
            end = strchr(compStr, '"');
            if (end != NULL) {
                size_t len = (size_t)(end - compStr);
                if (len >= sizeof(outData->compiler)) {
                    len = sizeof(outData->compiler) - 1u;
                }
                memcpy(outData->compiler, compStr, len);
                outData->compiler[len] = '\0';
            }
        }
    }

    {
        char *cursor = buf;
        while ((cursor = strstr(cursor, "\"name\": \"")) != NULL) {
            char  *endName;
            char  *nextName;
            char  *opsStr;
            char  *meanStr;
            char  *p99Str;
            size_t nlen;

            if (outData->count >= 32u) {
                break;
            }
            cursor += 9;
            endName = strchr(cursor, '"');
            if (endName == NULL) {
                break;
            }
            nlen = (size_t)(endName - cursor);
            if (nlen >= sizeof(outData->entries[0].name)) {
                nlen = sizeof(outData->entries[0].name) - 1u;
            }
            memcpy(outData->entries[outData->count].name, cursor, nlen);
            outData->entries[outData->count].name[nlen] = '\0';

            nextName = strstr(endName, "\"name\": \"");
            opsStr   = strstr(endName, "\"ops_per_sec\":");
            if (opsStr != NULL && (nextName == NULL || opsStr < nextName)) {
                outData->entries[outData->count].opsPerSec = strtod(opsStr + 14, NULL);
            }
            meanStr = strstr(endName, "\"mean\":");
            if (meanStr != NULL && (nextName == NULL || meanStr < nextName)) {
                outData->entries[outData->count].meanUs = strtod(meanStr + 7, NULL);
            }
            p99Str = strstr(endName, "\"p99\":");
            if (p99Str != NULL && (nextName == NULL || p99Str < nextName)) {
                outData->entries[outData->count].p99Us = strtod(p99Str + 6, NULL);
            }

            outData->count++;
            cursor = endName;
        }
    }

    free(buf);
    outData->valid = (outData->count > 0u);

    if (strcmp(outData->sourceFilename, "latest.json") == 0) {
        snprintf(outData->label, sizeof(outData->label), "Baseline: latest.json (v%s)",
                 outData->versionString);
    } else {
        snprintf(outData->label, sizeof(outData->label), "v%s (%s)",
                 outData->versionString, outData->dateIso);
    }
    return outData->valid;
}

static inline size_t BenchScanHistoricalFiles(const char *dir, char filePaths[][512], size_t maxFiles) {
    size_t count = 0u;
#if defined(_WIN32)
    char                pattern[512];
    struct _finddata_t  fd;
    intptr_t            hFind;
    snprintf(pattern, sizeof(pattern), "%s/*.json", dir);
    hFind = _findfirst(pattern, &fd);
    if (hFind != -1) {
        do {
            if ((fd.attrib & _A_SUBDIR) == 0 &&
                (strstr(fd.name, "benchmark_v") != NULL || strcmp(fd.name, "latest.json") == 0) &&
                strstr(fd.name, "test_output") == NULL && count < maxFiles) {
                snprintf(filePaths[count], 512u, "%s/%s", dir, fd.name);
                count++;
            }
        } while (_findnext(hFind, &fd) == 0);
        _findclose(hFind);
    }
#else
    DIR *d = opendir(dir);
    if (d != NULL) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strstr(de->d_name, ".json") != NULL &&
                (strstr(de->d_name, "benchmark_v") != NULL || strcmp(de->d_name, "latest.json") == 0) &&
                strstr(de->d_name, "test_output") == NULL && count < maxFiles) {
                snprintf(filePaths[count], 512u, "%s/%s", dir, de->d_name);
                count++;
            }
        }
        closedir(d);
    }
#endif
    return count;
}

static CEL_MAYBE_UNUSED int CompareRunsByDateDesc(const void *a, const void *b) {
    const PreviousRunData *ra = (const PreviousRunData *)a;
    const PreviousRunData *rb = (const PreviousRunData *)b;
    if (strcmp(ra->sourceFilename, "latest.json") == 0) { return -1; }
    if (strcmp(rb->sourceFilename, "latest.json") == 0) { return 1; }
    if (ra->timestamp > rb->timestamp) { return -1; }
    if (ra->timestamp < rb->timestamp) { return 1; }
    return 0;
}

static inline size_t BenchLoadAllHistoricalRuns(
    const char      *dir,
    PreviousRunData *outRuns,
    size_t           maxRuns)
{
    char   filePaths[64][512];
    size_t numFiles;
    size_t loaded = 0u;

    if (dir == NULL || outRuns == NULL || maxRuns == 0u) {
        return 0u;
    }
    numFiles = BenchScanHistoricalFiles(dir, filePaths, 64u);
    for (size_t i = 0u; i < numFiles && loaded < maxRuns; ++i) {
        if (BenchLoadRunFromJsonFile(filePaths[i], &outRuns[loaded])) {
            loaded++;
        }
    }
    if (loaded > 1u) {
        qsort(outRuns, loaded, sizeof(PreviousRunData), CompareRunsByDateDesc);
    }
    return loaded;
}

static inline bool BenchLoadPreviousResults(PreviousRunData *outData) {
    char primaryPath[256];
    if (outData == NULL) {
        return false;
    }
    memset(outData, 0, sizeof(PreviousRunData));
    snprintf(primaryPath, sizeof(primaryPath), "%s/latest.json", BenchGetOutputDir());
    {
        const char *candidatePaths[] = {
            primaryPath,
            "test/benchmark/out/latest.json",
            "benchmark/out/latest.json",
            "../../../test/benchmark/out/latest.json",
            "../../test/benchmark/out/latest.json",
            "../test/benchmark/out/latest.json"
        };
        const size_t candidateCount = sizeof(candidatePaths) / sizeof(candidatePaths[0]);
        for (size_t i = 0u; i < candidateCount; ++i) {
            if (BenchLoadRunFromJsonFile(candidatePaths[i], outData)) {
                return true;
            }
        }
    }
    return false;
}

static inline bool BenchSaveResultsJson(
    const BenchmarkResult *results,
    size_t                 count,
    const char            *extraFilename)
{
    char        isoDate[32];
    char        latestPath[256];
    time_t      now = time(NULL);
    const char *filenames[2];
    size_t      fileLimit = (extraFilename != NULL) ? 2u : 1u;

    BenchEnsureResultsDir();
    BenchGetIsoDate(isoDate, sizeof(isoDate));
    snprintf(latestPath, sizeof(latestPath), "%s/latest.json", BenchGetOutputDir());
    filenames[0] = latestPath;
    filenames[1] = extraFilename;

    for (size_t fIdx = 0u; fIdx < fileLimit; ++fIdx) {
        FILE *f;
        if (filenames[fIdx] == NULL) {
            continue;
        }
        f = fopen(filenames[fIdx], "w");
        if (f == NULL) {
            continue;
        }
        fprintf(f, "{\n");
        fprintf(f, "  \"cels_version\": {\n");
        fprintf(f, "    \"string\": \"%s\",\n", CELS_VERSION_STRING);
        fprintf(f, "    \"code\": %u,\n", (unsigned int)CELS_VERSION_CODE);
        fprintf(f, "    \"major\": %d,\n", CELS_VERSION_MAJOR);
        fprintf(f, "    \"minor\": %d,\n", CELS_VERSION_MINOR);
        fprintf(f, "    \"patch\": %d\n", CELS_VERSION_PATCH);
        fprintf(f, "  },\n");
        fprintf(f, "  \"metadata\": {\n");
        fprintf(f, "    \"timestamp\": %ld,\n", (long)now);
        fprintf(f, "    \"iso_date\": \"%s\",\n", isoDate);
#if defined(_WIN32)
        fprintf(f, "    \"os\": \"Windows\",\n");
#elif defined(__APPLE__)
        fprintf(f, "    \"os\": \"macOS\",\n");
#else
        fprintf(f, "    \"os\": \"Linux\",\n");
#endif
#if defined(__clang__)
        fprintf(f, "    \"compiler\": \"Clang %d.%d.%d\",\n", __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(__GNUC__)
        fprintf(f, "    \"compiler\": \"GCC %d.%d.%d\",\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
        fprintf(f, "    \"compiler\": \"ISO C99\",\n");
#endif
        fprintf(f, "    \"arch\": \"x86_64\"\n");
        fprintf(f, "  },\n");
        fprintf(f, "  \"benchmarks\": [\n");
        for (size_t i = 0u; i < count; ++i) {
            const BenchmarkResult *r = &results[i];
            fprintf(f, "    {\n");
            fprintf(f, "      \"name\": \"%s\",\n", r->name);
            fprintf(f, "      \"description\": \"%s\",\n", r->description);
            fprintf(f, "      \"sessions\": %zu,\n", r->sessions);
            fprintf(f, "      \"iterations\": %zu,\n", r->iterations);
            fprintf(f, "      \"total_time_ms\": %.3f,\n", r->totalTimeMs);
            fprintf(f, "      \"ops_per_sec\": %.1f,\n", r->opsPerSec);
            fprintf(f, "      \"latency_us\": {\n");
            fprintf(f, "        \"min\": %.2f,\n", r->latency.minUs);
            fprintf(f, "        \"mean\": %.2f,\n", r->latency.meanUs);
            fprintf(f, "        \"p50\": %.2f,\n", r->latency.p50Us);
            fprintf(f, "        \"p90\": %.2f,\n", r->latency.p90Us);
            fprintf(f, "        \"p95\": %.2f,\n", r->latency.p95Us);
            fprintf(f, "        \"p99\": %.2f,\n", r->latency.p99Us);
            fprintf(f, "        \"max\": %.2f\n", r->latency.maxUs);
            fprintf(f, "      },\n");
            fprintf(f, "      \"memory\": {\n");
            fprintf(f, "        \"active_groups_peak\": %u,\n", r->activeGroupsPeak);
            fprintf(f, "        \"data_arena_peak_bytes\": %u\n", r->dataArenaPeakBytes);
            fprintf(f, "      }\n");
            fprintf(f, "    }%s\n", (i + 1u < count) ? "," : "");
        }
        fprintf(f, "  ]\n");
        fprintf(f, "}\n");
        fclose(f);
    }
    return true;
}

#ifdef __cplusplus
}
#endif

#endif /* CELS_BENCH_JSON_H */
