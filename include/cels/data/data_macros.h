/** @file data_macros.h
 * @brief Single-declaration CelData(Name, ...) (0..64 fields + X-macro tables)
 *        and zero-preserving, padding-zeroed CelInit(Type, ...) in pure ISO C99 & C++20.
 */
#ifndef CELS_DATA_MACROS_H
#define CELS_DATA_MACROS_H

#include <string.h>
#include "cels/data/schema.h"
#include "cels/data/data_foreach.h"

/* ============================================================================
 * Pure ISO C99 Type Classification (ZERO C11 _Generic)
 * ============================================================================ */

#define CEL_FIELD_KIND_bool         (CEL_FIELD_BOOL)
#define CEL_FIELD_KIND__Bool        (CEL_FIELD_BOOL)
#define CEL_FIELD_KIND_char         (CEL_FIELD_I8)
#define CEL_FIELD_KIND_int8_t       (CEL_FIELD_I8)
#define CEL_FIELD_KIND_uint8_t      (CEL_FIELD_U8)
#define CEL_FIELD_KIND_short        (CEL_FIELD_I16)
#define CEL_FIELD_KIND_int16_t      (CEL_FIELD_I16)
#define CEL_FIELD_KIND_uint16_t     (CEL_FIELD_U16)
#define CEL_FIELD_KIND_int          (CEL_FIELD_I32)
#define CEL_FIELD_KIND_int32_t      (CEL_FIELD_I32)
#define CEL_FIELD_KIND_unsigned     (CEL_FIELD_U32)
#define CEL_FIELD_KIND_uint32_t     (CEL_FIELD_U32)
#define CEL_FIELD_KIND_long         ((sizeof(long) == 8u) ? CEL_FIELD_I64 : CEL_FIELD_I32)
#define CEL_FIELD_KIND_int64_t      (CEL_FIELD_I64)
#define CEL_FIELD_KIND_uint64_t     (CEL_FIELD_U64)
#define CEL_FIELD_KIND_size_t       ((sizeof(size_t) == 8u) ? CEL_FIELD_U64 : CEL_FIELD_U32)
#define CEL_FIELD_KIND_uintptr_t    ((sizeof(uintptr_t) == 8u) ? CEL_FIELD_U64 : CEL_FIELD_U32)
#define CEL_FIELD_KIND_ptrdiff_t    ((sizeof(ptrdiff_t) == 8u) ? CEL_FIELD_I64 : CEL_FIELD_I32)
#define CEL_FIELD_KIND_float        (CEL_FIELD_F32)
#define CEL_FIELD_KIND_double       (CEL_FIELD_F64)
#define CEL_FIELD_KIND_void         (CEL_FIELD_PTR)
#define CEL_FIELD_KIND_CelStr       (CEL_FIELD_STR)
#define CEL_FIELD_KIND_CelBytes     (CEL_FIELD_BYTES)
#define CEL_FIELD_KIND_CelRawHandle (CEL_FIELD_HANDLE)

/* Strip leading qualifiers (const, volatile, struct, signed) without pasting '*' */
#define CEL_DETAIL_Q_const    (),
#define CEL_DETAIL_Q_volatile (),
#define CEL_DETAIL_Q_struct   (),
#define CEL_DETAIL_Q_signed   (),

#define CEL_DETAIL_TAKE_2ND_IMPL(a, ...) __VA_ARGS__
#define CEL_DETAIL_TAKE_2ND(...)         CEL_DETAIL_TAKE_2ND_IMPL(__VA_ARGS__)

#define CEL_DETAIL_STRIP_Q_0(FT) FT
#define CEL_DETAIL_STRIP_Q_1(FT) CEL_DETAIL_TAKE_2ND(CEL_PP_CAT(CEL_DETAIL_Q_, FT))
#define CEL_DETAIL_STRIP_Q_ONCE(FT) \
    CEL_PP_CAT(CEL_DETAIL_STRIP_Q_, CEL_PP_HAS_COMMA(CEL_PP_CAT(CEL_DETAIL_Q_, FT)))(FT)
#define CEL_DETAIL_STRIP_QUAL(FT) \
    CEL_DETAIL_STRIP_Q_ONCE(CEL_DETAIL_STRIP_Q_ONCE(FT))

#define CEL_DETAIL_EAT_PAREN(...)
#define CEL_DETAIL_UNPAREN_IMPL(...) __VA_ARGS__
#define CEL_DETAIL_UNPAREN(x)        CEL_DETAIL_UNPAREN_IMPL x

/* Known base token: empty tail -> exact kind; trailing '*' -> CEL_FIELD_PTR */
#define CEL_DETAIL_KNOWN_TAIL_1(probe) CEL_DETAIL_UNPAREN(probe)
#define CEL_DETAIL_KNOWN_TAIL_0(probe) CEL_FIELD_PTR
#define CEL_DETAIL_CLASSIFY_1(probe) \
    CEL_PP_CAT(CEL_DETAIL_KNOWN_TAIL_, CEL_PP_IS_EMPTY(CEL_DETAIL_EAT_PAREN probe))(probe)

/* Unknown user typedef/struct -> CEL_FIELD_OPAQUE (upgraded to CEL_FIELD_PTR if #FT has '*') */
#define CEL_DETAIL_CLASSIFY_0(probe) CEL_FIELD_OPAQUE

#define CEL_DETAIL_CLASSIFY_PROBE(probe) \
    CEL_PP_CAT(CEL_DETAIL_CLASSIFY_, CEL_PP_IS_PAREN(probe))(probe)

#define CEL_CLASSIFY_FIELD_TYPE(FT) \
    CEL_DETAIL_CLASSIFY_PROBE(CEL_PP_CAT(CEL_FIELD_KIND_, CEL_DETAIL_STRIP_QUAL(FT)))

#define CEL_DETAIL_KIND_FLAGS(FT) \
    (((CEL_CLASSIFY_FIELD_TYPE(FT) == CEL_FIELD_F32) || \
      (CEL_CLASSIFY_FIELD_TYPE(FT) == CEL_FIELD_F64)) \
        ? (uint32_t)CEL_FIELD_FLAG_FINITE \
        : ((CEL_CLASSIFY_FIELD_TYPE(FT) == CEL_FIELD_PTR) \
            ? (uint32_t)CEL_FIELD_FLAG_BORROWED_PTR \
            : 0u))

#define CEL_DETAIL_KIND_IS_PTR(FT) \
    ((CEL_CLASSIFY_FIELD_TYPE(FT) == CEL_FIELD_PTR) || \
     (CEL_CLASSIFY_FIELD_TYPE(FT) == CEL_FIELD_STR) || \
     (CEL_CLASSIFY_FIELD_TYPE(FT) == CEL_FIELD_BYTES))

/* ============================================================================
 * CelData(Name) (0 fields) & CelData(Name, (Type, field, defaultVal), ...)
 * ============================================================================ */

#define _CEL_TUP_DECL_IMPL(FT, fn, ...)   FT fn;
#define _CEL_TUP_DESIG_IMPL(FT, fn, ...)  .fn = __VA_ARGS__,
#define _CEL_TUP_ISPTR_IMPL(FT, fn, ...)  | (CEL_DETAIL_KIND_IS_PTR(FT) ? 1 : 0)
#define _CEL_TUP_SCHEMA_IMPL(SName, FT, fn, ...) \
    { #fn, #FT, CEL_CLASSIFY_FIELD_TYPE(FT), (uint32_t)offsetof(SName, fn), \
      (uint32_t)sizeof(FT), 1u, CEL_DETAIL_KIND_FLAGS(FT), 0.0, 0.0 },

#define _CEL_TUP_DECL(SName, tup)    _CEL_TUP_DECL_IMPL tup
#define _CEL_TUP_DEFAULT(SName, tup) _CEL_TUP_DESIG_IMPL tup
#define _CEL_TUP_ISPTR(SName, tup)   _CEL_TUP_ISPTR_IMPL tup
#define _CEL_TUP_UNPACK(FT, fn, ...) FT, fn, __VA_ARGS__
#define _CEL_TUP_SCHEMA_2(SName, ...) _CEL_TUP_SCHEMA_IMPL(SName, __VA_ARGS__)
#define _CEL_TUP_SCHEMA(SName, tup)  _CEL_TUP_SCHEMA_2(SName, _CEL_TUP_UNPACK tup)

/* 0-field trigger struct: { uint8_t _cel_empty; } */
#define _CEL_DATA_0(Name) \
    typedef struct Name { uint8_t _cel_empty; } Name; \
    static CEL_MAYBE_UNUSED const Name _CelDefaults_##Name = { 0u }; \
    static CEL_MAYBE_UNUSED CEL_NOINLINE Name _CelCleanCopy_##Name(const Name *src) { \
        Name _cel_out; \
        memset(&_cel_out, 0, sizeof(Name)); \
        memcpy(&_cel_out, src, sizeof(Name)); \
        return _cel_out; \
    } \
    typedef struct _CelAlignWrap_##Name { char _c; Name _v; } _CelAlignWrap_##Name; \
    static CelStructSchema _CelSchema_##Name = { \
        #Name, 0u, 0u, sizeof(Name), offsetof(_CelAlignWrap_##Name, _v), \
        0u, false, NULL, &_CelDefaults_##Name \
    }; \
    CEL_INLINE CEL_MAYBE_UNUSED const CelStructSchema *CelGetSchema_##Name(void) { \
        if (_CelSchema_##Name.typeId == 0u) { \
            _CelSchemaInitLazy(&_CelSchema_##Name, NULL); \
        } \
        return &_CelSchema_##Name; \
    } \
    CEL_STATIC_ASSERT(sizeof(Name) > 0u, cel_data_complete_##Name)

/* 1..64 tuple declaration */
#define _CEL_DATA_TUPLES(Name, ...) \
    typedef struct Name { CEL_FOR_EACH_CTX(_CEL_TUP_DECL, Name, __VA_ARGS__) } Name; \
    static CEL_MAYBE_UNUSED const Name _CelDefaults_##Name = { \
        CEL_FOR_EACH_CTX(_CEL_TUP_DEFAULT, Name, __VA_ARGS__) \
    }; \
    static CEL_MAYBE_UNUSED CEL_NOINLINE Name _CelCleanCopy_##Name(const Name *src) { \
        Name _cel_out; \
        memset(&_cel_out, 0, sizeof(Name)); \
        memcpy(&_cel_out, src, sizeof(Name)); \
        return _cel_out; \
    } \
    typedef struct _CelAlignWrap_##Name { char _c; Name _v; } _CelAlignWrap_##Name; \
    static CelFieldDesc _CelFields_##Name[] = { \
        CEL_FOR_EACH_CTX(_CEL_TUP_SCHEMA, Name, __VA_ARGS__) \
    }; \
    static CelStructSchema _CelSchema_##Name = { \
        #Name, 0u, 0u, sizeof(Name), offsetof(_CelAlignWrap_##Name, _v), \
        (uint32_t)(sizeof(_CelFields_##Name) / sizeof(_CelFields_##Name[0])), \
        ((0 CEL_FOR_EACH_CTX(_CEL_TUP_ISPTR, Name, __VA_ARGS__)) != 0), \
        _CelFields_##Name, &_CelDefaults_##Name \
    }; \
    CEL_INLINE CEL_MAYBE_UNUSED const CelStructSchema *CelGetSchema_##Name(void) { \
        if (_CelSchema_##Name.typeId == 0u) { \
            _CelSchemaInitLazy(&_CelSchema_##Name, _CelFields_##Name); \
        } \
        return &_CelSchema_##Name; \
    } \
    CEL_STATIC_ASSERT(sizeof(Name) > 0u, cel_data_complete_##Name)

/* 2-arg X-macro table converter: TABLE(X) -> tuple list */
#define _CEL_XM_TO_TUPLE(FT, fn, ...)    , (FT, fn, __VA_ARGS__)
#define _CEL_DROP_FIRST_IMPL(dummy, ...) __VA_ARGS__
#define _CEL_DROP_FIRST(...)             _CEL_DROP_FIRST_IMPL(__VA_ARGS__)
#define _CEL_DATA_TUPLES_FWD(Name, ...)  _CEL_DATA_TUPLES(Name, __VA_ARGS__)
#define _CEL_DATA_XMACRO(Name, Table)    _CEL_DATA_TUPLES_FWD(Name, _CEL_DROP_FIRST(0 Table(_CEL_XM_TO_TUPLE)))

#define _CEL_DATA_PROBE_1(Name, ...)   _CEL_DATA_TUPLES(Name, __VA_ARGS__)
#define _CEL_DATA_PROBE_0(Name, Table) _CEL_DATA_XMACRO(Name, Table)
#define _CEL_DATA_FIRST_ARG(x, ...)    x
#define _CEL_DATA_MORE(Name, ...) \
    CEL_PP_CAT(_CEL_DATA_PROBE_, CEL_PP_IS_PAREN(_CEL_DATA_FIRST_ARG(__VA_ARGS__, 0)))(Name, __VA_ARGS__)

#define _CEL_DATA_HAS_COMMA_0(Name) _CEL_DATA_0(Name)
#define _CEL_DATA_HAS_COMMA_1(...)  _CEL_DATA_MORE(__VA_ARGS__)
#define CelData(...) CEL_PP_CAT(_CEL_DATA_HAS_COMMA_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

/* ============================================================================
 * Zero-Safe & Padding-Zeroed CelInit(Type) / CelInit(Type, .field = 0, ...)
 * ============================================================================ */

#define _CEL_INIT_ASSIGN(var, expr) var expr;

#ifdef __cplusplus
#define _CEL_INIT_0(Type) (_CelCleanCopy_##Type(&_CelDefaults_##Type))

#define _CEL_INIT_1(Type, ...) \
    ([&]() -> Type { \
        Type _cel_d; \
        memset(&_cel_d, 0, sizeof(Type)); \
        memcpy(&_cel_d, &_CelDefaults_##Type, sizeof(Type)); \
        CEL_FOR_EACH_CTX(_CEL_INIT_ASSIGN, _cel_d, __VA_ARGS__) \
        return _CelCleanCopy_##Type(&_cel_d); \
    }())
#else
#define _CEL_INIT_0(Type) (_CelCleanCopy_##Type(&_CelDefaults_##Type))

#define _CEL_INIT_1(Type, ...) \
    __extension__ ({ \
        Type _cel_d; \
        memset(&_cel_d, 0, sizeof(Type)); \
        memcpy(&_cel_d, &_CelDefaults_##Type, sizeof(Type)); \
        CEL_FOR_EACH_CTX(_CEL_INIT_ASSIGN, _cel_d, __VA_ARGS__) \
        _CelCleanCopy_##Type(&_cel_d); \
    })
#endif

#define CelInit(...) CEL_PP_CAT(_CEL_INIT_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

#endif /* CELS_DATA_MACROS_H */
