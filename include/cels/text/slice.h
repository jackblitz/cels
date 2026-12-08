/** @file slice.h
 * @brief 16-byte immutable CelStr & CelBytes value slices, CEL_STR_FMT,
 *        and zero-call CEL_INLINE comparison, subslice, and 64-bit FNV-1a hashing.
 */
#ifndef CELS_TEXT_SLICE_H
#define CELS_TEXT_SLICE_H

#include <string.h>
#include "cels/base/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CelStr {
    const char *data;
    size_t      length;
} CelStr;

typedef struct CelBytes {
    const uint8_t *data;
    size_t         length;
} CelBytes;

CEL_STATIC_ASSERT(sizeof(CelStr) == sizeof(const char *) + sizeof(size_t), cel_str_size);
CEL_STATIC_ASSERT(sizeof(CelBytes) == sizeof(const uint8_t *) + sizeof(size_t), cel_bytes_size);

CEL_INLINE CelStr _CelStrFromCstr(const char *cstr) {
    if (cstr == NULL) {
        return CEL_LITERAL(CelStr, NULL, 0u);
    }
    return CEL_LITERAL(CelStr, cstr, strlen(cstr));
}

#define CelStrCstr(cstr) _CelStrFromCstr((cstr))

/* Safe %.*s printf argument pair for un-terminated CelStr slices */
#define CEL_STR_FMT(s) (int)((s).length), (((s).data != NULL) ? (s).data : "")

/* 1-arg declarator passthrough allows CelBytes (*fn)(...) function-pointer declarations */
#define CEL_DETAIL_BYTES_1(decl)      CelBytes (decl)
#define CEL_DETAIL_BYTES_2(ptr_, ln_) CEL_LITERAL(CelBytes, (const uint8_t *)(ptr_), (size_t)(ln_))
#define CEL_DETAIL_BYTES_PICK(_1, _2, N, ...) N
#define CelBytes(...) CEL_DETAIL_BYTES_PICK(__VA_ARGS__, CEL_DETAIL_BYTES_2, CEL_DETAIL_BYTES_1, 0)(__VA_ARGS__)

/* Zero-call CEL_INLINE hot slice & 64-bit FNV-1a operations */
CEL_INLINE bool _CelStrIsEmpty(CelStr s) {
    return s.length == 0u || s.data == NULL;
}

CEL_INLINE bool _CelStrEquals(CelStr a, CelStr b) {
    if (a.length != b.length) {
        return false;
    }
    if (a.length == 0u) {
        return true;
    }
    if (a.data == NULL || b.data == NULL) {
        return false;
    }
    if (a.data == b.data) {
        return true;
    }
    for (size_t i = 0u; i < a.length; ++i) {
        if (a.data[i] != b.data[i]) {
            return false;
        }
    }
    return true;
}

CEL_INLINE CelStr CEL_PP_EMPTY _CelStrSubslice(CelStr str, size_t start, size_t length) {
    if (str.data == NULL || start >= str.length) {
        return CEL_LITERAL(CelStr, NULL, 0u);
    }
    const size_t avail  = str.length - start;
    const size_t actual = (length < avail) ? length : avail;
    return CEL_LITERAL(CelStr, str.data + start, actual);
}

CEL_INLINE bool _CelStrStartsWith(CelStr str, CelStr prefix) {
    if (prefix.length == 0u) {
        return true;
    }
    if (prefix.length > str.length || str.data == NULL || prefix.data == NULL) {
        return false;
    }
    return _CelStrEquals(CEL_LITERAL(CelStr, str.data, prefix.length), prefix);
}

CEL_INLINE bool _CelStrEndsWith(CelStr str, CelStr suffix) {
    if (suffix.length == 0u) {
        return true;
    }
    if (suffix.length > str.length || str.data == NULL || suffix.data == NULL) {
        return false;
    }
    return _CelStrEquals(
        CEL_LITERAL(CelStr, str.data + (str.length - suffix.length), suffix.length),
        suffix);
}

/* 64-bit FNV-1a (offset basis 0xcbf29ce484222325, prime 0x100000001b3) */
CEL_INLINE uint64_t _CelHash64(const void *bytes, size_t len) {
    uint64_t hash = 14695981039346656037ULL;
    if (bytes == NULL || len == 0u) {
        return hash;
    }
    const uint8_t *const p = (const uint8_t *)bytes;
    for (size_t i = 0u; i < len; ++i) {
        hash ^= (uint64_t)p[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

CEL_INLINE uint64_t _CelHashStr(CelStr s) {
    return _CelHash64(s.data, s.length);
}

CEL_INLINE uint64_t _CelHashBytes(CelBytes b) {
    return _CelHash64(b.data, b.length);
}

#ifdef __cplusplus
} /* extern "C" */

template <size_t N>
constexpr CelStr cel_detail_make_str(const char (&lit)[N]) noexcept {
    return CelStr{ lit, N - 1u };
}

constexpr CelStr cel_detail_make_str(const char *ptr, size_t len) noexcept {
    return CelStr{ ptr, len };
}

#define CelStr(...) cel_detail_make_str(__VA_ARGS__)
#else
#define CEL_DETAIL_STR_1(lit)       CEL_LITERAL(CelStr, ("" lit ""), sizeof(lit) - 1u)
#define CEL_DETAIL_STR_2(ptr_, ln_) CEL_LITERAL(CelStr, (ptr_), (size_t)(ln_))
#define CEL_DETAIL_STR_PICK(_1, _2, N, ...) N
#define CelStr(...) CEL_DETAIL_STR_PICK(__VA_ARGS__, CEL_DETAIL_STR_2, CEL_DETAIL_STR_1, 0)(__VA_ARGS__)
#endif

#endif /* CELS_TEXT_SLICE_H */
