/** @file task_codegen.h
 * @brief Factored 0..4-argument CelTask(...) coroutine code generation macros.
 */
#ifndef CELS_DETAIL_TASK_CODEGEN_H
#define CELS_DETAIL_TASK_CODEGEN_H

#include <assert.h>

#define _CEL_TASK_PICK_9(...) \
    _CEL_TASK_PICK_9_IMPL(__VA_ARGS__)
#define _CEL_TASK_PICK_9_IMPL(_1, _2, _3, _4, _5, _6, _7, _8, _9, N, ...) N

#define _CEL_TASK_0(Name) \
    typedef struct _CelTaskBox_##Name { \
        CelTaskState state; \
    } _CelTaskBox_##Name; \
    static void _cel_task_body_##Name(uint32_t _cel_task_phase); \
    static void _cel_task_on_cancel_##Name(void *boxPtr) { \
        (void)boxPtr; \
        _cel_task_body_##Name((uint32_t)CEL_TASK_PHASE_CANCEL); \
    } \
    static void _cel_task_fiber_##Name(void *boxPtr) { \
        (void)boxPtr; \
        _cel_task_body_##Name((uint32_t)CEL_TASK_PHASE_RUN); \
        _CelTaskFinishCurrent(); \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED CelTaskStatus Name(void) { \
        CelSession *s = CelSessionCurrent(); \
        assert(s != NULL && #Name " called outside an active CelSession"); \
        CelTaskStatus status = CEL_LITERAL(CelTaskStatus, false, false, false); \
        if (s == NULL) { return status; } \
        if (_CelSessionEnterTaskGroup(s, CEL_ID(#Name))) { \
            _CelTaskBox_##Name *box = (_CelTaskBox_##Name *)_CelSessionResolveSlot( \
                s, CEL_ID(#Name "_tbox"), sizeof(_CelTaskBox_##Name), NULL, NULL, \
                _CelTaskSlotCleanup); \
            if (box != NULL) { \
                box->state.cancelFn = _cel_task_on_cancel_##Name; \
                box->state.boxPtr   = box; \
                status = _CelTaskEnterAndStep(s, &box->state, _cel_task_fiber_##Name, box); \
            } \
        } \
        _CelSessionExitGroup(s); \
        return status; \
    } \
    static void _cel_task_body_##Name(uint32_t _cel_task_phase CEL_MAYBE_UNUSED)

#define _CEL_TASK_GEN(Name, DeclArgs, BoxFields, PackStmts, UnpackArgs) \
    typedef struct _CelTaskBox_##Name { \
        CelTaskState state; \
        BoxFields \
    } _CelTaskBox_##Name; \
    static void _cel_task_body_##Name(uint32_t _cel_task_phase, DeclArgs); \
    static void _cel_task_on_cancel_##Name(void *boxPtr) { \
        _CelTaskBox_##Name *_b = (_CelTaskBox_##Name *)boxPtr; \
        _cel_task_body_##Name((uint32_t)CEL_TASK_PHASE_CANCEL, UnpackArgs); \
    } \
    static void _cel_task_fiber_##Name(void *boxPtr) { \
        _CelTaskBox_##Name *_b = (_CelTaskBox_##Name *)boxPtr; \
        _cel_task_body_##Name((uint32_t)CEL_TASK_PHASE_RUN, UnpackArgs); \
        _CelTaskFinishCurrent(); \
    } \
    CEL_INLINE CEL_MAYBE_UNUSED CelTaskStatus Name(DeclArgs) { \
        CelSession *s = CelSessionCurrent(); \
        assert(s != NULL && #Name " called outside an active CelSession"); \
        CelTaskStatus status = CEL_LITERAL(CelTaskStatus, false, false, false); \
        if (s == NULL) { return status; } \
        if (_CelSessionEnterTaskGroup(s, CEL_ID(#Name))) { \
            _CelTaskBox_##Name *box = (_CelTaskBox_##Name *)_CelSessionResolveSlot( \
                s, CEL_ID(#Name "_tbox"), sizeof(_CelTaskBox_##Name), NULL, NULL, \
                _CelTaskSlotCleanup); \
            if (box != NULL) { \
                box->state.cancelFn = _cel_task_on_cancel_##Name; \
                box->state.boxPtr   = box; \
                PackStmts; \
                status = _CelTaskEnterAndStep(s, &box->state, _cel_task_fiber_##Name, box); \
            } \
        } \
        _CelSessionExitGroup(s); \
        return status; \
    } \
    static void _cel_task_body_##Name(uint32_t _cel_task_phase CEL_MAYBE_UNUSED, DeclArgs)

#define _CEL_TASK_1(Name, T1, a1) \
    _CEL_TASK_GEN( \
        Name, \
        CEL_PP_EXPAND(T1 a1), \
        CEL_PP_EXPAND(T1 a1;), \
        CEL_PP_EXPAND(box->a1 = a1), \
        CEL_PP_EXPAND(_b->a1))

#define _CEL_TASK_2(Name, T1, a1, T2, a2) \
    _CEL_TASK_GEN( \
        Name, \
        CEL_PP_EXPAND(T1 a1, T2 a2), \
        CEL_PP_EXPAND(T1 a1; T2 a2;), \
        CEL_PP_EXPAND(box->a1 = a1; box->a2 = a2), \
        CEL_PP_EXPAND(_b->a1, _b->a2))

#define _CEL_TASK_3(Name, T1, a1, T2, a2, T3, a3) \
    _CEL_TASK_GEN( \
        Name, \
        CEL_PP_EXPAND(T1 a1, T2 a2, T3 a3), \
        CEL_PP_EXPAND(T1 a1; T2 a2; T3 a3;), \
        CEL_PP_EXPAND(box->a1 = a1; box->a2 = a2; box->a3 = a3), \
        CEL_PP_EXPAND(_b->a1, _b->a2, _b->a3))

#define _CEL_TASK_4(Name, T1, a1, T2, a2, T3, a3, T4, a4) \
    _CEL_TASK_GEN( \
        Name, \
        CEL_PP_EXPAND(T1 a1, T2 a2, T3 a3, T4 a4), \
        CEL_PP_EXPAND(T1 a1; T2 a2; T3 a3; T4 a4;), \
        CEL_PP_EXPAND(box->a1 = a1; box->a2 = a2; box->a3 = a3; box->a4 = a4), \
        CEL_PP_EXPAND(_b->a1, _b->a2, _b->a3, _b->a4))

#define CelTask(...) \
    _CEL_TASK_PICK_9( \
        __VA_ARGS__, \
        _CEL_TASK_4, 0, \
        _CEL_TASK_3, 0, \
        _CEL_TASK_2, 0, \
        _CEL_TASK_1, 0, \
        _CEL_TASK_0, 0)(__VA_ARGS__)

#endif /* CELS_DETAIL_TASK_CODEGEN_H */
