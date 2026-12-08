/** @file state_internal.h
 * @brief Private state migration and buffer seeding helpers shared between
 *        src/state/state_registry.c, src/state/state_migration.c, and
 *        src/session/session_slots.c.
 */
#ifndef CELS_STATE_INTERNAL_H
#define CELS_STATE_INTERNAL_H

#include "../session/session_internal.h"

void _CelSeedStateDefaults(
    void                  *dst,
    size_t                 size,
    const void            *initVal,
    const CelStructSchema *schema);

void _CelStateMigrateBuffer(
    const CelSession      *session,
    uint64_t               pathKey,
    uint64_t               oldTypeId,
    const void            *oldBytes,
    size_t                 oldSize,
    const CelStructSchema *oldSchema,
    uint64_t               newTypeId,
    void                  *newBytes,
    size_t                 newSize,
    const CelStructSchema *newSchema,
    const void            *initVal,
    uint32_t               newFlags);

void *_CelStateMigrateActiveCell(
    CelSession            *session,
    CelStateCell          *cell,
    uint64_t               newTypeId,
    size_t                 newSize,
    uint64_t               newSchemaHash,
    uint32_t               newFlags,
    const void            *initVal,
    const CelStructSchema *newSchema);

#endif /* CELS_STATE_INTERNAL_H */
