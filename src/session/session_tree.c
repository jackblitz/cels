/** @file session_tree.c
 * @brief Tree cursor scope entry/exit, O(1) memcmp parameter-equality skipping,
 *        zero-malloc reorderScratch sibling moves, and active group queries.
 */
#define CELS_NO_KWARGS 1
#include "session_internal.h"

bool _CelSessionEnterComposition(CelSession *s, CelId rootKey) {
    assert(s != NULL && "CelComposition entered with NULL session");
    if (s->currentDepth >= CEL_MAX_DEPTH) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
            "Composition depth limit (%u) exceeded", (unsigned)CEL_MAX_DEPTH);
        return false;
    }

    /* Multi-root sessions mount roots after depth 0 as top-level sibling groups or at cursor */
    if (s->currentDepth > 0u) {
        return _CelSessionEnterGroup(s, rootKey, NULL, 0u, NULL);
    }

    const uint32_t totalGroups = _CelGroupLogicalCount(s);
    const uint32_t cursor      = s->logicalCursor;
    uint32_t       matchIdx    = UINT32_MAX;

    for (uint32_t i = cursor; i < totalGroups;) {
        CelSlotGroup *const cand = _CelGroupAt(s, i);
        if (cand->parentIndex == i && cand->key == rootKey) {
            matchIdx = i;
            break;
        }
        i += 1u + (uint32_t)cand->groupSize;
    }

    const uint32_t depth = s->currentDepth++;
    s->pathKeyStack[depth]        = _CelHashMix64(14695981039346656037ULL, rootKey);
    s->siblingOrdinalStack[depth] = 0u;
    s->currentStateOrdinal        = 0u;
    s->currentSlotOrdinal         = 0u;
    s->currentCleanupOrdinal      = 0u;

    if (matchIdx != UINT32_MAX) {
        if (matchIdx != cursor) {
            /* Prune obsolete unattached roots before matchIdx */
            while (s->logicalCursor < matchIdx) {
                const uint32_t removed = 1u + (uint32_t)_CelGroupAt(s, s->logicalCursor)->groupSize;
                _CelPruneSubtree(s, s->logicalCursor);
                matchIdx -= removed;
            }
        }
        CelSlotGroup *const root = _CelGroupAt(s, cursor);
        if (s->hasComposedOnce &&
            (root->flags & (CEL_GROUP_FLAG_INVALIDATED | CEL_GROUP_FLAG_CONTAINS_INVALIDATED)) == 0u) {
            s->activeStack[depth]     = 0u;
            s->groupIndexStack[depth] = cursor;
            s->logicalCursor          = cursor + 1u + (uint32_t)root->groupSize;
            return false;
        }
        root->flags &= (uint16_t)~(CEL_GROUP_FLAG_INVALIDATED | CEL_GROUP_FLAG_CONTAINS_INVALIDATED);
        s->activeStack[depth]       = 1u;
        s->groupIndexStack[depth]   = cursor;
        s->oldGroupSizeStack[depth] = root->groupSize;
        s->currentGroupIndex        = cursor;
        s->logicalCursor            = cursor + 1u;
        _CelSessionBeginGroupComponents(s, root->userData);
        return true;
    }

    if (totalGroups >= s->maxGroups) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
            "Group capacity (%u) reached while mounting root composition", s->maxGroups);
        s->activeStack[depth] = 0u;
        return false;
    }

    _CelMoveGroupGap(s, cursor);
    const uint64_t gid = s->nextGroupId++;
    s->groups[s->groupsGapStart] = (CelSlotGroup){
        rootKey, gid, cursor, UINT32_MAX, 0u, 0u, 0u, (uint16_t)CEL_GROUP_FLAG_FRESH_MOUNT
    };
    s->groupsGapStart++;

    for (uint32_t i = cursor + 1u; i <= totalGroups; ++i) {
        CelSlotGroup *const g = _CelGroupAt(s, i);
        if (g->parentIndex >= cursor) {
            g->parentIndex += 1u;
        }
    }

    s->activeStack[depth]       = 1u;
    s->groupIndexStack[depth]   = cursor;
    s->oldGroupSizeStack[depth] = 0u;
    s->currentGroupIndex        = cursor;
    s->logicalCursor            = cursor + 1u;
    return true;
}

static bool _CelEnterChildGroupCommon(
    CelSession *s,
    CelId       key,
    const void *argBytes,
    size_t      argSize,
    void      **outArgSlot,
    bool        allowSkip)
{
    assert(s != NULL && s->currentDepth > 0u && "Child group entered outside a root CelComposition");
    if (s->currentDepth >= CEL_MAX_DEPTH) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
            "Exceeded maximum composition nesting depth (%u)", (unsigned)CEL_MAX_DEPTH);
        return false;
    }

    const uint32_t depth = s->currentDepth++;
    s->stateOrdinalStack[depth - 1u]   = s->currentStateOrdinal;
    s->slotOrdinalStack[depth - 1u]    = s->currentSlotOrdinal;
    s->cleanupOrdinalStack[depth - 1u] = s->currentCleanupOrdinal;
    s->activeStack[depth]              = 0u;

    const uint16_t sibOrd      = s->siblingOrdinalStack[depth - 1u]++;
    s->siblingOrdinalStack[depth] = 0u;

    const uint32_t totalGroups = _CelGroupLogicalCount(s);
    const uint32_t cursor      = s->logicalCursor;
    const uint32_t parentIdx   = s->groupIndexStack[depth - 1u];
    const uint32_t parentEnd   = parentIdx + 1u + (uint32_t)_CelGroupAt(s, parentIdx)->groupSize;

    if (key == 0u) {
        key = CelKeyIndex(_CelGroupAt(s, parentIdx)->key, (uint64_t)sibOrd + 1u);
    }

    /* Deterministic structural pathKey from root-to-leaf ancestor chain + sibling ordinal */
    const uint64_t stepHash = _CelHashMix64(s->pathKeyStack[depth - 1u], key);
    s->pathKeyStack[depth]  = _CelHashMix64(stepHash, (uint64_t)sibOrd);

    /* Sibling scan within active parent subtree */
    uint32_t matchIdx = UINT32_MAX;
    for (uint32_t i = cursor; i < parentEnd;) {
        CelSlotGroup *const cand = _CelGroupAt(s, i);
        if (cand->key == key) {
            matchIdx = i;
            break;
        }
        i += 1u + (uint32_t)cand->groupSize;
    }

    /* Zero-malloc sibling move using pre-carved s->reorderScratch */
    if (matchIdx != UINT32_MAX && matchIdx != cursor) {
        const uint32_t movedCount = 1u + (uint32_t)_CelGroupAt(s, matchIdx)->groupSize;
        assert(movedCount <= s->maxGroups);
        _CelMoveGroupGap(s, totalGroups);
        memcpy(s->reorderScratch, &s->groups[matchIdx], (size_t)movedCount * sizeof(CelSlotGroup));
        memmove(&s->groups[cursor + movedCount],
                &s->groups[cursor],
                (size_t)(matchIdx - cursor) * sizeof(CelSlotGroup));
        memcpy(&s->groups[cursor], s->reorderScratch, (size_t)movedCount * sizeof(CelSlotGroup));

        for (uint32_t i = 1u; i < totalGroups; ++i) {
            const uint32_t parent = s->groups[i].parentIndex;
            if (parent >= matchIdx && parent < (matchIdx + movedCount)) {
                s->groups[i].parentIndex = cursor + (parent - matchIdx);
            } else if (parent >= cursor && parent < matchIdx) {
                s->groups[i].parentIndex = parent + movedCount;
            }
        }
    }

    if (matchIdx != UINT32_MAX) {
        CelSlotGroup *const cached = _CelGroupAt(s, cursor);
        bool argsMatch = true;
        if (argSize > 0u && argBytes != NULL) {
            if (cached->argOffset == UINT32_MAX || cached->argSize != (uint16_t)argSize) {
                argsMatch = false;
            } else if (memcmp(&s->dataArena[cached->argOffset], argBytes, argSize) != 0) {
                argsMatch = false;
            }
        }

        if (allowSkip && argsMatch &&
            (cached->flags & (CEL_GROUP_FLAG_INVALIDATED | CEL_GROUP_FLAG_CONTAINS_INVALIDATED)) == 0u) {
            s->activeStack[depth]     = 0u;
            s->groupIndexStack[depth] = cursor;
            s->logicalCursor         += 1u + (uint32_t)cached->groupSize;
            return false;
        }

        if (argSize > 0u && argBytes != NULL) {
            bool created = false;
            void *const argSlot = _CelSessionAllocSlotFixed(
                s, (uint32_t)cached->userData, CEL_SLOT_ORD_GROUP_ARGS, argSize, &created);
            (void)created;
            if (argSlot != NULL) {
                memcpy(argSlot, argBytes, argSize);
                cached->argOffset = (uint32_t)((uint8_t *)argSlot - s->dataArena);
                cached->argSize   = (uint16_t)argSize;
                if (outArgSlot != NULL) {
                    *outArgSlot = argSlot;
                }
            }
        }

        cached->flags &= (uint16_t)~(CEL_GROUP_FLAG_INVALIDATED | CEL_GROUP_FLAG_CONTAINS_INVALIDATED);
        s->activeStack[depth]       = 1u;
        s->groupIndexStack[depth]   = cursor;
        s->oldGroupSizeStack[depth] = cached->groupSize;
        s->currentGroupIndex        = cursor;
        s->currentStateOrdinal      = 0u;
        s->currentSlotOrdinal       = 0u;
        s->currentCleanupOrdinal    = 0u;
        s->logicalCursor            = cursor + 1u;
        _CelSessionBeginGroupComponents(s, cached->userData);
        return true;
    }

    if (totalGroups >= s->maxGroups) {
        (void)CelError.report(
            CEL_ERR_CAPACITY, "cels.session", cel_source_here(),
            "Group capacity (%u) exhausted while mounting composable (key=0x%016llx)",
            s->maxGroups, (unsigned long long)key);
        s->activeStack[depth] = 0u;
        return false;
    }

    _CelMoveGroupGap(s, cursor);
    const uint64_t gid = s->nextGroupId++;
    s->groups[s->groupsGapStart] = (CelSlotGroup){
        key, gid, parentIdx, UINT32_MAX, 0u, 0u, 0u, (uint16_t)CEL_GROUP_FLAG_FRESH_MOUNT
    };
    s->groupsGapStart++;

    for (uint32_t i = cursor + 1u; i <= totalGroups; ++i) {
        CelSlotGroup *const g = _CelGroupAt(s, i);
        if (g->parentIndex >= cursor) {
            g->parentIndex += 1u;
        }
    }
    for (uint32_t anc = parentIdx;;) {
        CelSlotGroup *const g = _CelGroupAt(s, anc);
        g->groupSize += 1u;
        if (anc == 0u || g->parentIndex == anc) {
            break;
        }
        anc = g->parentIndex;
    }

    CelSlotGroup *const mounted = _CelGroupAt(s, cursor);
    if (argSize > 0u && argBytes != NULL) {
        bool created = false;
        void *const argSlot = _CelSessionAllocSlotFixed(
            s, (uint32_t)gid, CEL_SLOT_ORD_GROUP_ARGS, argSize, &created);
        (void)created;
        if (argSlot != NULL) {
            memcpy(argSlot, argBytes, argSize);
            mounted->argOffset = (uint32_t)((uint8_t *)argSlot - s->dataArena);
            mounted->argSize   = (uint16_t)argSize;
            if (outArgSlot != NULL) {
                *outArgSlot = argSlot;
            }
        }
    }

    s->activeStack[depth]       = 1u;
    s->groupIndexStack[depth]   = cursor;
    s->oldGroupSizeStack[depth] = 0u;
    s->currentGroupIndex        = cursor;
    s->currentStateOrdinal      = 0u;
    s->currentSlotOrdinal       = 0u;
    s->currentCleanupOrdinal    = 0u;
    s->logicalCursor            = cursor + 1u;
    return true;
}

bool _CelSessionEnterGroup(
    CelSession *s,
    CelId       key,
    const void *argBytes,
    size_t      argSize,
    void      **outArgSlot)
{
    if (outArgSlot != NULL) {
        *outArgSlot = NULL;
    }
    if (s == NULL) {
        return false;
    }
    return _CelEnterChildGroupCommon(s, key, argBytes, argSize, outArgSlot, true);
}

bool _CelSessionEnterKeyScope(CelSession *s, CelId key) {
    if (s == NULL) {
        return false;
    }
    return _CelEnterChildGroupCommon(s, key, NULL, 0u, NULL, false);
}

bool _CelSessionEnterTaskGroup(CelSession *s, CelId key) {
    if (s == NULL) {
        return false;
    }
    return _CelEnterChildGroupCommon(s, key, NULL, 0u, NULL, false);
}

void _CelSessionExitGroup(CelSession *s) {
    if (s == NULL || s->currentDepth == 0u) {
        return;
    }
    const uint32_t depth    = --s->currentDepth;
    const uint32_t groupIdx = s->groupIndexStack[depth];

    if (s->activeStack[depth] != 0u) {
        uint32_t expectedEnd = groupIdx + 1u + (uint32_t)_CelGroupAt(s, groupIdx)->groupSize;
        while (s->logicalCursor < expectedEnd &&
               s->logicalCursor < _CelGroupLogicalCount(s)) {
            CelSlotGroup *const dead    = _CelGroupAt(s, s->logicalCursor);
            const uint32_t      removed = 1u + (uint32_t)dead->groupSize;
            _CelPruneSubtree(s, s->logicalCursor);
            expectedEnd -= removed;
        }

        CelSlotGroup *const g   = _CelGroupAt(s, groupIdx);
        const uint32_t      gid = (uint32_t)g->userData;

        /* Trim any removed trailing cel_remember slots after an invalidateAll code change */
        _CelTrimTrailingSlotsForGroup(s, gid, s->currentSlotOrdinal);

        /* Reconcile declarative cel_has components (stages CEL_OP_REMOVE if omitted) */
        if ((g->flags & CEL_GROUP_FLAG_HAS_COMPONENTS) != 0u) {
            _CelSessionReconcileGroupComponents(s, g->userData);
        }

        /* Compute direct child count and fire onExit(childCount) hooks */
        uint32_t       directChildren = 0u;
        const uint32_t finalEnd       = groupIdx + 1u + (uint32_t)g->groupSize;
        for (uint32_t c = groupIdx + 1u; c < finalEnd;) {
            const CelSlotGroup *const cg = _CelGroupAt(s, c);
            ++directChildren;
            c += 1u + (uint32_t)cg->groupSize;
        }
        g->nodeCount = (uint16_t)directChildren;
        _CelFireExitHooksForGroup(s, gid, directChildren);

        g->flags &= (uint16_t)~CEL_GROUP_FLAG_FRESH_MOUNT;
        assert(g->groupSize == (s->logicalCursor - 1u) - groupIdx);
    }

    if (depth > 0u) {
        s->currentGroupIndex     = s->groupIndexStack[depth - 1u];
        s->currentStateOrdinal   = s->stateOrdinalStack[depth - 1u];
        s->currentSlotOrdinal    = s->slotOrdinalStack[depth - 1u];
        s->currentCleanupOrdinal = s->cleanupOrdinalStack[depth - 1u];
    }
}

bool _CelSessionIsGroupActive(const CelSession *s) {
    return (s != NULL && s->currentDepth > 0u && s->activeStack[s->currentDepth - 1u] != 0u);
}

bool _CelSessionIsFreshMount(const CelSession *s) {
    if (!_CelSessionIsGroupActive(s)) {
        return false;
    }
    return (_CelGroupAt(s, s->currentGroupIndex)->flags & CEL_GROUP_FLAG_FRESH_MOUNT) != 0u;
}

CelId _CelSessionCurrentGroupId(const CelSession *s) {
    if (s == NULL) {
        s = CelSessionCurrent();
    }
    if (s == NULL || s->currentDepth == 0u) {
        return 0u;
    }
    return _CelGroupAt(s, s->currentGroupIndex)->userData;
}
