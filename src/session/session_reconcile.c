/** @file session_reconcile.c
 * @brief Gap-buffer group movement, invalidation propagation, deterministic dtMs
 *        multi-pass convergence loop, and LIFO subtree pruning.
 */
#define CELS_NO_KWARGS 1
#include "session_internal.h"

void _CelMoveGroupGap(CelSession *s, uint32_t targetLogical) {
    if (targetLogical == s->groupsGapStart) {
        return;
    }
    if (targetLogical < s->groupsGapStart) {
        const uint32_t delta = s->groupsGapStart - targetLogical;
        memmove(&s->groups[s->groupsGapEnd - delta],
                &s->groups[targetLogical],
                (size_t)delta * sizeof(CelSlotGroup));
        s->groupsGapStart -= delta;
        s->groupsGapEnd   -= delta;
    } else {
        const uint32_t delta = targetLogical - s->groupsGapStart;
        memmove(&s->groups[s->groupsGapStart],
                &s->groups[s->groupsGapEnd],
                (size_t)delta * sizeof(CelSlotGroup));
        s->groupsGapStart += delta;
        s->groupsGapEnd   += delta;
    }
}

void _CelInvalidateGroupDescendants(CelSession *s, uint32_t rootLogicalIdx) {
    const uint32_t totalGroups = _CelGroupLogicalCount(s);
    if (rootLogicalIdx >= totalGroups) {
        return;
    }
    CelSlotGroup *const root = _CelGroupAt(s, rootLogicalIdx);
    root->flags |= (uint16_t)CEL_GROUP_FLAG_INVALIDATED;
    for (uint32_t c = rootLogicalIdx + 1u;
         c <= rootLogicalIdx + (uint32_t)root->groupSize && c < totalGroups;
         ++c) {
        _CelGroupAt(s, c)->flags |= (uint16_t)CEL_GROUP_FLAG_INVALIDATED;
    }
}

static void _CelMarkAncestorsContainsInvalidated(CelSession *s, uint32_t groupIdx) {
    if (groupIdx == 0u) {
        return;
    }
    uint32_t curr = _CelGroupAt(s, groupIdx)->parentIndex;
    for (;;) {
        CelSlotGroup *const p = _CelGroupAt(s, curr);
        p->flags |= (uint16_t)CEL_GROUP_FLAG_CONTAINS_INVALIDATED;
        if (curr == 0u) {
            break;
        }
        curr = p->parentIndex;
    }
}

static void _CelDrainInvalidationQueue(CelSession *s) {
    const uint32_t totalGroups = _CelGroupLogicalCount(s);
    while (s->queueCount > 0u) {
        const uint64_t targetKey = s->invalidationQueue[--s->queueCount];
        for (uint32_t i = 0u; i < totalGroups; ++i) {
            CelSlotGroup *const g = _CelGroupAt(s, i);
            if (g->userData == targetKey) {
                g->flags |= (uint16_t)CEL_GROUP_FLAG_INVALIDATED;
                _CelMarkAncestorsContainsInvalidated(s, i);
                break;
            }
            if (g->key == targetKey) {
                g->flags |= (uint16_t)CEL_GROUP_FLAG_INVALIDATED;
                _CelMarkAncestorsContainsInvalidated(s, i);
            }
        }
    }
}

static bool _CelHasDirtyStates(const CelSession *s) {
    for (uint32_t i = 0u; i < s->stateCellCount; ++i) {
        if (s->stateCells[i].inUse && s->stateCells[i].isDirty) {
            return true;
        }
    }
    return false;
}

CelResult _CelSessionStep(CelSession *s, float dtMs) {
    if (s == NULL || s->magic != CEL_SESSION_MAGIC) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.step requires an initialized CelSession");
    }
    if (dtMs < 0.0f || dtMs != dtMs || (dtMs - dtMs) != (dtMs - dtMs)) {
        return CelError.report(
            CEL_ERR_INVALID_ARG, "cels.session", cel_source_here(),
            "Cel.Session.step requires a finite non-negative dtMs");
    }
    if (s->attachedCount == 0u) {
        return CelError.report(
            CEL_ERR_STATE, "cels.session", cel_source_here(),
            "Cel.Session.step called with zero attached root compositions");
    }

    /* Advance deterministic virtual session clock & epoch exactly once per step */
    s->currentDtMs     = dtMs;
    s->elapsedClockMs += (double)dtMs;
    s->stepEpoch      += 1u;

    /* Pull unread cross-session/thread broadcasts onto this session on its owning thread */
    if (s->engine != NULL) {
        _CelEnginePullSessionBroadcasts(s->engine, s);
    }

    /* Transfer next-frame invalidations into active invalidationQueue */
    while (s->nextFrameQueueCount > 0u && s->queueCount < s->maxQueue) {
        s->invalidationQueue[s->queueCount++] = s->nextFrameQueue[--s->nextFrameQueueCount];
    }

    if (s->hasComposedOnce && s->queueCount == 0u &&
        !s->isFullInvalidationPending && !_CelHasDirtyStates(s)) {
        if (CelSessionCurrent() == NULL || !CelSessionCurrent()->isRecomposing) {
            _CelSessionSetCurrent(s);
        }
        return CEL_OK;
    }
    s->isFullInvalidationPending = false;

    CelSession *const prevSession      = CelSessionCurrent();
    const bool        restorePrev      = (prevSession != NULL && prevSession->isRecomposing);
    void *const       prevRootUserData = s->activeRootUserData;
    _CelSessionSetCurrent(s);

    uint32_t iterations  = 0u;
    s->isRecomposing     = true;
    s->eventHandlerDepth = 0u;

    for (;;) {
        if (++iterations > s->maxDrainIterations) {
            s->isRecomposing      = false;
            s->eventHandlerDepth  = 0u;
            s->activeRootUserData = prevRootUserData;
            _CelSessionSetCurrent(restorePrev ? prevSession : s);
            return CelError.report(
                CEL_ERR_DID_NOT_CONVERGE, "cels.session", cel_source_here(),
                "Recomposition exceeded maxDrainIterations (%u) without converging",
                s->maxDrainIterations);
        }

        (void)_CelStatePublishDirty(s);
        _CelDrainInvalidationQueue(s);

        s->currentDepth          = 0u;
        s->logicalCursor         = 0u;
        s->currentStateOrdinal   = 0u;
        s->currentSlotOrdinal    = 0u;
        s->currentCleanupOrdinal = 0u;

        for (uint32_t i = 0u; i < s->attachedCount; ++i) {
            CelAttachedRoot *const root = &s->attachedRoots[i];
            if (!root->isAttached || root->rootFn == NULL) {
                continue;
            }
            bool alive = true;
            if (root->evalFn != NULL) {
                alive = root->evalFn(root->evalCtx);
            }
            if (alive) {
                s->activeRootUserData = root->userData;
                if (_CelSessionEnterComposition(s, root->key)) {
                    root->rootFn(root->userData);
                }
                _CelSessionExitGroup(s);
            } else {
                _CelPruneSubtreeByKey(s, root->key);
            }
        }

        if (s->currentDepth != 0u) {
            s->isRecomposing      = false;
            s->eventHandlerDepth  = 0u;
            s->activeRootUserData = prevRootUserData;
            _CelSessionSetCurrent(restorePrev ? prevSession : s);
            return CelError.report(
                CEL_ERR_STATE, "cels.session", cel_source_here(),
                "Unbalanced composable/cel_key/CelProvider scope depth (%u != 0)",
                s->currentDepth);
        }

        /* Publish any staged mutations emitted by cel_connect / tasks during this pass */
        (void)_CelStatePublishDirty(s);
        if (s->queueCount == 0u) {
            break;
        }
    }

    /* Transfer next-frame task/transition invalidations for the subsequent step */
    while (s->nextFrameQueueCount > 0u && s->queueCount < s->maxQueue) {
        s->invalidationQueue[s->queueCount++] = s->nextFrameQueue[--s->nextFrameQueueCount];
    }

    _CelEventRetireConsumed(s);

    if (s->postStepHook != NULL) {
        s->postStepHook(s, s->postStepUserData);
    }

    s->hasComposedOnce    = true;
    s->isRecomposing      = false;
    s->eventHandlerDepth  = 0u;
    s->activeRootUserData = prevRootUserData;
    _CelSessionSetCurrent(restorePrev ? prevSession : s);
    return CEL_OK;
}

void _CelPruneSubtree(CelSession *s, uint32_t rootLogicalIdx) {
    const uint32_t totalGroups = _CelGroupLogicalCount(s);
    if (rootLogicalIdx >= totalGroups) {
        return;
    }
    CelSlotGroup *const root           = _CelGroupAt(s, rootLogicalIdx);
    const uint32_t      groupsToRemove = 1u + (uint32_t)root->groupSize;
    const uint32_t      parentIdx      = root->parentIndex;

    /* Strict LIFO teardown: children detach before parents */
    for (uint32_t i = groupsToRemove; i > 0u; --i) {
        const uint32_t      targetLogical = rootLogicalIdx + (i - 1u);
        CelSlotGroup *const g             = _CelGroupAt(s, targetLogical);
        const uint32_t      gid           = (uint32_t)g->userData;

        _CelFireCleanupsForGroup(s, gid);
        if ((g->flags & CEL_GROUP_FLAG_HAS_COMPONENTS) != 0u) {
            _CelSessionPurgeGroupComponents(s, g->userData);
        }
        _CelStateUnsubscribeKey(s, g->userData);
        _CelStateUnsubscribeKey(s, g->key);
        _CelEventUnsubscribeGroup(s, g->userData);
        _CelReleaseSlotsForGroup(s, gid);
    }

    if (rootLogicalIdx > 0u) {
        uint32_t curr = parentIdx;
        for (;;) {
            CelSlotGroup *const p = _CelGroupAt(s, curr);
            assert(p->groupSize >= groupsToRemove);
            p->groupSize -= (uint16_t)groupsToRemove;
            if (curr == 0u) {
                break;
            }
            curr = p->parentIndex;
        }
    }

    _CelMoveGroupGap(s, totalGroups);
    memmove(&s->groups[rootLogicalIdx],
            &s->groups[rootLogicalIdx + groupsToRemove],
            (size_t)(totalGroups - rootLogicalIdx - groupsToRemove) * sizeof(CelSlotGroup));
    s->groupsGapStart -= groupsToRemove;

    for (uint32_t i = rootLogicalIdx; i < s->groupsGapStart; ++i) {
        if (s->groups[i].parentIndex >= rootLogicalIdx + groupsToRemove) {
            s->groups[i].parentIndex -= groupsToRemove;
        }
    }
}

void _CelPruneSubtreeByKey(CelSession *s, CelId key) {
    if (s == NULL || key == 0u) {
        return;
    }
    const uint32_t totalGroups = _CelGroupLogicalCount(s);
    for (uint32_t i = 0u; i < totalGroups; ++i) {
        if (_CelGroupAt(s, i)->key == key) {
            _CelPruneSubtree(s, i);
            return;
        }
    }
}
