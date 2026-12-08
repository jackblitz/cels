/** @file format.c
 * @brief 256 KiB thread-local virtual scratch text ring formatting,
 *        all-or-nothing fixed-buffer formatting, and arena string retention.
 */
#include "cels/text/format.h"

#include <stdio.h>

static CEL_THREAD_LOCAL CelMem s_tlsTextRing;

static char *_CelAllocTextRing(size_t neededBytes) {
    if (neededBytes == 0u || neededBytes > CEL_STRING_SCRATCH_MAX_BYTES) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.string", cel_source_here(),
            "Transient string (%zu bytes) exceeds 16 KiB TLS scratch ring slot cap; use CelString.formatTo",
            neededBytes);
        return NULL;
    }

    if (s_tlsTextRing.magic != CEL_MEM_MAGIC ||
        s_tlsTextRing.mode == (uint32_t)CEL_MEM_UNINITIALIZED) {
        s_tlsTextRing = CelMemory.createWithMax(CEL_STRING_SCRATCH_RING_BYTES);
        if (s_tlsTextRing.magic != CEL_MEM_MAGIC) {
            return NULL;
        }
    }

    const size_t alignedOffset = (s_tlsTextRing.offset + 15u) & ~(size_t)15u;
    if (alignedOffset > s_tlsTextRing.capacity ||
        neededBytes > (s_tlsTextRing.capacity - alignedOffset)) {
        /* Wrap ring watermark back to 0 while keeping committed 64 KiB pages warm */
        s_tlsTextRing.offset = 0u;
    }

    return (char *)CelMemory.allocAligned(&s_tlsTextRing, neededBytes, 16u);
}

CelStr _CelStrFormatV(const char *fmt, va_list args) {
    if (fmt == NULL) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "CelString.formatV requires a non-NULL format string");
        return CEL_LITERAL(CelStr, NULL, 0u);
    }

    va_list measureArgs;
    va_copy(measureArgs, args);
    const int measured = vsnprintf(NULL, 0u, fmt, measureArgs);
    va_end(measureArgs);

    if (measured < 0) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "vsnprintf measurement failed for format string");
        return CEL_LITERAL(CelStr, NULL, 0u);
    }

    const size_t needed = (size_t)measured + 1u;
    char *const  dst    = _CelAllocTextRing(needed);
    if (dst == NULL) {
        return CEL_LITERAL(CelStr, NULL, 0u);
    }

    (void)vsnprintf(dst, needed, fmt, args);
    dst[measured] = '\0';
    return CEL_LITERAL(CelStr, dst, (size_t)measured);
}

CelStr _CelStrFormat(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const CelStr result = _CelStrFormatV(fmt, args);
    va_end(args);
    return result;
}

CelStr _CelStrFormatTo(CelMem *memOrNull, const char *fmt, ...) {
    if (fmt == NULL) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "CelString.formatTo requires a non-NULL format string");
        return CEL_LITERAL(CelStr, NULL, 0u);
    }

    va_list args;
    va_start(args, fmt);

    va_list measureArgs;
    va_copy(measureArgs, args);
    const int measured = vsnprintf(NULL, 0u, fmt, measureArgs);
    va_end(measureArgs);

    if (measured < 0) {
        va_end(args);
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "vsnprintf measurement failed in CelString.formatTo");
        return CEL_LITERAL(CelStr, NULL, 0u);
    }

    const size_t needed = (size_t)measured + 1u;
    char *const  dst    = (char *)CelMemory.alloc(memOrNull, needed);
    if (dst == NULL) {
        va_end(args);
        return CEL_LITERAL(CelStr, NULL, 0u);
    }

    (void)vsnprintf(dst, needed, fmt, args);
    va_end(args);
    dst[measured] = '\0';
    return CEL_LITERAL(CelStr, dst, (size_t)measured);
}

CelResult _CelStrFormatInto(char *outBuf, size_t capacity, const char *fmt, ...) {
    if (outBuf == NULL || capacity == 0u || fmt == NULL) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "CelString.formatInto requires non-NULL outBuf, capacity > 0, and non-NULL fmt");
    }

    va_list args;
    va_start(args, fmt);

    va_list measureArgs;
    va_copy(measureArgs, args);
    const int measured = vsnprintf(NULL, 0u, fmt, measureArgs);
    va_end(measureArgs);

    if (measured < 0) {
        va_end(args);
        outBuf[0] = '\0';
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "vsnprintf failed in CelString.formatInto");
    }

    const size_t needed = (size_t)measured + 1u;
    if (needed > capacity) {
        va_end(args);
        outBuf[0] = '\0';
        return CelError.report(
            CEL_ERR_CAPACITY, "cels.string", cel_source_here(),
            "Formatted output (%zu bytes) exceeds destination capacity (%zu bytes)",
            needed, capacity);
    }

    (void)vsnprintf(outBuf, capacity, fmt, args);
    va_end(args);
    outBuf[measured] = '\0';
    return CEL_OK;
}

CelStr _CelStrRetainTo(CelMem *memOrNull, CelStr s) {
    if (s.data == NULL && s.length > 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "Cannot retain corrupted CelStr with NULL data and non-zero length %zu",
            s.length);
        return CEL_LITERAL(CelStr, NULL, 0u);
    }
    if (s.length == SIZE_MAX) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.string", cel_source_here(),
            "CelStr length overflow in retainTo");
        return CEL_LITERAL(CelStr, NULL, 0u);
    }

    char *const dst = (char *)CelMemory.alloc(memOrNull, s.length + 1u);
    if (dst == NULL) {
        return CEL_LITERAL(CelStr, NULL, 0u);
    }
    if (s.length > 0u && s.data != NULL) {
        memcpy(dst, s.data, s.length);
    }
    dst[s.length] = '\0';
    return CEL_LITERAL(CelStr, dst, s.length);
}

CelStr _CelStrRetain(CelStr s) {
    return _CelStrRetainTo(NULL, s);
}

const char *_CelStrToCstr(CelStr s) {
    if (s.data == NULL && s.length > 0u) {
        (void)CelError.report(
            CEL_ERR_INVALID_ARG, "cels.string", cel_source_here(),
            "CelString.toCstr received NULL data with non-zero length %zu", s.length);
        return NULL;
    }
    if (s.length == 0u) {
        return "";
    }
    if (s.length == SIZE_MAX) {
        (void)CelError.report(
            CEL_ERR_OUT_OF_MEMORY, "cels.string", cel_source_here(),
            "CelString.toCstr length overflow");
        return NULL;
    }

    const size_t needed = s.length + 1u;
    char        *dst    = NULL;
    if (needed <= CEL_STRING_SCRATCH_MAX_BYTES) {
        dst = _CelAllocTextRing(needed);
    } else if (CelMemory.activeArena() != NULL) {
        dst = (char *)CelMemory.alloc(NULL, needed);
    } else {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.string", cel_source_here(),
            "CelString.toCstr slice (%zu bytes) exceeds 16 KiB scratch cap with no active CelArena",
            needed);
        return NULL;
    }

    if (dst == NULL) {
        return NULL;
    }
    memcpy(dst, s.data, s.length);
    dst[s.length] = '\0';
    return dst;
}

void _CelStrResetScratch(void) {
    if (s_tlsTextRing.magic == CEL_MEM_MAGIC &&
        s_tlsTextRing.mode != (uint32_t)CEL_MEM_UNINITIALIZED) {
        s_tlsTextRing.offset = 0u;
    }
}
