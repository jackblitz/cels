/** @file handle.h
 * @brief 8-byte generation-checked handles ({ uint32_t id; uint32_t generation; })
 *        and the CEL_DEFINE_HANDLE(Name) strong-handle generator.
 */
#ifndef CELS_CONTAINER_HANDLE_H
#define CELS_CONTAINER_HANDLE_H

#include <stdbool.h>
#include <stdint.h>
#include "cels/base/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 8-byte generation-checked handle ({0, 0} == null; id - 1 indexes dense slot arrays). */
typedef struct CelRawHandle {
    uint32_t id;         /**< 1-based slot index (0 == null).                         */
    uint32_t generation; /**< Monotonic >= 1 (0 == null; wraps UINT32_MAX -> 1u).     */
} CelRawHandle;

CEL_STATIC_ASSERT(sizeof(CelRawHandle) == 8u, cel_raw_handle_size_8);

/* No trailing semicolon required (clean under -Wpedantic and -Wextra-semi) */
#define CEL_DEFINE_HANDLE(Name) \
    typedef struct Name { \
        uint32_t id; \
        uint32_t generation; \
    } Name; \
    CEL_INLINE CEL_MAYBE_UNUSED Name Name##_null(void) { \
        return CEL_LITERAL(Name, 0u, 0u); \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED bool Name##_isNull(Name h) { \
        return h.id == 0u || h.generation == 0u; \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED bool Name##_equals(Name a, Name b) { \
        return a.id == b.id && a.generation == b.generation; \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED CelRawHandle Name##_toRaw(Name h) { \
        return CEL_LITERAL(CelRawHandle, h.id, h.generation); \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED Name Name##_fromRaw(CelRawHandle r) { \
        return CEL_LITERAL(Name, r.id, r.generation); \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED uint64_t Name##_pack64(Name h) { \
        return (((uint64_t)h.generation) << 32u) | (uint64_t)h.id; \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED Name Name##_unpack64(uint64_t raw64) { \
        return CEL_LITERAL(Name, (uint32_t)raw64, (uint32_t)(raw64 >> 32u)); \
    }

#ifdef __cplusplus
}
#endif

#endif /* CELS_CONTAINER_HANDLE_H */
