/** @file thread_platform.c
 * @brief Opaque 64B CelMutex & CelThread implementation (POSIX pthread / Win32,
 *        plus zero-OS-header freestanding fallback when CELS_ENABLE_THREADS == 0).
 */
#define CELS_NO_KWARGS 1

#if (!defined(CELS_FREESTANDING) || !CELS_FREESTANDING) && !defined(_WIN32)
    #ifndef _POSIX_C_SOURCE
        #define _POSIX_C_SOURCE 200809L
    #endif
#endif

#include "thread_internal.h"
#include <string.h>

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
        #ifndef WIN32_LEAN_AND_MEAN
            #define WIN32_LEAN_AND_MEAN
        #endif
        #include <windows.h>
    #else
        #include <pthread.h>
        #include <time.h>
    #endif
#endif

/* ============================================================================
 * Internal Opaque Handle Overlays (Verified <= 64 Bytes at Compile Time)
 * ============================================================================ */

typedef struct CelMutexImpl {
    uint32_t magic;
    uint32_t isLocked;
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    CRITICAL_SECTION cs;
    #else
    pthread_mutex_t mtx;
    #endif
#endif
} CelMutexImpl;

CEL_STATIC_ASSERT(sizeof(CelMutexImpl) <= sizeof(CelMutex), cel_mutex_impl_fits_64);

typedef struct CelThreadImpl {
    uint32_t    magic;
    uint32_t    isRunning;
    CelThreadFn userFn;
    void       *userData;
    CelEngine  *boundEngine;
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    HANDLE handle;
    #else
    pthread_t handle;
    #endif
#endif
} CelThreadImpl;

CEL_STATIC_ASSERT(sizeof(CelThreadImpl) <= sizeof(CelThread), cel_thread_impl_fits_64);

static void _CelMutexAutoDropHook(void *ptr) {
    _CelMutexDestroy((CelMutex *)ptr);
}

static void _CelThreadAutoDropHook(void *ptr) {
    _CelThreadJoin((CelThread *)ptr);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((constructor))
static void _CelThreadRegisterAutoHooksCtor(void) {
    cel_detail_register_auto_hook(CEL_MUTEX_MAGIC, _CelMutexAutoDropHook);
    cel_detail_register_auto_hook(CEL_THREAD_MAGIC, _CelThreadAutoDropHook);
}
#endif

static void _CelEnsureThreadAutoHooks(void) {
    static uint32_t s_registered = 0u;
    if (__atomic_load_n(&s_registered, __ATOMIC_ACQUIRE) == 0u) {
        cel_detail_register_auto_hook(CEL_MUTEX_MAGIC, _CelMutexAutoDropHook);
        cel_detail_register_auto_hook(CEL_THREAD_MAGIC, _CelThreadAutoDropHook);
        __atomic_store_n(&s_registered, 1u, __ATOMIC_RELEASE);
    }
}

uint32_t _CelPlatformCurrentThreadToken(void) {
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    static uint32_t                  s_nextToken = 1u;
    static CEL_THREAD_LOCAL uint32_t s_tlsToken  = 0u;
    if (s_tlsToken == 0u) {
        s_tlsToken = __atomic_fetch_add(&s_nextToken, 1u, __ATOMIC_RELAXED);
        if (s_tlsToken == 0u) {
            s_tlsToken = 1u;
        }
    }
    return s_tlsToken;
#else
    return 1u;
#endif
}

/* ============================================================================
 * CelMutex Operations
 * ============================================================================ */

CelResult _CelMutexInit(CelMutex *mutex) {
    if (mutex == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.mutex", cel_source_here(),
            "Cel.Mutex.init requires a non-NULL CelMutex pointer");
    }
    _CelEnsureThreadAutoHooks();
    memset(mutex, 0, sizeof(*mutex));
    CelMutexImpl *const impl = (CelMutexImpl *)(void *)mutex->opaque;
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    InitializeCriticalSection(&impl->cs);
    #else
    if (pthread_mutex_init(&impl->mtx, NULL) != 0) {
        return CelError.report(
            CEL_ERR_THREAD, "cels.mutex", cel_source_here(),
            "pthread_mutex_init failed");
    }
    #endif
#endif
    impl->magic    = CEL_MUTEX_MAGIC;
    impl->isLocked = 0u;
    return CEL_OK;
}

void _CelMutexDestroy(CelMutex *mutex) {
    if (mutex == NULL) {
        return;
    }
    CelMutexImpl *const impl = (CelMutexImpl *)(void *)mutex->opaque;
    if (impl->magic != CEL_MUTEX_MAGIC) {
        return;
    }
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    DeleteCriticalSection(&impl->cs);
    #else
    (void)pthread_mutex_destroy(&impl->mtx);
    #endif
#endif
    memset(mutex, 0, sizeof(*mutex));
}

void _CelMutexLock(CelMutex *mutex) {
    if (mutex == NULL) {
        return;
    }
    CelMutexImpl *const impl = (CelMutexImpl *)(void *)mutex->opaque;
    if (impl->magic != CEL_MUTEX_MAGIC) {
        return;
    }
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    EnterCriticalSection(&impl->cs);
    #else
    (void)pthread_mutex_lock(&impl->mtx);
    #endif
#endif
    impl->isLocked = 1u;
}

void _CelMutexUnlock(CelMutex *mutex) {
    if (mutex == NULL) {
        return;
    }
    CelMutexImpl *const impl = (CelMutexImpl *)(void *)mutex->opaque;
    if (impl->magic != CEL_MUTEX_MAGIC) {
        return;
    }
    impl->isLocked = 0u;
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    LeaveCriticalSection(&impl->cs);
    #else
    (void)pthread_mutex_unlock(&impl->mtx);
    #endif
#endif
}

/* ============================================================================
 * CelThread Spawn / Join / Monotonic Clock / Sleep
 * ============================================================================ */

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
static DWORD WINAPI _CelWin32ThreadTrampoline(LPVOID arg) {
    CelThreadImpl *const impl = (CelThreadImpl *)arg;
    if (impl != NULL) {
        _CelEngineBindCurrentThread(impl->boundEngine);
        if (impl->userFn != NULL) {
            impl->userFn(impl->userData);
        }
        _CelEngineBindCurrentThread(NULL);
    }
    return 0u;
}
    #else
static void *_CelPosixThreadTrampoline(void *arg) {
    CelThreadImpl *const impl = (CelThreadImpl *)arg;
    if (impl != NULL) {
        _CelEngineBindCurrentThread(impl->boundEngine);
        if (impl->userFn != NULL) {
            impl->userFn(impl->userData);
        }
        _CelEngineBindCurrentThread(NULL);
    }
    return NULL;
}
    #endif
#endif

CelResult _CelPlatformThreadSpawnForEngine(
    CelEngine   *boundEngine,
    CelThread   *outThread,
    CelThreadFn  fn,
    void        *userData)
{
    if (outThread == NULL || fn == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.thread", cel_source_here(),
            "Thread spawn requires non-NULL outThread and entry function");
    }
    memset(outThread, 0, sizeof(*outThread));

#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    _CelEnsureThreadAutoHooks();
    CelThreadImpl *const impl = (CelThreadImpl *)(void *)outThread->opaque;
    impl->magic       = CEL_THREAD_MAGIC;
    impl->isRunning   = 1u;
    impl->userFn      = fn;
    impl->userData    = userData;
    impl->boundEngine = boundEngine;

    #if defined(_WIN32)
    impl->handle = CreateThread(NULL, 0u, _CelWin32ThreadTrampoline, impl, 0u, NULL);
    if (impl->handle == NULL) {
        memset(outThread, 0, sizeof(*outThread));
        return CelError.report(
            CEL_ERR_THREAD, "cels.thread", cel_source_here(), "Win32 CreateThread failed");
    }
    #else
    if (pthread_create(&impl->handle, NULL, _CelPosixThreadTrampoline, impl) != 0) {
        memset(outThread, 0, sizeof(*outThread));
        return CelError.report(
            CEL_ERR_THREAD, "cels.thread", cel_source_here(), "pthread_create failed");
    }
    #endif
    return CEL_OK;
#else
    (void)boundEngine;
    (void)userData;
    return CelError.report(
        CEL_ERR_UNSUPPORTED, "cels.thread", cel_source_here(),
        "Threading is disabled in this build (CELS_ENABLE_THREADS=0)");
#endif
}

CelResult _CelThreadSpawn(CelThread *outThread, CelThreadFn fn, void *userData) {
    return _CelPlatformThreadSpawnForEngine(_CelEngineCurrent(), outThread, fn, userData);
}

void _CelThreadJoin(CelThread *thread) {
    if (thread == NULL) {
        return;
    }
    CelThreadImpl *const impl = (CelThreadImpl *)(void *)thread->opaque;
    if (impl->magic != CEL_THREAD_MAGIC || impl->isRunning == 0u) {
        return;
    }
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    if (impl->handle != NULL) {
        WaitForSingleObject(impl->handle, INFINITE);
        CloseHandle(impl->handle);
        impl->handle = NULL;
    }
    #else
    (void)pthread_join(impl->handle, NULL);
    #endif
#endif
    memset(thread, 0, sizeof(*thread));
}

void _CelThreadSleepMs(uint32_t ms) {
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    Sleep((DWORD)ms);
    #else
    struct timespec ts;
    ts.tv_sec  = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    (void)nanosleep(&ts, NULL);
    #endif
#else
    (void)ms;
#endif
}

double _CelThreadMonotonicMs(void) {
#if defined(CELS_ENABLE_THREADS) && CELS_ENABLE_THREADS
    #if defined(_WIN32)
    LARGE_INTEGER freq;
    LARGE_INTEGER counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return ((double)counter.QuadPart * 1000.0) / (double)freq.QuadPart;
    #else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return ((double)ts.tv_sec * 1000.0) + ((double)ts.tv_nsec / 1000000.0);
    }
    return 0.0;
    #endif
#else
    return 0.0;
#endif
}
