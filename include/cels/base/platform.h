/** @file platform.h
 * @brief Portable ISO C99 / C++20 compiler attributes, magic-tagged cel_auto RAII,
 *        override-initializer helpers, and pure-C99 variadic preprocessor primitives.
 */
#ifndef CELS_BASE_PLATFORM_H
#define CELS_BASE_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__) || defined(__clang__)
    #define CEL_INLINE                          static inline
    #if defined(__clang__)
        #define CEL_NOINLINE                    __attribute__((noinline))
    #else
        #define CEL_NOINLINE                    __attribute__((noinline, noclone))
    #endif
    #define CEL_CLEANUP(fn)                     __attribute__((cleanup(fn)))
    #define CEL_ALIGN16                         __attribute__((aligned(16)))
    #define CEL_ALIGN64                         __attribute__((aligned(64)))
    #define CEL_PRINTF_FMT(fmtIdx, firstArgIdx) __attribute__((format(printf, fmtIdx, firstArgIdx)))
    #define CEL_MAYBE_UNUSED                    __attribute__((unused))
    #define CEL_UNUSED                          CEL_MAYBE_UNUSED
    #ifndef CEL_THREAD_LOCAL
        #if defined(CELS_FREESTANDING)
            #define CEL_THREAD_LOCAL
        #else
            #define CEL_THREAD_LOCAL            __thread
        #endif
    #endif
#else
    #error "CELS requires GCC or Clang (including clang-cl on Windows) for ISO C99 + cleanup(fn) support."
#endif

/* C99 compound literal vs C++20 brace-initialization */
#ifdef __cplusplus
    #define CEL_LITERAL(Type, ...) Type{ __VA_ARGS__ }
#else
    #define CEL_LITERAL(Type, ...) ((Type){ __VA_ARGS__ })
#endif

/* Byte-capacity scale constants (integer constant expressions, -Wvla safe) */
#define CEL_KB(n) ((size_t)(n) * (size_t)1024u)
#define CEL_MB(n) (CEL_KB(n) * (size_t)1024u)
#define CEL_GB(n) (CEL_MB(n) * (size_t)1024u)

/* Compile-time assertion (safe across multiple headers on identical lines in C99 & C++20) */
#ifndef CEL_STATIC_ASSERT
    #ifdef __cplusplus
        #define CEL_STATIC_ASSERT(cond, msg) static_assert((cond), #msg)
    #else
        #define CEL_STATIC_ASSERT(cond, msg) extern char _cel_static_assert_check[(cond) ? 1 : -1]
    #endif
#endif

/* Portable ISO C99 §6.7.8p19 designated-initializer override helper */
#if defined(__cplusplus)
    #define CEL_OVERRIDE_INIT(Type, ...) Type{ __VA_ARGS__ }
#elif defined(__clang__)
    #define CEL_OVERRIDE_INIT(Type, ...) \
        __extension__ ({ \
            _Pragma("clang diagnostic push") \
            _Pragma("clang diagnostic ignored \"-Winitializer-overrides\"") \
            Type _cel_ov = { __VA_ARGS__ }; \
            _Pragma("clang diagnostic pop") \
            _cel_ov; \
        })
#elif defined(__GNUC__)
    #define CEL_OVERRIDE_INIT(Type, ...) \
        __extension__ ({ \
            _Pragma("GCC diagnostic push") \
            _Pragma("GCC diagnostic ignored \"-Woverride-init\"") \
            Type _cel_ov = { __VA_ARGS__ }; \
            _Pragma("GCC diagnostic pop") \
            _cel_ov; \
        })
#else
    #define CEL_OVERRIDE_INIT(Type, ...) ((Type){ __VA_ARGS__ })
#endif

/* Pure ISO C99 preprocessor primitives (zero non-standard comma-elision extensions) */
#define CEL_PP_EMPTY
#define CEL_PP_EXPAND(...)    __VA_ARGS__
#define CEL_PP_CAT_IMPL(a, b) a##b
#define CEL_PP_CAT(a, b)      CEL_PP_CAT_IMPL(a, b)
#define CEL_PP_STR_IMPL(x)    #x
#define CEL_PP_STR(x)         CEL_PP_STR_IMPL(x)

/* 65-argument arity & comma detection (supports Name + 1..64 tuples) */
#define CEL_PP_ARG66( \
     _1, _2, _3, _4, _5, _6, _7, _8, _9,_10,_11,_12,_13,_14,_15,_16, \
    _17,_18,_19,_20,_21,_22,_23,_24,_25,_26,_27,_28,_29,_30,_31,_32, \
    _33,_34,_35,_36,_37,_38,_39,_40,_41,_42,_43,_44,_45,_46,_47,_48, \
    _49,_50,_51,_52,_53,_54,_55,_56,_57,_58,_59,_60,_61,_62,_63,_64,_65, N, ...) N

#define CEL_PP_HAS_COMMA(...) \
    CEL_PP_ARG66(__VA_ARGS__, \
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, \
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 0, 0)

#define CEL_PP_NARG(...) \
    CEL_PP_ARG66(__VA_ARGS__, \
        65,64,63,62,61,60,59,58,57,56,55,54,53,52,51,50, \
        49,48,47,46,45,44,43,42,41,40,39,38,37,36,35,34, \
        33,32,31,30,29,28,27,26,25,24,23,22,21,20,19,18, \
        17,16,15,14,13,12,11,10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)

#define CEL_PP_TRIGGER_PAREN(...) ,
#define CEL_PP_IS_PAREN(x)        CEL_PP_HAS_COMMA(CEL_PP_TRIGGER_PAREN x)

#define CEL_PP_PASTE5_IMPL(_0,_1,_2,_3,_4) _0##_1##_2##_3##_4
#define CEL_PP_PASTE5(_0,_1,_2,_3,_4)      CEL_PP_PASTE5_IMPL(_0,_1,_2,_3,_4)
#define CEL_PP_IS_EMPTY_CASE_0001 ,

#define CEL_PP_IS_EMPTY(...) \
    CEL_PP_HAS_COMMA(CEL_PP_PASTE5( \
        CEL_PP_IS_EMPTY_CASE_, \
        CEL_PP_HAS_COMMA(__VA_ARGS__), \
        CEL_PP_HAS_COMMA(CEL_PP_TRIGGER_PAREN __VA_ARGS__), \
        CEL_PP_HAS_COMMA(__VA_ARGS__ (/*empty*/)), \
        CEL_PP_HAS_COMMA(CEL_PP_TRIGGER_PAREN __VA_ARGS__ (/*empty*/)) \
    ))

/* Pure-C99 1-arg vs 2+-arg variadic dispatcher */
#define CEL_DETAIL_DISP1M_0(SingleFn, MultiFn, ...) SingleFn(__VA_ARGS__)
#define CEL_DETAIL_DISP1M_1(SingleFn, MultiFn, ...) MultiFn(__VA_ARGS__)
#define CEL_PP_DISPATCH_1_OR_MORE(SingleFn, MultiFn, ...) \
    CEL_PP_CAT(CEL_DETAIL_DISP1M_, CEL_PP_HAS_COMMA(__VA_ARGS__))(SingleFn, MultiFn, __VA_ARGS__)

#ifdef __cplusplus
extern "C" {
#endif

/* Source location metadata captured via cel_source_here() */
typedef struct CelSourceLoc {
    const char *file;
    uint32_t    line;
    uint32_t    column;
} CelSourceLoc;

typedef CelSourceLoc CelSourceOrigin;

CEL_STATIC_ASSERT(sizeof(CelSourceLoc) == sizeof(const char *) + 8u, cel_source_loc_size);

#define cel_source_here() CEL_LITERAL(CelSourceLoc, __FILE__, (uint32_t)__LINE__, 0u)

/* Magic-tagged polymorphic RAII cleanup (pure ISO C99, zero C11 _Generic) */
#ifndef CEL_MEM_MAGIC
    #define CEL_MEM_MAGIC 0x43454C4Du /* 'CELM' at offset 0 of CelMem */
#endif

typedef void (*CelAutoCleanupFn)(void *ptr);

void cel_detail_auto_cleanup(void *ptr);
void cel_detail_register_auto_hook(uint32_t magic, CelAutoCleanupFn fn);
void cel_detail_register_auto_hooks(
    uint32_t         sessionMagic,
    CelAutoCleanupFn sessionFn,
    uint32_t         engineMagic,
    CelAutoCleanupFn engineFn);

#define cel_auto CEL_CLEANUP(cel_detail_auto_cleanup)

#ifdef __cplusplus
}
#endif

#endif /* CELS_BASE_PLATFORM_H */
