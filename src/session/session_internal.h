/** @file session_internal.h
 * @brief Private 32B CelSlotGroup, CelSlotEntry, CelCleanupHook, CelComponentEntry,
 *        and inline gap-buffer helpers shared across src/session/, src/state/,
 *        src/event/, and src/task/.
 */
#ifndef CELS_SESSION_INTERNAL_H
#define CELS_SESSION_INTERNAL_H

#include "cels/cels.h"

#define CEL_GROUP_FLAG_INVALIDATED          (1u << 0)
#define CEL_GROUP_FLAG_CONTAINS_INVALIDATED (1u << 1)
#define CEL_GROUP_FLAG_FRESH_MOUNT          (1u << 2)
#define CEL_GROUP_FLAG_PROVIDER             (1u << 3)
#define CEL_GROUP_FLAG_HAS_COMPONENTS       (1u << 4)

#define CEL_SLOT_ORD_GROUP_ARGS 0xFFFEu
#define CEL_SLOT_ORD_PROVIDER   0xFFFDu

#define CEL_PATH_DOMAIN_STATE   0x53544154455F5631ULL /* "STATE_V1" */
#define CEL_PATH_DOMAIN_SLOT    0x534C4F545F5F5631ULL /* "SLOT__V1" */

/** 32-byte cache-aligned slot-table group record. */
typedef struct CelSlotGroup {
    uint64_t key;         /*  8 B (offset  0): Callsite / cel_key sibling key */
    uint64_t userData;    /*  8 B (offset  8): Globally unique monotonic groupId */
    uint32_t parentIndex; /*  4 B (offset 16): Logical parent group index */
    uint32_t argOffset;   /*  4 B (offset 20): Offset in dataArena of cached args */
    uint16_t argSize;     /*  2 B (offset 24): Exact byte size of cached args */
    uint16_t groupSize;   /*  2 B (offset 26): Transitive child group count */
    uint16_t nodeCount;   /*  2 B (offset 28): Direct child tally */
    uint16_t flags;       /*  2 B (offset 30): CEL_GROUP_FLAG_* bitmask */
} CelSlotGroup;

CEL_STATIC_ASSERT(sizeof(CelSlotGroup) == 32u, cel_slot_group_size_32);

/** 48-byte ordinal-keyed persistent slot record inside session->slots. */
typedef struct CelSlotEntry {
    uint64_t pathKey;     /*  8 B: Structural ancestor + ordinal path hash */
    uint64_t typeId;      /*  8 B: Nominal type hash */
    uint64_t schemaHash;  /*  8 B: Structural CelSchema layout hash (or userSize) */
    uint32_t groupId;     /*  4 B: Owning group's monotonic groupId */
    uint32_t arenaOffset; /*  4 B: Byte offset in session->dataArena */
    uint32_t alignedSize; /*  4 B: 16B-aligned allocation span in dataArena */
    uint32_t userSize;    /*  4 B: Exact sizeof(T) */
    uint16_t slotOrdinal; /*  2 B: 0-based ordinal within owning group */
    uint16_t flags;       /*  2 B: CelStateFlags bitmask */
    uint32_t _pad0;       /*  4 B -> 48 B */
} CelSlotEntry;

CEL_STATIC_ASSERT(sizeof(CelSlotEntry) == 48u, cel_slot_entry_size_48);

/** 32-byte ordinal-disambiguated lifecycle cleanup record. */
typedef struct CelCleanupHook {
    uint64_t groupKey;
    void    *instance;
    void   (*exitFn)(uint32_t childCount, void *instance, CelSession *session);
    void   (*detachFn)(void *instance, CelSession *session);
    uint32_t groupId;
    uint16_t hookOrdinal;
    uint16_t _pad0;
} CelCleanupHook;

/** Per-group declarative cel_has component tracking record. */
typedef struct CelComponentEntry {
    uint64_t groupId;
    uint64_t typeKey;
    uint64_t valueHash;
    uint32_t size;
    bool     seenThisPass;
    uint8_t  _pad0[3];
} CelComponentEntry;

/** Header stored in dataArena for CelProvider value-copied context slots. */
typedef struct CelProviderRecord {
    uint64_t typeId;
    uint32_t size;
    uint32_t _pad0;
} CelProviderRecord;

CEL_STATIC_ASSERT(sizeof(CelProviderRecord) == 16u, cel_provider_record_size_16);

/* ============================================================================
 * Inline Gap-Buffer Group Indexing Helpers
 * ============================================================================ */

CEL_INLINE uint32_t _CelGroupLogicalCount(const CelSession *s) {
    return (s->maxGroups - s->groupsGapEnd) + s->groupsGapStart;
}

CEL_INLINE uint32_t _CelGroupLogicalToPhysical(const CelSession *s, uint32_t logicalIdx) {
    return (logicalIdx < s->groupsGapStart)
               ? logicalIdx
               : (logicalIdx + (s->groupsGapEnd - s->groupsGapStart));
}

CEL_INLINE CelSlotGroup *_CelGroupAt(const CelSession *s, uint32_t logicalIdx) {
    return &s->groups[_CelGroupLogicalToPhysical(s, logicalIdx)];
}

/* ============================================================================
 * Cross-Module Internal Session, State, Event & Engine Helpers
 * ============================================================================ */

void     _CelSessionSetCurrent(CelSession *session);
void     _CelMoveGroupGap(CelSession *s, uint32_t targetLogical);
void     _CelSessionInvalidateKeyImmediate(CelSession *session, CelId key);
void     _CelInvalidateGroupDescendants(CelSession *s, uint32_t rootLogicalIdx);
void     _CelPruneSubtree(CelSession *s, uint32_t rootLogicalIdx);
void     _CelPruneSubtreeByKey(CelSession *s, CelId key);

void    *_CelSessionAllocDataHigh(CelSession *s, size_t sizeBytes);
void    *_CelSessionAllocSlotFixed(
    CelSession *s,
    uint32_t    groupId,
    uint16_t    specialOrdinal,
    size_t      sizeBytes,
    bool       *outWasCreated);
void     _CelFireExitHooksForGroup(CelSession *s, uint32_t groupId, uint32_t childCount);
void     _CelFireCleanupsForGroup(CelSession *s, uint32_t groupId);
void     _CelReleaseSlotsForGroup(CelSession *s, uint32_t groupId);
void     _CelTrimTrailingSlotsForGroup(CelSession *s, uint32_t groupId, uint16_t usedSlotCount);

void     _CelSessionBeginGroupComponents(CelSession *s, uint64_t groupId);
void     _CelSessionReconcileGroupComponents(CelSession *s, uint64_t groupId);
void     _CelSessionPurgeGroupComponents(CelSession *s, uint64_t groupId);

uint64_t _CelHashMix64(uint64_t seed, uint64_t word);
uint64_t _CelSessionComputePathKey(const CelSession *session, uint64_t domainTag, uint16_t localOrdinal);

uint32_t _CelStatePublishDirty(CelSession *session);
void     _CelStateUnsubscribeKey(CelSession *session, uint64_t groupIdOrKey);

void     _CelEventQueueReset(CelEventQueue *queue);
void     _CelEventUnsubscribeGroup(CelSession *session, uint64_t groupId);
void     _CelEventRetireConsumed(CelSession *session);
void     _CelEventDeliverBroadcastToSession(
    CelSession *session,
    uint64_t    typeId,
    const void *payload,
    size_t      size);

void     _CelTaskNotifyEventWaiters(CelSession *session, CelEventRecord *rec);
bool     _CelTaskEventShouldWait(CelSession *session, uint64_t groupId);
void     _CelTaskCancelWaitersForGroup(CelSession *session, uint64_t groupId);

void     _CelEnginePullSessionBroadcasts(struct CelEngine *engine, CelSession *session);

#endif /* CELS_SESSION_INTERNAL_H */
