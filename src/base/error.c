/** @file error.c
 * @brief Thread-local quiet CelError implementation and magic-tagged cel_auto dispatch table.
 */
#include "cels/base/error.h"

#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Quiet Thread-Local Error Recorder
 * ============================================================================ */

static CEL_THREAD_LOCAL CelErrorRecord s_tlsError = {
    CEL_OK,
    "",
    { NULL, 0u, 0u },
    ""
};

CelResult _CelErrorReportV(
    CelResult    code,
    const char  *domain,
    CelSourceLoc loc,
    const char  *fmt,
    va_list      args)
{
    if (code == CEL_OK) {
        return CEL_OK;
    }

    s_tlsError.code   = code;
    s_tlsError.domain = (domain != NULL && domain[0] != '\0') ? domain : "<unknown>";
    s_tlsError.loc    = loc;

    if (fmt == NULL || fmt[0] == '\0') {
        memcpy(s_tlsError.message, "<empty error>", 14u);
    } else {
        const int written = vsnprintf(s_tlsError.message, sizeof(s_tlsError.message), fmt, args);
        if (written < 0) {
            memcpy(s_tlsError.message, "<format error>", 15u);
        } else if (written == 0 || s_tlsError.message[0] == '\0') {
            memcpy(s_tlsError.message, "<empty error>", 14u);
        }
        s_tlsError.message[sizeof(s_tlsError.message) - 1u] = '\0';
    }

    return code;
}

CelResult _CelErrorReport(
    CelResult    code,
    const char  *domain,
    CelSourceLoc loc,
    const char  *fmt,
    ...)
{
    va_list args;
    va_start(args, fmt);
    const CelResult res = _CelErrorReportV(code, domain, loc, fmt, args);
    va_end(args);
    return res;
}

const CelErrorRecord *_CelErrorLast(void) {
    return &s_tlsError;
}

CelResult _CelErrorCode(void) {
    return s_tlsError.code;
}

const char *_CelErrorMessage(void) {
    return s_tlsError.message;
}

const char *_CelErrorName(CelResult code) {
    switch (code) {
        case CEL_OK:                   return "CEL_OK";
        case CEL_ERR_INVALID_ARG:      return "CEL_ERR_INVALID_ARG";
        case CEL_ERR_OUT_OF_MEMORY:    return "CEL_ERR_OUT_OF_MEMORY";
        case CEL_ERR_CAPACITY:         return "CEL_ERR_CAPACITY";
        case CEL_ERR_NOT_FOUND:        return "CEL_ERR_NOT_FOUND";
        case CEL_ERR_STATE:            return "CEL_ERR_STATE";
        case CEL_ERR_SCHEMA:           return "CEL_ERR_SCHEMA";
        case CEL_ERR_IO:               return "CEL_ERR_IO";
        case CEL_ERR_TIMEOUT:          return "CEL_ERR_TIMEOUT";
        case CEL_ERR_THREAD:           return "CEL_ERR_THREAD";
        case CEL_ERR_OUT_OF_BOUNDS:    return "CEL_ERR_OUT_OF_BOUNDS";
        case CEL_ERR_ALREADY_EXISTS:   return "CEL_ERR_ALREADY_EXISTS";
        case CEL_ERR_CORRUPT_DATA:     return "CEL_ERR_CORRUPT_DATA";
        case CEL_ERR_DID_NOT_CONVERGE: return "CEL_ERR_DID_NOT_CONVERGE";
        case CEL_ERR_UNSUPPORTED:      return "CEL_ERR_UNSUPPORTED";
        default:                       return "CEL_ERR_UNKNOWN";
    }
}

void _CelErrorClear(void) {
    s_tlsError.code      = CEL_OK;
    s_tlsError.domain    = "";
    s_tlsError.loc.file  = NULL;
    s_tlsError.loc.line  = 0u;
    s_tlsError.loc.column = 0u;
    s_tlsError.message[0] = '\0';
}

void _CelErrorPrint(void) {
    if (s_tlsError.code == CEL_OK) {
        return;
    }
    const char *const dom  = (s_tlsError.domain != NULL && s_tlsError.domain[0] != '\0')
                                 ? s_tlsError.domain
                                 : "<unknown>";
    const char *const file = (s_tlsError.loc.file != NULL) ? s_tlsError.loc.file : "<unknown>";
    fprintf(stderr, "[%s] (%s) %s:%u: %s\n",
            _CelErrorName(s_tlsError.code),
            dom,
            file,
            s_tlsError.loc.line,
            s_tlsError.message);
    fflush(stderr);
}

const CelErrorApi CelError = CEL_ERROR_API_INIT;

/* ============================================================================
 * Magic-Tagged cel_auto Polymorphic Cleanup Hook Table
 * ============================================================================ */

#define CEL_AUTO_HOOK_CAPACITY 16u
#define CEL_AUTO_HOOK_PENDING  0xFFFFFFFFu

typedef struct CelAutoHookSlot {
    uint32_t         magic;
    CelAutoCleanupFn fn;
} CelAutoHookSlot;

static CelAutoHookSlot s_autoHooks[CEL_AUTO_HOOK_CAPACITY];

void cel_detail_register_auto_hook(uint32_t magic, CelAutoCleanupFn fn) {
    if (magic == 0u || magic == CEL_AUTO_HOOK_PENDING || fn == NULL) {
        return;
    }
    for (uint32_t i = 0u; i < CEL_AUTO_HOOK_CAPACITY; ++i) {
        const uint32_t slotMagic = __atomic_load_n(&s_autoHooks[i].magic, __ATOMIC_ACQUIRE);
        if (slotMagic == magic) {
            __atomic_store_n(&s_autoHooks[i].fn, fn, __ATOMIC_RELEASE);
            return;
        }
        if (slotMagic == 0u) {
            uint32_t expected = 0u;
            if (__atomic_compare_exchange_n(
                    &s_autoHooks[i].magic, &expected, CEL_AUTO_HOOK_PENDING, false,
                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                __atomic_store_n(&s_autoHooks[i].fn, fn, __ATOMIC_RELEASE);
                __atomic_store_n(&s_autoHooks[i].magic, magic, __ATOMIC_RELEASE);
                return;
            }
            if (expected == magic) {
                __atomic_store_n(&s_autoHooks[i].fn, fn, __ATOMIC_RELEASE);
                return;
            }
        }
    }
}

void cel_detail_register_auto_hooks(
    uint32_t         sessionMagic,
    CelAutoCleanupFn sessionFn,
    uint32_t         engineMagic,
    CelAutoCleanupFn engineFn)
{
    cel_detail_register_auto_hook(sessionMagic, sessionFn);
    cel_detail_register_auto_hook(engineMagic, engineFn);
}

void cel_detail_auto_cleanup(void *ptr) {
    if (ptr == NULL) {
        return;
    }
    uint32_t magic = 0u;
    memcpy(&magic, ptr, sizeof(uint32_t));
    if (magic == 0u || magic == CEL_AUTO_HOOK_PENDING) {
        return;
    }
    for (uint32_t i = 0u; i < CEL_AUTO_HOOK_CAPACITY; ++i) {
        const uint32_t slotMagic = __atomic_load_n(&s_autoHooks[i].magic, __ATOMIC_ACQUIRE);
        if (slotMagic == magic) {
            const CelAutoCleanupFn fn = __atomic_load_n(&s_autoHooks[i].fn, __ATOMIC_ACQUIRE);
            if (fn != NULL) {
                fn(ptr);
            }
            return;
        }
    }
}
