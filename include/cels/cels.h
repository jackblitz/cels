/** @file cels.h
 * @brief Single ISO C99 / C++20 umbrella header for CELS 1.0 (Cel::Cels).
 *
 * Exposes all 5 C99 ergonomics modules (base, memory, text, data, container),
 * the reactive runtime (session, state, lifecycle, event, transaction, motion,
 * task, engine, api), and Zone-1/Zone-3 tree macros (CelComposition,
 * CelComposable, CelComposableDef, CelComposableDecl, cel_key).
 */
#ifndef CELS_CELS_H
#define CELS_CELS_H

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "cels/version.h"
#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/memory/memory.h"
#include "cels/text/slice.h"
#include "cels/text/format.h"
#include "cels/data/schema.h"
#include "cels/data/data_macros.h"
#include "cels/container/handle.h"
#include "cels/container/slot_pool.h"
#include "cels/session.h"
#include "cels/state.h"
#include "cels/lifecycle.h"
#include "cels/event.h"
#include "cels/transaction.h"
#include "cels/motion.h"
#include "cels/task.h"
#include "cels/engine.h"
#include "cels/api.h"

/* ============================================================================
 * Zone 1: Root Compositions (CelComposition — exact CelRootFn `void Name(void *)` ABI)
 * ============================================================================ */

#define _CEL_COMP_PICK_3(...)                     _CEL_COMP_PICK_3_IMPL(__VA_ARGS__)
#define _CEL_COMP_PICK_3_IMPL(_1, _2, _3, N, ...) N

#define _CEL_COMP_1(CompName) \
    static void _cel_comp_body_##CompName(CelLifecycleCtx *_cel_lc_ctx); \
    static void _cel_comp_exit_##CompName(uint32_t n, void *inst, CelSession *s) { \
        (void)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_EXIT, n, false, false, false, {0} }; \
        _cel_comp_body_##CompName(&ctx); \
    } \
    static void _cel_comp_detach_##CompName(void *inst, CelSession *s) { \
        (void)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_DETACH, 0u, false, false, false, {0} }; \
        _cel_comp_body_##CompName(&ctx); \
    } \
    void CompName(void *_cel_rawUserData) { \
        (void)_cel_rawUserData; \
        CelSession *s = CelSessionCurrent(); \
        assert(s != NULL && #CompName " called outside an active CelSession"); \
        if (s == NULL) { return; } \
        const uint32_t ph = _CelSessionIsFreshMount(s) \
            ? ((uint32_t)CEL_LIFECYCLE_ATTACH | (uint32_t)CEL_LIFECYCLE_ENTER) \
            : (uint32_t)CEL_LIFECYCLE_ENTER; \
        CelLifecycleCtx ctx = { s, ph, 0u, false, false, false, {0} }; \
        _cel_comp_body_##CompName(&ctx); \
        if (ctx.hasExit || ctx.hasDetach) { \
            CelSessionBindLifecycle( \
                s, NULL, NULL, \
                ctx.hasExit ? _cel_comp_exit_##CompName : NULL, \
                ctx.hasDetach ? _cel_comp_detach_##CompName : NULL); \
        } \
    } \
    static void _cel_comp_body_##CompName(CelLifecycleCtx *_cel_lc_ctx CEL_MAYBE_UNUSED)

#define _CEL_COMP_3(CompName, PtrType, ParamName) \
    static void _cel_comp_body_##CompName(CelLifecycleCtx *_cel_lc_ctx, PtrType ParamName); \
    static void _cel_comp_exit_##CompName(uint32_t n, void *inst, CelSession *s) { \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_EXIT, n, false, false, false, {0} }; \
        _cel_comp_body_##CompName(&ctx, (PtrType)inst); \
    } \
    static void _cel_comp_detach_##CompName(void *inst, CelSession *s) { \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_DETACH, 0u, false, false, false, {0} }; \
        _cel_comp_body_##CompName(&ctx, (PtrType)inst); \
    } \
    void CompName(void *_cel_rawUserData) { \
        CelSession *s = CelSessionCurrent(); \
        assert(s != NULL && #CompName " called outside an active CelSession"); \
        if (s == NULL) { return; } \
        const uint32_t ph = _CelSessionIsFreshMount(s) \
            ? ((uint32_t)CEL_LIFECYCLE_ATTACH | (uint32_t)CEL_LIFECYCLE_ENTER) \
            : (uint32_t)CEL_LIFECYCLE_ENTER; \
        CelLifecycleCtx ctx = { s, ph, 0u, false, false, false, {0} }; \
        _cel_comp_body_##CompName(&ctx, (PtrType)_cel_rawUserData); \
        if (ctx.hasExit || ctx.hasDetach) { \
            CelSessionBindLifecycle( \
                s, _cel_rawUserData, NULL, \
                ctx.hasExit ? _cel_comp_exit_##CompName : NULL, \
                ctx.hasDetach ? _cel_comp_detach_##CompName : NULL); \
        } \
    } \
    static void _cel_comp_body_##CompName(CelLifecycleCtx *_cel_lc_ctx CEL_MAYBE_UNUSED, PtrType ParamName)

#define CelComposition(...) \
    _CEL_COMP_PICK_3(__VA_ARGS__, _CEL_COMP_3, 0, _CEL_COMP_1, 0)(__VA_ARGS__)

/* ============================================================================
 * Zone 1: Reusable Child Composables (0..4 typed args + memset-zeroed O(1) skip)
 *   - CelComposable(...)     : CEL_INLINE (safe in .h headers & single-file TUs)
 *   - CelComposableDef(...)  : External linkage (for cross-TU .c implementations)
 *   - CelComposableDecl(...) : External linkage prototype (for .h headers)
 * ============================================================================ */

#define _CEL_CB_PICK_9(...) \
    _CEL_CB_PICK_9_IMPL(__VA_ARGS__)
#define _CEL_CB_PICK_9_IMPL(_1, _2, _3, _4, _5, _6, _7, _8, _9, N, ...) N

#define _CEL_CB_IMPL_0(Linkage, FnName) \
    static void _cel_cbody_##FnName(CelLifecycleCtx *_cel_lc_ctx); \
    static void _cel_cexit_##FnName(uint32_t n, void *inst, CelSession *s) { \
        (void)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_EXIT, n, false, false, false, {0} }; \
        _cel_cbody_##FnName(&ctx); \
    } \
    static void _cel_cdetach_##FnName(void *inst, CelSession *s) { \
        (void)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_DETACH, 0u, false, false, false, {0} }; \
        _cel_cbody_##FnName(&ctx); \
    } \
    Linkage void FnName(void) { \
        CelSession *s = CelSessionCurrent(); \
        assert(s != NULL && #FnName " called outside an active CelSession"); \
        if (s == NULL) { return; } \
        if (_CelSessionEnterGroup(s, CEL_ID(#FnName), NULL, 0u, NULL)) { \
            const uint32_t ph = _CelSessionIsFreshMount(s) \
                ? ((uint32_t)CEL_LIFECYCLE_ATTACH | (uint32_t)CEL_LIFECYCLE_ENTER) \
                : (uint32_t)CEL_LIFECYCLE_ENTER; \
            CelLifecycleCtx ctx = { s, ph, 0u, false, false, false, {0} }; \
            _cel_cbody_##FnName(&ctx); \
            if (ctx.hasExit || ctx.hasDetach) { \
                CelSessionBindLifecycle( \
                    s, NULL, NULL, \
                    ctx.hasExit ? _cel_cexit_##FnName : NULL, \
                    ctx.hasDetach ? _cel_cdetach_##FnName : NULL); \
            } \
        } \
        _CelSessionExitGroup(s); \
    } \
    static void _cel_cbody_##FnName(CelLifecycleCtx *_cel_lc_ctx CEL_MAYBE_UNUSED)

#define _CEL_CB_IMPL_N(Linkage, FnName, DeclArgs, CallArgs, BoxFields, PackStmts, UnpackArgs) \
    typedef struct _CelArgs_##FnName { BoxFields } _CelArgs_##FnName; \
    static void _cel_cbody_##FnName(CelLifecycleCtx *_cel_lc_ctx, DeclArgs); \
    static void _cel_cexit_##FnName(uint32_t n, void *inst, CelSession *s) { \
        _CelArgs_##FnName *_a = (_CelArgs_##FnName *)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_EXIT, n, false, false, false, {0} }; \
        if (_a != NULL) { _cel_cbody_##FnName(&ctx, UnpackArgs); } \
    } \
    static void _cel_cdetach_##FnName(void *inst, CelSession *s) { \
        _CelArgs_##FnName *_a = (_CelArgs_##FnName *)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_DETACH, 0u, false, false, false, {0} }; \
        if (_a != NULL) { _cel_cbody_##FnName(&ctx, UnpackArgs); } \
    } \
    Linkage void FnName(DeclArgs) { \
        CelSession *s = CelSessionCurrent(); \
        assert(s != NULL && #FnName " called outside an active CelSession"); \
        if (s == NULL) { return; } \
        _CelArgs_##FnName _args; \
        memset(&_args, 0, sizeof(_args)); \
        PackStmts; \
        void *_slot = NULL; \
        if (_CelSessionEnterGroup(s, CEL_ID(#FnName), &_args, sizeof(_args), &_slot)) { \
            const uint32_t ph = _CelSessionIsFreshMount(s) \
                ? ((uint32_t)CEL_LIFECYCLE_ATTACH | (uint32_t)CEL_LIFECYCLE_ENTER) \
                : (uint32_t)CEL_LIFECYCLE_ENTER; \
            CelLifecycleCtx ctx = { s, ph, 0u, false, false, false, {0} }; \
            _cel_cbody_##FnName(&ctx, CallArgs); \
            if (ctx.hasExit || ctx.hasDetach) { \
                CelSessionBindLifecycle( \
                    s, _slot, NULL, \
                    ctx.hasExit ? _cel_cexit_##FnName : NULL, \
                    ctx.hasDetach ? _cel_cdetach_##FnName : NULL); \
            } \
        } \
        _CelSessionExitGroup(s); \
    } \
    static void _cel_cbody_##FnName(CelLifecycleCtx *_cel_lc_ctx CEL_MAYBE_UNUSED, DeclArgs)

#define _CEL_CB_0(Fn) \
    _CEL_CB_IMPL_0(CEL_INLINE CEL_MAYBE_UNUSED, Fn)
#define _CEL_CB_1(Fn, T1, a1) \
    _CEL_CB_IMPL_N(CEL_INLINE CEL_MAYBE_UNUSED, Fn, CEL_PP_EXPAND(T1 a1), CEL_PP_EXPAND(a1), CEL_PP_EXPAND(T1 a1;), CEL_PP_EXPAND(_args.a1 = a1), CEL_PP_EXPAND(_a->a1))
#define _CEL_CB_2(Fn, T1, a1, T2, a2) \
    _CEL_CB_IMPL_N(CEL_INLINE CEL_MAYBE_UNUSED, Fn, CEL_PP_EXPAND(T1 a1, T2 a2), CEL_PP_EXPAND(a1, a2), CEL_PP_EXPAND(T1 a1; T2 a2;), CEL_PP_EXPAND(_args.a1 = a1; _args.a2 = a2), CEL_PP_EXPAND(_a->a1, _a->a2))
#define _CEL_CB_3(Fn, T1, a1, T2, a2, T3, a3) \
    _CEL_CB_IMPL_N(CEL_INLINE CEL_MAYBE_UNUSED, Fn, CEL_PP_EXPAND(T1 a1, T2 a2, T3 a3), CEL_PP_EXPAND(a1, a2, a3), CEL_PP_EXPAND(T1 a1; T2 a2; T3 a3;), CEL_PP_EXPAND(_args.a1 = a1; _args.a2 = a2; _args.a3 = a3), CEL_PP_EXPAND(_a->a1, _a->a2, _a->a3))
#define _CEL_CB_4(Fn, T1, a1, T2, a2, T3, a3, T4, a4) \
    _CEL_CB_IMPL_N(CEL_INLINE CEL_MAYBE_UNUSED, Fn, CEL_PP_EXPAND(T1 a1, T2 a2, T3 a3, T4 a4), CEL_PP_EXPAND(a1, a2, a3, a4), CEL_PP_EXPAND(T1 a1; T2 a2; T3 a3; T4 a4;), CEL_PP_EXPAND(_args.a1 = a1; _args.a2 = a2; _args.a3 = a3; _args.a4 = a4), CEL_PP_EXPAND(_a->a1, _a->a2, _a->a3, _a->a4))

#define CelComposable(...) \
    _CEL_CB_PICK_9(__VA_ARGS__, _CEL_CB_4, 0, _CEL_CB_3, 0, _CEL_CB_2, 0, _CEL_CB_1, 0, _CEL_CB_0, 0)(__VA_ARGS__)

#define _CEL_CBDEF_0(Fn) \
    _CEL_CB_IMPL_0(CEL_PP_EMPTY, Fn)
#define _CEL_CBDEF_1(Fn, T1, a1) \
    _CEL_CB_IMPL_N(CEL_PP_EMPTY, Fn, CEL_PP_EXPAND(T1 a1), CEL_PP_EXPAND(a1), CEL_PP_EXPAND(T1 a1;), CEL_PP_EXPAND(_args.a1 = a1), CEL_PP_EXPAND(_a->a1))
#define _CEL_CBDEF_2(Fn, T1, a1, T2, a2) \
    _CEL_CB_IMPL_N(CEL_PP_EMPTY, Fn, CEL_PP_EXPAND(T1 a1, T2 a2), CEL_PP_EXPAND(a1, a2), CEL_PP_EXPAND(T1 a1; T2 a2;), CEL_PP_EXPAND(_args.a1 = a1; _args.a2 = a2), CEL_PP_EXPAND(_a->a1, _a->a2))
#define _CEL_CBDEF_3(Fn, T1, a1, T2, a2, T3, a3) \
    _CEL_CB_IMPL_N(CEL_PP_EMPTY, Fn, CEL_PP_EXPAND(T1 a1, T2 a2, T3 a3), CEL_PP_EXPAND(a1, a2, a3), CEL_PP_EXPAND(T1 a1; T2 a2; T3 a3;), CEL_PP_EXPAND(_args.a1 = a1; _args.a2 = a2; _args.a3 = a3), CEL_PP_EXPAND(_a->a1, _a->a2, _a->a3))
#define _CEL_CBDEF_4(Fn, T1, a1, T2, a2, T3, a3, T4, a4) \
    _CEL_CB_IMPL_N(CEL_PP_EMPTY, Fn, CEL_PP_EXPAND(T1 a1, T2 a2, T3 a3, T4 a4), CEL_PP_EXPAND(a1, a2, a3, a4), CEL_PP_EXPAND(T1 a1; T2 a2; T3 a3; T4 a4;), CEL_PP_EXPAND(_args.a1 = a1; _args.a2 = a2; _args.a3 = a3; _args.a4 = a4), CEL_PP_EXPAND(_a->a1, _a->a2, _a->a3, _a->a4))

#define CelComposableDef(...) \
    _CEL_CB_PICK_9(__VA_ARGS__, _CEL_CBDEF_4, 0, _CEL_CBDEF_3, 0, _CEL_CBDEF_2, 0, _CEL_CBDEF_1, 0, _CEL_CBDEF_0, 0)(__VA_ARGS__)

#define _CEL_CBDECL_0(Fn)                                 void Fn(void)
#define _CEL_CBDECL_1(Fn, T1, a1)                         void Fn(T1 a1)
#define _CEL_CBDECL_2(Fn, T1, a1, T2, a2)                 void Fn(T1 a1, T2 a2)
#define _CEL_CBDECL_3(Fn, T1, a1, T2, a2, T3, a3)         void Fn(T1 a1, T2 a2, T3 a3)
#define _CEL_CBDECL_4(Fn, T1, a1, T2, a2, T3, a3, T4, a4) void Fn(T1 a1, T2 a2, T3 a3, T4 a4)

#define CelComposableDecl(...) \
    _CEL_CB_PICK_9(__VA_ARGS__, _CEL_CBDECL_4, 0, _CEL_CBDECL_3, 0, _CEL_CBDECL_2, 0, _CEL_CBDECL_1, 0, _CEL_CBDECL_0, 0)(__VA_ARGS__)

/* ============================================================================
 * Zone 3: Explicit Structural Branch & List Identity (cel_key)
 * ============================================================================ */

#define cel_key(keyId) \
    for (int _cel_krun = (_CelSessionEnterKeyScope(CelSessionCurrent(), (CelId)(keyId)) ? 1 : 0), \
             _cel_kdone = 0; \
         !_cel_kdone; \
         _cel_kdone = 1, _CelSessionExitGroup(CelSessionCurrent())) \
        for (; _cel_krun; _cel_krun = 0)

#endif /* CELS_CELS_H */
