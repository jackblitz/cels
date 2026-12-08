/** @file format.h
 * @brief 256 KiB TLS scratch text ring CelString service, retention helpers,
 *        64-bit FNV-1a CEL_ID macro, and RFC 3629 UTF-8 validation/scanning API.
 */
#ifndef CELS_TEXT_FORMAT_H
#define CELS_TEXT_FORMAT_H

#include <stdarg.h>
#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/memory/memory.h"
#include "cels/text/slice.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CEL_STRING_SCRATCH_RING_BYTES CEL_KB(256)
#define CEL_STRING_SCRATCH_MAX_BYTES  CEL_KB(16)

CelStr CEL_PP_EMPTY _CelStrFormat(const char *fmt, ...) CEL_PRINTF_FMT(1, 2);
CelStr CEL_PP_EMPTY _CelStrFormatV(const char *fmt, va_list args) CEL_PRINTF_FMT(1, 0);
CelStr CEL_PP_EMPTY _CelStrFormatTo(CelMem *memOrNull, const char *fmt, ...) CEL_PRINTF_FMT(2, 3);
CelResult           _CelStrFormatInto(char *outBuf, size_t capacity, const char *fmt, ...) CEL_PRINTF_FMT(3, 4);
CelStr CEL_PP_EMPTY _CelStrRetain(CelStr s);
CelStr CEL_PP_EMPTY _CelStrRetainTo(CelMem *memOrNull, CelStr s);
const char         *_CelStrToCstr(CelStr s);
void                _CelStrResetScratch(void);
bool                _CelStrEqualsIgnoreCase(CelStr a, CelStr b);
bool                _CelStrContains(CelStr str, CelStr needle);
CelStr CEL_PP_EMPTY _CelStrTrim(CelStr str);
bool                _CelUtf8Valid(CelStr s);
size_t              _CelUtf8Count(CelStr s);
bool                _CelUtf8Next(CelStr s, size_t *ioOffset, uint32_t *outCodepoint);

typedef struct CelStringApi {
    /* Zero-call CEL_INLINE slice & FNV-1a leaf operations */
    bool                (*equals)(CelStr a, CelStr b);
    bool                (*startsWith)(CelStr str, CelStr prefix);
    bool                (*endsWith)(CelStr str, CelStr suffix);
    CelStr CEL_PP_EMPTY (*subslice)(CelStr str, size_t start, size_t length);
    bool                (*isEmpty)(CelStr s);
    uint64_t            (*hash64)(const void *bytes, size_t len);
    uint64_t            (*hashStr)(CelStr s);
    uint64_t            (*hashBytes)(CelBytes b);

    /* 256 KiB TLS scratch ring formatting & arena retention */
    CelStr CEL_PP_EMPTY (*format)(const char *fmt, ...) CEL_PRINTF_FMT(1, 2);
    CelStr CEL_PP_EMPTY (*formatV)(const char *fmt, va_list args) CEL_PRINTF_FMT(1, 0);
    CelStr CEL_PP_EMPTY (*formatTo)(CelMem *memOrNull, const char *fmt, ...) CEL_PRINTF_FMT(2, 3);
    CelResult           (*formatInto)(char *outBuf, size_t capacity, const char *fmt, ...) CEL_PRINTF_FMT(3, 4);
    CelStr CEL_PP_EMPTY (*retain)(CelStr s);
    CelStr CEL_PP_EMPTY (*retainTo)(CelMem *memOrNull, CelStr s);
    const char         *(*toCstr)(CelStr s);
    void                (*resetScratch)(void);

    /* Case-folding, search, whitespace trim & RFC 3629 UTF-8 */
    bool                (*equalsIgnoreCase)(CelStr a, CelStr b);
    bool                (*contains)(CelStr str, CelStr needle);
    CelStr CEL_PP_EMPTY (*trim)(CelStr str);
    bool                (*utf8Valid)(CelStr s);
    size_t              (*utf8Count)(CelStr s);
    bool                (*utf8Next)(CelStr s, size_t *ioOffset, uint32_t *outCodepoint);
} CelStringApi;

#define CEL_STRING_API_INIT { \
    _CelStrEquals, \
    _CelStrStartsWith, \
    _CelStrEndsWith, \
    _CelStrSubslice, \
    _CelStrIsEmpty, \
    _CelHash64, \
    _CelHashStr, \
    _CelHashBytes, \
    _CelStrFormat, \
    _CelStrFormatV, \
    _CelStrFormatTo, \
    _CelStrFormatInto, \
    _CelStrRetain, \
    _CelStrRetainTo, \
    _CelStrToCstr, \
    _CelStrResetScratch, \
    _CelStrEqualsIgnoreCase, \
    _CelStrContains, \
    _CelStrTrim, \
    _CelUtf8Valid, \
    _CelUtf8Count, \
    _CelUtf8Next \
}

static CEL_MAYBE_UNUSED const CelStringApi CelString = CEL_STRING_API_INIT;

#ifndef CEL_ID
    #define CEL_ID(lit) CelString.hash64((lit), sizeof(lit) - 1u)
#endif

#ifdef __cplusplus
}
#endif

#endif /* CELS_TEXT_FORMAT_H */
