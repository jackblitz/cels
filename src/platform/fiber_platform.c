/** @file fiber_platform.c
 * @brief Opaque stackful CelFiber coroutine context switching:
 *        Win32 Fibers, SysV x86_64 & AAPCS64 aarch64 assembly (ASan/TSan hooks),
 *        POSIX <ucontext.h> fallback, and freestanding stub when CELS_ENABLE_TASKS == 0.
 */
#define CELS_NO_KWARGS 1

#if defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS && !defined(_WIN32)
    #if !defined(__x86_64__) && !defined(__aarch64__)
        #ifndef _XOPEN_SOURCE
            #define _XOPEN_SOURCE 700
        #endif
        #ifdef __APPLE__
            #ifndef _DARWIN_C_SOURCE
                #define _DARWIN_C_SOURCE
            #endif
        #endif
    #endif
#endif

#include "fiber_internal.h"
#include "cels/base/error.h"
#include <stdlib.h>
#include <string.h>

#if !(defined(CELS_ENABLE_TASKS) && CELS_ENABLE_TASKS)

bool _CelFiberInitThread(void) { return false; }

CelFiber *_CelFiberCreate(CelFiberEntryFn fn, void *param, size_t commitBytes, size_t reserveBytes) {
    (void)fn;
    (void)param;
    (void)commitBytes;
    (void)reserveBytes;
    (void)CelError.report(
        CEL_ERR_STATE, "cels.task", cel_source_here(),
        "CelTask coroutines are disabled in this build (CELS_ENABLE_TASKS=0)");
    return NULL;
}

void      _CelFiberSwitch(CelFiber *targetFiber) { (void)targetFiber; }
void      _CelFiberDestroy(CelFiber *fiber) { (void)fiber; }
CelFiber *_CelFiberGetCurrent(void) { return NULL; }

#elif defined(_WIN32)

#ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0600
#endif
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

struct CelFiber {
    void *nativeFiber;
    bool  isThreadFiber;
};

static CEL_THREAD_LOCAL struct CelFiber s_tlsThreadFiber   = { NULL, true };
static CEL_THREAD_LOCAL bool            s_tlsFiberInitDone = false;

bool _CelFiberInitThread(void) {
    if (s_tlsFiberInitDone) {
        return true;
    }
    void *native = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiber(NULL);
    if (native == NULL) {
        native = GetCurrentFiber();
    }
    s_tlsThreadFiber.nativeFiber   = native;
    s_tlsThreadFiber.isThreadFiber = true;
    s_tlsFiberInitDone             = (native != NULL);
    return s_tlsFiberInitDone;
}

CelFiber *_CelFiberCreate(CelFiberEntryFn fn, void *param, size_t commitBytes, size_t reserveBytes) {
    if (fn == NULL || !_CelFiberInitThread()) {
        return NULL;
    }
    CelFiber *const fiber = (CelFiber *)calloc(1u, sizeof(CelFiber));
    if (fiber == NULL) {
        return NULL;
    }
    DWORD flags = 0u;
#ifdef FIBER_FLAG_FLOAT_SWITCH
    flags = FIBER_FLAG_FLOAT_SWITCH;
#endif
    fiber->isThreadFiber = false;
    fiber->nativeFiber   = CreateFiberEx(
        commitBytes > 0u ? commitBytes : 4096u,
        reserveBytes > 0u ? reserveBytes : 65536u,
        flags, (LPFIBER_START_ROUTINE)fn, param);
    if (fiber->nativeFiber == NULL) {
        free(fiber);
        return NULL;
    }
    return fiber;
}

void _CelFiberSwitch(CelFiber *targetFiber) {
    if (targetFiber != NULL && targetFiber->nativeFiber != NULL) {
        SwitchToFiber(targetFiber->nativeFiber);
    }
}

void _CelFiberDestroy(CelFiber *fiber) {
    if (fiber == NULL || fiber->isThreadFiber) {
        return;
    }
    if (fiber->nativeFiber != NULL) {
        DeleteFiber(fiber->nativeFiber);
    }
    free(fiber);
}

CelFiber *_CelFiberGetCurrent(void) {
    if (!s_tlsFiberInitDone) {
        (void)_CelFiberInitThread();
    }
    return &s_tlsThreadFiber;
}

#elif defined(__x86_64__) || defined(__aarch64__)

#if defined(__SANITIZE_ADDRESS__)
    #define CEL_FIBER_HAS_ASAN 1
#elif defined(__has_feature)
    #if __has_feature(address_sanitizer)
        #define CEL_FIBER_HAS_ASAN 1
    #endif
#endif

#if defined(__SANITIZE_THREAD__)
    #define CEL_FIBER_HAS_TSAN 1
#elif defined(__has_feature)
    #if __has_feature(thread_sanitizer)
        #define CEL_FIBER_HAS_TSAN 1
    #endif
#endif

#ifdef CEL_FIBER_HAS_ASAN
void __sanitizer_start_switch_fiber(void **fake_stack_save, const void *bottom, size_t size);
void __sanitizer_finish_switch_fiber(void *fake_stack_save, const void **bottom_old, size_t *size_old);
#endif

#ifdef CEL_FIBER_HAS_TSAN
void *__tsan_get_current_fiber(void);
void *__tsan_create_fiber(unsigned flags);
void  __tsan_destroy_fiber(void *fiber);
void  __tsan_switch_to_fiber(void *fiber, unsigned flags);
#endif

#ifdef __APPLE__
    #define CEL_ASM_SYM(name) "_" #name
#else
    #define CEL_ASM_SYM(name) #name
#endif

#if defined(__x86_64__)
typedef struct CelArchFiberCtx {
    void    *rsp, *rbp, *rbx, *r12, *r13, *r14, *r15;
    uint32_t mxcsr;
    uint16_t fpucw;
    uint16_t _pad;
} CelArchFiberCtx;

extern void _cel_fiber_asm_switch(CelArchFiberCtx *from, const CelArchFiberCtx *to);
extern void _cel_fiber_asm_init_sp(void **outRsp, void *stackTop);

__asm__(
    ".text\n"
    ".globl " CEL_ASM_SYM(_cel_fiber_asm_switch) "\n"
    CEL_ASM_SYM(_cel_fiber_asm_switch) ":\n"
    "    movq %rsp, 0(%rdi); movq %rbp, 8(%rdi); movq %rbx, 16(%rdi)\n"
    "    movq %r12, 24(%rdi); movq %r13, 32(%rdi); movq %r14, 40(%rdi); movq %r15, 48(%rdi)\n"
    "    stmxcsr 56(%rdi); fnstcw 60(%rdi)\n"
    "    movq 0(%rsi), %rsp; movq 8(%rsi), %rbp; movq 16(%rsi), %rbx\n"
    "    movq 24(%rsi), %r12; movq 32(%rsi), %r13; movq 40(%rsi), %r14; movq 48(%rsi), %r15\n"
    "    ldmxcsr 56(%rsi); fldcw 60(%rsi); ret\n"
    ".Lcel_fiber_entry:\n"
    "    xorq %rbp, %rbp; movq %r12, %rdi\n"
    "    call " CEL_ASM_SYM(_cel_fiber_boot_c) "\n"
    "    ud2\n"
    ".globl " CEL_ASM_SYM(_cel_fiber_asm_init_sp) "\n"
    CEL_ASM_SYM(_cel_fiber_asm_init_sp) ":\n"
    "    leaq .Lcel_fiber_entry(%rip), %rax; subq $8, %rsi\n"
    "    movq %rax, 0(%rsi); movq %rsi, 0(%rdi); ret\n"
);

#elif defined(__aarch64__)
typedef struct CelArchFiberCtx {
    uint64_t x[12];
    uint64_t sp;
    uint64_t d[8];
} CelArchFiberCtx;

extern void _cel_fiber_asm_switch(CelArchFiberCtx *from, const CelArchFiberCtx *to);
extern void _cel_fiber_asm_init_sp(CelArchFiberCtx *ctx, void *stackTop, void *selfPtr);

__asm__(
    ".text\n"
    ".globl " CEL_ASM_SYM(_cel_fiber_asm_switch) "\n"
    CEL_ASM_SYM(_cel_fiber_asm_switch) ":\n"
    "    stp x19, x20, [x0, #0];  stp x21, x22, [x0, #16]; stp x23, x24, [x0, #32]\n"
    "    stp x25, x26, [x0, #48]; stp x27, x28, [x0, #64]; stp x29, x30, [x0, #80]\n"
    "    mov x9, sp; str x9, [x0, #96]\n"
    "    stp d8, d9, [x0, #104]; stp d10, d11, [x0, #120]; stp d12, d13, [x0, #136]; stp d14, d15, [x0, #152]\n"
    "    ldp x19, x20, [x1, #0];  ldp x21, x22, [x1, #16]; ldp x23, x24, [x1, #32]\n"
    "    ldp x25, x26, [x1, #48]; ldp x27, x28, [x1, #64]; ldp x29, x30, [x1, #80]\n"
    "    ldr x9, [x1, #96]; mov sp, x9\n"
    "    ldp d8, d9, [x1, #104]; ldp d10, d11, [x1, #120]; ldp d12, d13, [x1, #136]; ldp d14, d15, [x1, #152]\n"
    "    ret\n"
    "1:\n"
    "    mov x29, #0; mov x0, x19\n"
    "    bl " CEL_ASM_SYM(_cel_fiber_boot_c) "\n"
    "    brk #1\n"
    ".globl " CEL_ASM_SYM(_cel_fiber_asm_init_sp) "\n"
    CEL_ASM_SYM(_cel_fiber_asm_init_sp) ":\n"
    "    adr x9, 1b; str x2, [x0, #0]; str xzr, [x0, #80]; str x9, [x0, #88]; str x1, [x0, #96]; ret\n"
);
#endif

struct CelFiber {
    CelArchFiberCtx ctx;
    CelFiberEntryFn fn;
    void           *param;
    uint8_t        *stackBase;
    size_t          stackSize;
    bool            isThreadFiber;
#ifdef CEL_FIBER_HAS_ASAN
    void           *asanFakeStack;
    const void     *asanStackBottom;
    size_t          asanStackSize;
#endif
#ifdef CEL_FIBER_HAS_TSAN
    void           *tsanFiber;
#endif
};

static CEL_THREAD_LOCAL struct CelFiber  s_tlsThreadFiber;
static CEL_THREAD_LOCAL bool             s_tlsFiberInitDone = false;
static CEL_THREAD_LOCAL struct CelFiber *s_tlsCurrentFiber  = NULL;
#ifdef CEL_FIBER_HAS_ASAN
static CEL_THREAD_LOCAL struct CelFiber *s_tlsPrevFiber     = NULL;
#endif

bool _CelFiberInitThread(void) {
    if (!s_tlsFiberInitDone) {
        memset(&s_tlsThreadFiber, 0, sizeof(s_tlsThreadFiber));
        s_tlsThreadFiber.isThreadFiber = true;
#ifdef CEL_FIBER_HAS_TSAN
        s_tlsThreadFiber.tsanFiber = __tsan_get_current_fiber();
#endif
        s_tlsCurrentFiber  = &s_tlsThreadFiber;
        s_tlsFiberInitDone = true;
    }
    return true;
}

void _cel_fiber_boot_c(CelFiber *self);
void _cel_fiber_boot_c(CelFiber *self) {
#ifdef CEL_FIBER_HAS_ASAN
    if (s_tlsPrevFiber != NULL) {
        __sanitizer_finish_switch_fiber(
            NULL, &s_tlsPrevFiber->asanStackBottom, &s_tlsPrevFiber->asanStackSize);
    }
#endif
    if (self != NULL && self->fn != NULL) {
        self->fn(self->param);
    }
    for (;;) {
        _CelFiberSwitch(&s_tlsThreadFiber);
    }
}

CelFiber *_CelFiberCreate(CelFiberEntryFn fn, void *param, size_t commitBytes, size_t reserveBytes) {
    (void)commitBytes;
    if (fn == NULL || !_CelFiberInitThread()) {
        return NULL;
    }
    const size_t stackSize  = (reserveBytes >= 16384u) ? ((reserveBytes + 63u) & ~(size_t)63u) : 65536u;
    const size_t headerSize = (sizeof(CelFiber) + 63u) & ~(size_t)63u;
    uint8_t *const raw = (uint8_t *)calloc(1u, headerSize + stackSize + 64u);
    if (raw == NULL) {
        return NULL;
    }

    CelFiber *const fiber        = (CelFiber *)(void *)raw;
    const uintptr_t alignedStack = (((uintptr_t)(raw + headerSize)) + 63u) & ~(uintptr_t)63u;
    fiber->fn            = fn;
    fiber->param         = param;
    fiber->stackBase     = (uint8_t *)alignedStack;
    fiber->stackSize     = stackSize;
    fiber->isThreadFiber = false;

#ifdef CEL_FIBER_HAS_ASAN
    fiber->asanFakeStack   = NULL;
    fiber->asanStackBottom = fiber->stackBase;
    fiber->asanStackSize   = fiber->stackSize;
#endif
#ifdef CEL_FIBER_HAS_TSAN
    fiber->tsanFiber = __tsan_create_fiber(0u);
#endif

    uint8_t *const stackTop = (uint8_t *)(((uintptr_t)fiber->stackBase + stackSize) & ~(uintptr_t)15u);
#if defined(__x86_64__)
    __asm__ __volatile__ ("stmxcsr %0\n\tfnstcw %1" : "=m"(fiber->ctx.mxcsr), "=m"(fiber->ctx.fpucw));
    fiber->ctx.r12 = fiber;
    _cel_fiber_asm_init_sp(&fiber->ctx.rsp, stackTop);
#elif defined(__aarch64__)
    _cel_fiber_asm_init_sp(&fiber->ctx, stackTop, fiber);
#endif
    return fiber;
}

void _CelFiberSwitch(CelFiber *targetFiber) {
    if (targetFiber == NULL) {
        return;
    }
    if (!s_tlsFiberInitDone) {
        (void)_CelFiberInitThread();
    }
    CelFiber *const prev = (s_tlsCurrentFiber != NULL) ? s_tlsCurrentFiber : &s_tlsThreadFiber;
    if (prev == targetFiber) {
        return;
    }
    s_tlsCurrentFiber = targetFiber;
#ifdef CEL_FIBER_HAS_ASAN
    s_tlsPrevFiber = prev;
    __sanitizer_start_switch_fiber(
        &prev->asanFakeStack, targetFiber->asanStackBottom, targetFiber->asanStackSize);
#endif
#ifdef CEL_FIBER_HAS_TSAN
    if (targetFiber->tsanFiber != NULL) {
        __tsan_switch_to_fiber(targetFiber->tsanFiber, 0u);
    }
#endif
    _cel_fiber_asm_switch(&prev->ctx, &targetFiber->ctx);
#ifdef CEL_FIBER_HAS_ASAN
    if (s_tlsPrevFiber != NULL) {
        __sanitizer_finish_switch_fiber(
            s_tlsCurrentFiber->asanFakeStack,
            &s_tlsPrevFiber->asanStackBottom,
            &s_tlsPrevFiber->asanStackSize);
    }
#endif
}

void _CelFiberDestroy(CelFiber *fiber) {
    if (fiber == NULL || fiber->isThreadFiber) {
        return;
    }
#ifdef CEL_FIBER_HAS_TSAN
    if (fiber->tsanFiber != NULL) {
        __tsan_destroy_fiber(fiber->tsanFiber);
    }
#endif
    free(fiber);
}

CelFiber *_CelFiberGetCurrent(void) {
    if (!s_tlsFiberInitDone) {
        (void)_CelFiberInitThread();
    }
    return (s_tlsCurrentFiber != NULL) ? s_tlsCurrentFiber : &s_tlsThreadFiber;
}

#else

#include <ucontext.h>

struct CelFiber {
    ucontext_t      ctx;
    CelFiberEntryFn fn;
    void           *param;
    bool            isThreadFiber;
};

static CEL_THREAD_LOCAL struct CelFiber  s_tlsThreadFiber;
static CEL_THREAD_LOCAL bool             s_tlsFiberInitDone = false;
static CEL_THREAD_LOCAL struct CelFiber *s_tlsCurrentFiber  = NULL;

bool _CelFiberInitThread(void) {
    if (!s_tlsFiberInitDone) {
        memset(&s_tlsThreadFiber, 0, sizeof(s_tlsThreadFiber));
        s_tlsThreadFiber.isThreadFiber = true;
        s_tlsCurrentFiber              = &s_tlsThreadFiber;
        s_tlsFiberInitDone             = true;
    }
    return true;
}

static void _CelUcontextTrampoline(uint32_t low, uint32_t high) {
#if UINTPTR_MAX > 0xFFFFFFFFu
    const uintptr_t addr = (uintptr_t)low | ((uintptr_t)high << 32u);
#else
    (void)high;
    const uintptr_t addr = (uintptr_t)low;
#endif
    CelFiber *const self = (CelFiber *)addr;
    if (self != NULL && self->fn != NULL) {
        self->fn(self->param);
    }
    for (;;) {
        _CelFiberSwitch(&s_tlsThreadFiber);
    }
}

CelFiber *_CelFiberCreate(CelFiberEntryFn fn, void *param, size_t commitBytes, size_t reserveBytes) {
    (void)commitBytes;
    if (fn == NULL || !_CelFiberInitThread()) {
        return NULL;
    }
    const size_t stackSize  = (reserveBytes >= 16384u) ? reserveBytes : 65536u;
    const size_t headerSize = (sizeof(CelFiber) + 63u) & ~(size_t)63u;
    uint8_t *const raw = (uint8_t *)calloc(1u, headerSize + stackSize);
    if (raw == NULL) {
        return NULL;
    }
    CelFiber *const fiber = (CelFiber *)(void *)raw;
    fiber->fn             = fn;
    fiber->param          = param;
    fiber->isThreadFiber  = false;
    if (getcontext(&fiber->ctx) != 0) {
        free(raw);
        return NULL;
    }
    fiber->ctx.uc_stack.ss_sp    = raw + headerSize;
    fiber->ctx.uc_stack.ss_size  = stackSize;
    fiber->ctx.uc_stack.ss_flags = 0;
    fiber->ctx.uc_link           = &s_tlsThreadFiber.ctx;

    const uintptr_t ptr  = (uintptr_t)fiber;
    const uint32_t  low  = (uint32_t)(ptr & 0xFFFFFFFFu);
#if UINTPTR_MAX > 0xFFFFFFFFu
    const uint32_t  high = (uint32_t)((ptr >> 32u) & 0xFFFFFFFFu);
#else
    const uint32_t  high = 0u;
#endif
    makecontext(&fiber->ctx, (void (*)(void))_CelUcontextTrampoline, 2, low, high);
    return fiber;
}

void _CelFiberSwitch(CelFiber *targetFiber) {
    if (targetFiber == NULL) {
        return;
    }
    CelFiber *const prev = (s_tlsCurrentFiber != NULL) ? s_tlsCurrentFiber : &s_tlsThreadFiber;
    if (prev == targetFiber) {
        return;
    }
    s_tlsCurrentFiber = targetFiber;
    (void)swapcontext(&prev->ctx, &targetFiber->ctx);
}

void _CelFiberDestroy(CelFiber *fiber) {
    if (fiber != NULL && !fiber->isThreadFiber) {
        free(fiber);
    }
}

CelFiber *_CelFiberGetCurrent(void) {
    if (!s_tlsFiberInitDone) {
        (void)_CelFiberInitThread();
    }
    return (s_tlsCurrentFiber != NULL) ? s_tlsCurrentFiber : &s_tlsThreadFiber;
}

#endif
