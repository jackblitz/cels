/** @file lifecycle.h
 * @brief Reusable CelLifecycle controllers, Zone-4 scoped clauses (onAttach, onEnter,
 *        onExit, onDetach), and slot-pinned value-copied CelContext / CelProvider.
 */
#ifndef CELS_LIFECYCLE_H
#define CELS_LIFECYCLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/text/format.h"
#include "cels/data/data_macros.h"
#include "cels/session.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CEL_TYPE_ID
    #define CEL_TYPE_ID(Type) CEL_ID(#Type)
#endif

typedef enum CelLifecyclePhase {
    CEL_LIFECYCLE_ATTACH = 1u << 0,
    CEL_LIFECYCLE_ENTER  = 1u << 1,
    CEL_LIFECYCLE_EXIT   = 1u << 2,
    CEL_LIFECYCLE_DETACH = 1u << 3
} CelLifecyclePhase;

typedef struct CelLifecycleCtx {
    CelSession *session;
    uint32_t    phase;
    uint32_t    childCount;
    bool        isStandalone;
    bool        hasExit;
    bool        hasDetach;
    uint8_t     _pad0[5];
} CelLifecycleCtx;

bool CelLifecycleRequireScope(const CelLifecycleCtx *ctx, const char *file, uint32_t line);
void CelSessionBindLifecycle(
    CelSession *session,
    void       *instance,
    void      (*onAttachFn)(void *instance, CelSession *session),
    void      (*onExitFn)(uint32_t childCount, void *instance, CelSession *session),
    void      (*onDetachFn)(void *instance, CelSession *session));

bool        CelProviderEnter(CelSession *session, CelId typeId, const void *valueBytes, size_t size);
void        CelProviderExit(CelSession *session);
const void *CelContextLookup(const CelSession *session, CelId typeId, size_t expectedSize);

CEL_INLINE int _CelLifecycleMatch(
    const CelLifecycleCtx *ctx,
    uint32_t               mask,
    const char            *file,
    uint32_t               line)
{
    if (!CelLifecycleRequireScope(ctx, file, line)) {
        return 0;
    }
    return ((ctx->phase & mask) != 0u) ? 1 : 0;
}

CEL_INLINE int _CelLifecycleBeginAttach(
    const CelLifecycleCtx *ctx,
    const char            *file,
    uint32_t               line)
{
    if (_CelLifecycleMatch(ctx, (uint32_t)CEL_LIFECYCLE_ATTACH, file, line) != 0) {
        if (ctx->session != NULL) {
            ctx->session->lifecycleHookDepth += 1u;
        }
        return 1;
    }
    return 0;
}

CEL_INLINE void _CelLifecycleEndAttach(const CelLifecycleCtx *ctx) {
    if (ctx != NULL && ctx->session != NULL && ctx->session->lifecycleHookDepth > 0u) {
        ctx->session->lifecycleHookDepth -= 1u;
    }
}

CEL_INLINE int _CelLifecycleArmExit(CelLifecycleCtx *ctx, const char *file, uint32_t line) {
    if (!CelLifecycleRequireScope(ctx, file, line)) {
        return 0;
    }
    ctx->hasExit = true;
    return (ctx->phase == (uint32_t)CEL_LIFECYCLE_EXIT) ? 1 : 0;
}

CEL_INLINE int _CelLifecycleArmDetach(CelLifecycleCtx *ctx, const char *file, uint32_t line) {
    if (!CelLifecycleRequireScope(ctx, file, line)) {
        return 0;
    }
    ctx->hasDetach = true;
    return (ctx->phase == (uint32_t)CEL_LIFECYCLE_DETACH) ? 1 : 0;
}

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ============================================================================
 * Zone 4: Scoped Lifecycle Clauses (onAttach, onEnter, onExit(n), onDetach)
 * Never defines exit, mount, unmount, start, or end (100% <stdlib.h> safe!).
 * ============================================================================ */

#ifndef CEL_NO_SHORT_DSL

#define onAttach \
    for (int _cel_aonce = _CelLifecycleBeginAttach(_cel_lc_ctx, __FILE__, (uint32_t)__LINE__); \
         _cel_aonce; \
         _cel_aonce = 0, _CelLifecycleEndAttach(_cel_lc_ctx))

#define onEnter \
    for (int _cel_eonce = _CelLifecycleMatch(_cel_lc_ctx, (uint32_t)CEL_LIFECYCLE_ENTER, __FILE__, (uint32_t)__LINE__); \
         _cel_eonce; \
         _cel_eonce = 0)

#define onExit(childCountVar) \
    for (int _cel_xonce = _CelLifecycleArmExit(_cel_lc_ctx, __FILE__, (uint32_t)__LINE__); ; _cel_xonce = 0) \
        if (!_cel_xonce) { \
            if (_cel_lc_ctx != NULL && _cel_lc_ctx->phase == (uint32_t)CEL_LIFECYCLE_EXIT && \
                !_cel_lc_ctx->isStandalone) { \
                return; \
            } \
            break; \
        } else \
            for (uint32_t childCountVar = _cel_lc_ctx->childCount, _cel_xbind = 1u; \
                 _cel_xbind; \
                 _cel_xbind = 0u)

#define onDetach \
    for (int _cel_donce = _CelLifecycleArmDetach(_cel_lc_ctx, __FILE__, (uint32_t)__LINE__); ; _cel_donce = 0) \
        if (!_cel_donce) { \
            if (_cel_lc_ctx != NULL && _cel_lc_ctx->phase == (uint32_t)CEL_LIFECYCLE_DETACH && \
                !_cel_lc_ctx->isStandalone) { \
                return; \
            } \
            break; \
        } else

#endif /* CEL_NO_SHORT_DSL */

/* ============================================================================
 * Zone 1: CelLifecycle(Name[, ParamType, ParamName]) & Zone 3: cel_lifecycle
 * ============================================================================ */

#define _CEL_LC_PICK_2(...)                     _CEL_LC_PICK_2_IMPL(__VA_ARGS__)
#define _CEL_LC_PICK_2_IMPL(_1, _2, N, ...)     N
#define _CEL_LC_PICK_3(...)                     _CEL_LC_PICK_3_IMPL(__VA_ARGS__)
#define _CEL_LC_PICK_3_IMPL(_1, _2, _3, N, ...) N

#define _CEL_LC_DEF_1(Name) \
    static void _cel_lc_body_##Name(CelLifecycleCtx *_cel_lc_ctx); \
    static void _cel_lc_exit_##Name(uint32_t childCount, void *inst, CelSession *s) { \
        (void)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_EXIT, childCount, true, false, false, {0} }; \
        _cel_lc_body_##Name(&ctx); \
    } \
    static void _cel_lc_detach_##Name(void *inst, CelSession *s) { \
        (void)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_DETACH, 0u, true, false, false, {0} }; \
        _cel_lc_body_##Name(&ctx); \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED void _cel_lc_bind_##Name(CelSession *s) { \
        if (s == NULL || !_CelSessionIsGroupActive(s)) { return; } \
        const uint32_t ph = _CelSessionIsFreshMount(s) \
            ? ((uint32_t)CEL_LIFECYCLE_ATTACH | (uint32_t)CEL_LIFECYCLE_ENTER) \
            : (uint32_t)CEL_LIFECYCLE_ENTER; \
        CelLifecycleCtx ctx = { s, ph, 0u, true, false, false, {0} }; \
        _cel_lc_body_##Name(&ctx); \
        if (ctx.hasExit || ctx.hasDetach) { \
            CelSessionBindLifecycle( \
                s, NULL, NULL, \
                ctx.hasExit ? _cel_lc_exit_##Name : NULL, \
                ctx.hasDetach ? _cel_lc_detach_##Name : NULL); \
        } \
    } \
    static void _cel_lc_body_##Name(CelLifecycleCtx *_cel_lc_ctx CEL_MAYBE_UNUSED)

#define _CEL_LC_DEF_3(Name, ParamType, ParamName) \
    static void _cel_lc_body_##Name(CelLifecycleCtx *_cel_lc_ctx, ParamType ParamName); \
    static void _cel_lc_exit_##Name(uint32_t childCount, void *inst, CelSession *s) { \
        ParamType *slot = (ParamType *)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_EXIT, childCount, true, false, false, {0} }; \
        if (slot != NULL) { _cel_lc_body_##Name(&ctx, *slot); } \
    } \
    static void _cel_lc_detach_##Name(void *inst, CelSession *s) { \
        ParamType *slot = (ParamType *)inst; \
        CelLifecycleCtx ctx = { s, (uint32_t)CEL_LIFECYCLE_DETACH, 0u, true, false, false, {0} }; \
        if (slot != NULL) { _cel_lc_body_##Name(&ctx, *slot); } \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED void _cel_lc_bind_##Name(CelSession *s, ParamType param) { \
        if (s == NULL || !_CelSessionIsGroupActive(s)) { return; } \
        ParamType *pinned = (ParamType *)_CelSessionResolveSlot( \
            s, CEL_ID(#Name "_lc"), sizeof(ParamType), &param, NULL, NULL); \
        if (pinned == NULL) { return; } \
        *pinned = param; \
        const uint32_t ph = _CelSessionIsFreshMount(s) \
            ? ((uint32_t)CEL_LIFECYCLE_ATTACH | (uint32_t)CEL_LIFECYCLE_ENTER) \
            : (uint32_t)CEL_LIFECYCLE_ENTER; \
        CelLifecycleCtx ctx = { s, ph, 0u, true, false, false, {0} }; \
        _cel_lc_body_##Name(&ctx, *pinned); \
        if (ctx.hasExit || ctx.hasDetach) { \
            CelSessionBindLifecycle( \
                s, pinned, NULL, \
                ctx.hasExit ? _cel_lc_exit_##Name : NULL, \
                ctx.hasDetach ? _cel_lc_detach_##Name : NULL); \
        } \
    } \
    static void _cel_lc_body_##Name(CelLifecycleCtx *_cel_lc_ctx CEL_MAYBE_UNUSED, ParamType ParamName)

#define CelLifecycle(...) \
    _CEL_LC_PICK_3(__VA_ARGS__, _CEL_LC_DEF_3, 0, _CEL_LC_DEF_1, 0)(__VA_ARGS__)

#define _CEL_LC_CALL_1(Name)      _cel_lc_bind_##Name(CelSessionCurrent())
#define _CEL_LC_CALL_2(Name, arg) _cel_lc_bind_##Name(CelSessionCurrent(), (arg))

#define cel_lifecycle(...) \
    _CEL_LC_PICK_2(__VA_ARGS__, _CEL_LC_CALL_2, _CEL_LC_CALL_1, 0)(__VA_ARGS__)

/* ============================================================================
 * Zone 1: CelContext & CelProvider + Zone 3: cel_context(Type)
 * Supports CelContext(Name) { ... }; and CelContext(Name, (T, f, def), ...);
 * Supports CelProvider(T), CelProvider(T, { .a = 1 }), and CelProvider(T, CelInit(T, ...))!
 * ============================================================================ */

#define _CEL_CTX_HAS_COMMA_0(Name) typedef struct Name Name; struct Name
#define _CEL_CTX_HAS_COMMA_1(...)  CelData(__VA_ARGS__)
#define CelContext(...) \
    CEL_PP_CAT(_CEL_CTX_HAS_COMMA_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

#define _CEL_PROVIDER_0(Type) \
    for (int _cel_prun = (CelProviderEnter( \
                 CelSessionCurrent(), CEL_TYPE_ID(Type), &_CelDefaults_##Type, sizeof(Type)) ? 1 : 0), \
             _cel_pdone = 0; \
         !_cel_pdone; \
         _cel_pdone = 1, CelProviderExit(CelSessionCurrent())) \
        for (; _cel_prun; _cel_prun = 0)

#define _CEL_PROVIDER_1(Type, ...) \
    for (Type _cel_pval = __VA_ARGS__, *_cel_pptr = &_cel_pval; \
         _cel_pptr != NULL; \
         _cel_pptr = NULL) \
        for (int _cel_prun = (CelProviderEnter( \
                     CelSessionCurrent(), CEL_TYPE_ID(Type), _cel_pptr, sizeof(Type)) ? 1 : 0), \
                 _cel_pdone = 0; \
             !_cel_pdone; \
             _cel_pdone = 1, CelProviderExit(CelSessionCurrent())) \
            for (; _cel_prun; _cel_prun = 0)

#define CelProvider(...) \
    CEL_PP_CAT(_CEL_PROVIDER_, CEL_PP_HAS_COMMA(__VA_ARGS__))(__VA_ARGS__)

#define cel_context(Type) \
    ((const Type *)CelContextLookup(CelSessionCurrent(), CEL_TYPE_ID(Type), sizeof(Type)))

#endif /* CELS_LIFECYCLE_H */
