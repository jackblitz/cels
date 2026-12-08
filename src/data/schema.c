/** @file schema.c
 * @brief CelSchema reflection hashing, layout/value validation, ambient-arena field diffing,
 *        transactional patching, automatic field migration, and struct/enum catalogs.
 */
#include "cels/data/schema.h"
#include "cels/memory/memory.h"
#include "cels/text/format.h"

#include <string.h>

#define CEL_SCHEMA_CATALOG_CAPACITY 256u
#define CEL_FNV1A_OFFSET_64         14695981039346656037ULL
#define CEL_FNV1A_PRIME_64          1099511628211ULL

static uint64_t _CelFnvMixBytes(uint64_t h, const void *bytes, size_t len) {
    const uint8_t *const p = (const uint8_t *)bytes;
    for (size_t i = 0u; i < len; ++i) {
        h ^= (uint64_t)p[i];
        h *= CEL_FNV1A_PRIME_64;
    }
    return h;
}

static uint64_t _CelFnvMixCstr(uint64_t h, const char *s) {
    return (s == NULL) ? _CelFnvMixBytes(h, "", 1u) : _CelFnvMixBytes(h, s, strlen(s) + 1u);
}

static uint64_t _CelFnvMixU64(uint64_t h, uint64_t v) {
    uint8_t buf[8];
    for (uint32_t i = 0u; i < 8u; ++i) {
        buf[i] = (uint8_t)((v >> (i * 8u)) & 0xFFu);
    }
    return _CelFnvMixBytes(h, buf, sizeof(buf));
}

static bool _CelTypeNameHasPointerStar(const char *typeName) {
    if (typeName == NULL) { return false; }
    for (const char *p = typeName; *p != '\0'; ++p) {
        if (*p == '*') { return true; }
    }
    return false;
}

static bool _CelFieldIsPointerBearing(const CelFieldDesc *f) {
    if (f == NULL) { return false; }
    if ((f->flags & (uint32_t)CEL_FIELD_FLAG_BORROWED_PTR) != 0u) { return true; }
    if (f->kind == CEL_FIELD_PTR || f->kind == CEL_FIELD_STR || f->kind == CEL_FIELD_BYTES) {
        return true;
    }
    return f->kind == CEL_FIELD_OPAQUE && _CelTypeNameHasPointerStar(f->typeName);
}

static bool _CelFloat32IsFinite(float v) {
    uint32_t bits = 0u;
    memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

static bool _CelFloat64IsFinite(double v) {
    uint64_t bits = 0u;
    memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7FF0000000000000ULL) != 0x7FF0000000000000ULL;
}

uint64_t _CelSchemaTypeId(const CelStructSchema *schema) {
    if (schema == NULL || schema->typeName == NULL || schema->typeName[0] == '\0') { return 0u; }
    if (schema->typeId != 0u) { return schema->typeId; }
    const uint64_t h = CelString.hash64(schema->typeName, strlen(schema->typeName));
    return (h == 0u) ? 1u : h;
}

uint64_t _CelSchemaFieldId(const CelStructSchema *schema, const CelFieldDesc *field) {
    if (schema == NULL || field == NULL || field->name == NULL) { return 0u; }
    uint64_t h = _CelFnvMixCstr(CEL_FNV1A_OFFSET_64, schema->typeName);
    h = _CelFnvMixCstr(h, field->name);
    return (h == 0u) ? 1u : h;
}

bool _CelSchemaHasPointerFields(const CelStructSchema *schema) {
    if (schema == NULL) { return false; }
    if (schema->hasPointerFields) { return true; }
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        if (_CelFieldIsPointerBearing(&schema->fields[i])) { return true; }
    }
    return false;
}

uint64_t _CelSchemaComputeLayoutHash(const CelStructSchema *schema) {
    if (schema == NULL) { return 0u; }
    uint64_t h = _CelFnvMixCstr(CEL_FNV1A_OFFSET_64, schema->typeName);
    h = _CelFnvMixU64(h, (uint64_t)schema->size);
    h = _CelFnvMixU64(h, (uint64_t)schema->align);
    h = _CelFnvMixU64(h, (uint64_t)schema->fieldCount);
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        const CelFieldDesc *const f = &schema->fields[i];
        CelFieldKind kind = f->kind;
        if (kind == CEL_FIELD_OPAQUE && _CelTypeNameHasPointerStar(f->typeName)) {
            kind = CEL_FIELD_PTR;
        }
        h = _CelFnvMixCstr(h, f->name);
        h = _CelFnvMixU64(h, (uint64_t)kind);
        h = _CelFnvMixU64(h, (uint64_t)f->offset);
        h = _CelFnvMixU64(h, (uint64_t)f->size);
        h = _CelFnvMixU64(h, (uint64_t)f->count);
        if (kind == CEL_FIELD_OPAQUE || kind == CEL_FIELD_PTR) {
            h = _CelFnvMixCstr(h, f->typeName);
        }
    }
    return (h == 0u) ? 1u : h;
}

void _CelSchemaInitLazy(CelStructSchema *schema, CelFieldDesc *mutableFields) {
    if (schema == NULL) {
        return;
    }
    bool hasPtr = schema->hasPointerFields;
    if (mutableFields != NULL) {
        for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
            if (mutableFields[i].kind == CEL_FIELD_OPAQUE &&
                _CelTypeNameHasPointerStar(mutableFields[i].typeName)) {
                mutableFields[i].kind  = CEL_FIELD_PTR;
                mutableFields[i].flags |= (uint32_t)CEL_FIELD_FLAG_BORROWED_PTR;
            }
            if (_CelFieldIsPointerBearing(&mutableFields[i])) {
                hasPtr = true;
            }
        }
    }
    schema->hasPointerFields = hasPtr;
    schema->layoutHash       = _CelSchemaComputeLayoutHash(schema);
    __atomic_store_n(&schema->typeId, _CelSchemaTypeId(schema), __ATOMIC_RELEASE);
}

const CelFieldDesc *_CelSchemaFindField(const CelStructSchema *schema, CelStr name) {
    if (schema == NULL || schema->fields == NULL || name.data == NULL || name.length == 0u) {
        return NULL;
    }
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        const CelFieldDesc *const f = &schema->fields[i];
        if (f->name != NULL && CelString.equals(CelStrCstr(f->name), name)) {
            return f;
        }
    }
    return NULL;
}

const CelFieldDesc *_CelSchemaFindFieldById(const CelStructSchema *schema, uint64_t fieldId) {
    if (schema == NULL || schema->fields == NULL || fieldId == 0u) {
        return NULL;
    }
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        const CelFieldDesc *const f = &schema->fields[i];
        if (_CelSchemaFieldId(schema, f) == fieldId) {
            return f;
        }
    }
    return NULL;
}

CelResult _CelSchemaValidate(const CelStructSchema *schema) {
    if (schema == NULL || schema->typeName == NULL || schema->typeName[0] == '\0') {
        return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                               "Struct schema or typeName is NULL");
    }
    if (schema->size == 0u || schema->align == 0u || (schema->align & (schema->align - 1u)) != 0u) {
        return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                               "Schema '%s' has invalid size (%zu) or align (%zu)",
                               schema->typeName, schema->size, schema->align);
    }
    if (schema->fieldCount > 0u && schema->fields == NULL) {
        return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                               "Schema '%s' declares %u fields with NULL fields pointer",
                               schema->typeName, schema->fieldCount);
    }
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        const CelFieldDesc *const f = &schema->fields[i];
        if (f->name == NULL || f->name[0] == '\0' || f->size == 0u || f->count == 0u) {
            return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                   "Schema '%s' field #%u has empty name or zero size/count",
                                   schema->typeName, i);
        }
        const uint64_t span = (uint64_t)f->size * (uint64_t)f->count;
        const uint64_t end  = (uint64_t)f->offset + span;
        if (end > (uint64_t)schema->size) {
            return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                   "Schema '%s' field '%s' overflows struct size %zu",
                                   schema->typeName, f->name, schema->size);
        }
        if (((f->flags & (uint32_t)CEL_FIELD_FLAG_MIN) != 0u) &&
            ((f->flags & (uint32_t)CEL_FIELD_FLAG_MAX) != 0u) && (f->minimum > f->maximum)) {
            return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                   "Schema '%s' field '%s' has minimum > maximum",
                                   schema->typeName, f->name);
        }
        for (uint32_t j = i + 1u; j < schema->fieldCount; ++j) {
            const CelFieldDesc *const g = &schema->fields[j];
            const uint64_t gEnd = (uint64_t)g->offset + ((uint64_t)g->size * (uint64_t)g->count);
            if ((uint64_t)f->offset < gEnd && (uint64_t)g->offset < end) {
                return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                       "Schema '%s' fields '%s' and '%s' overlap",
                                       schema->typeName, f->name, g->name ? g->name : "?");
            }
        }
    }
    return CEL_OK;
}

static bool _CelCheckBounds(const CelFieldDesc *f, double val) {
    if ((f->flags & (uint32_t)CEL_FIELD_FLAG_MIN) != 0u && val < f->minimum) {
        return false;
    }
    if ((f->flags & (uint32_t)CEL_FIELD_FLAG_MAX) != 0u && val > f->maximum) {
        return false;
    }
    return true;
}

static CelResult _CelValidateScalarField(const CelFieldDesc *f, const uint8_t *ptr) {
    if (f->kind == CEL_FIELD_BOOL) {
        return (ptr[0] <= 1u) ? CEL_OK : CelError.report(
            CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
            "Invalid raw boolean byte 0x%02x in field '%s'", (unsigned)ptr[0], f->name);
    }
    double val = 0.0;
    if (f->kind == CEL_FIELD_F32 && f->size == sizeof(float)) {
        float v = 0.0f;
        memcpy(&v, ptr, sizeof(v));
        if (((f->flags & (uint32_t)CEL_FIELD_FLAG_FINITE) != 0u) && !_CelFloat32IsFinite(v)) {
            return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                   "Non-finite float (NaN/Inf) in field '%s'", f->name);
        }
        val = (double)v;
    } else if (f->kind == CEL_FIELD_F64 && f->size == sizeof(double)) {
        memcpy(&val, ptr, sizeof(val));
        if (((f->flags & (uint32_t)CEL_FIELD_FLAG_FINITE) != 0u) && !_CelFloat64IsFinite(val)) {
            return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                   "Non-finite double (NaN/Inf) in field '%s'", f->name);
        }
    } else if (f->kind == CEL_FIELD_I32 && f->size == sizeof(int32_t)) {
        int32_t v = 0;
        memcpy(&v, ptr, sizeof(v));
        val = (double)v;
    } else if (f->kind == CEL_FIELD_U32 && f->size == sizeof(uint32_t)) {
        uint32_t v = 0u;
        memcpy(&v, ptr, sizeof(v));
        val = (double)v;
    } else {
        return CEL_OK;
    }
    if (!_CelCheckBounds(f, val)) {
        return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                               "Field '%s' out of [min, max] bounds", f->name);
    }
    return CEL_OK;
}

CelResult _CelSchemaValidateValue(const CelStructSchema *schema, const void *data, size_t size) {
    if (schema == NULL || data == NULL) {
        return CelError.report(CEL_ERR_INVALID_ARG, "cels.schema", cel_source_here(),
                               "validateValue requires non-NULL schema and data");
    }
    if (size != schema->size) {
        return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                               "Payload size %zu mismatches schema size %zu", size, schema->size);
    }
    const uint8_t *const bytes = (const uint8_t *)data;
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        const CelFieldDesc *const f    = &schema->fields[i];
        const CelResult           fRes = _CelValidateScalarField(f, bytes + f->offset);
        if (fRes != CEL_OK) {
            return fRes;
        }
    }
    return CEL_OK;
}

CelResult _CelSchemaDiffFields(const CelStructSchema *schema, const void *baseData,
                               const void *modifiedData, CelSchemaFieldPatch **outPatches,
                               size_t *outCount) {
    if (schema == NULL || baseData == NULL || modifiedData == NULL ||
        outPatches == NULL || outCount == NULL) {
        return CelError.report(CEL_ERR_INVALID_ARG, "cels.schema", cel_source_here(),
                               "diffFields requires non-NULL arguments");
    }
    *outPatches = NULL;
    *outCount   = 0u;
    if (schema->fieldCount == 0u) {
        return CEL_OK;
    }
    if (CelMemory.activeArena() == NULL) {
        return CelError.report(CEL_ERR_STATE, "cels.schema", cel_source_here(),
                               "CelSchema.diffFields requires an active CelArena scope");
    }
    const uint8_t *const baseBytes = (const uint8_t *)baseData;
    const uint8_t *const modBytes  = (const uint8_t *)modifiedData;
    size_t diffCount = 0u;
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        const CelFieldDesc *const f    = &schema->fields[i];
        const size_t              span = (size_t)f->size * (size_t)f->count;
        if (memcmp(baseBytes + f->offset, modBytes + f->offset, span) != 0) {
            ++diffCount;
        }
    }
    if (diffCount == 0u) {
        return CEL_OK;
    }
    CelSchemaFieldPatch *const patches = CelAllocArray(CelSchemaFieldPatch, diffCount);
    if (patches == NULL) {
        return CEL_ERR_OUT_OF_MEMORY;
    }
    size_t cursor = 0u;
    for (uint32_t i = 0u; i < schema->fieldCount; ++i) {
        const CelFieldDesc *const f    = &schema->fields[i];
        const size_t              span = (size_t)f->size * (size_t)f->count;
        if (memcmp(baseBytes + f->offset, modBytes + f->offset, span) != 0) {
            uint8_t *const copy = CelAllocArray(uint8_t, span);
            if (copy == NULL) {
                return CEL_ERR_OUT_OF_MEMORY;
            }
            memcpy(copy, modBytes + f->offset, span);
            patches[cursor].fieldId = _CelSchemaFieldId(schema, f);
            patches[cursor].data    = copy;
            patches[cursor].size    = span;
            ++cursor;
        }
    }
    *outPatches = patches;
    *outCount   = diffCount;
    return CEL_OK;
}

CelResult _CelSchemaApplyPatch(const CelStructSchema *schema, void *targetData, size_t size,
                               const CelSchemaFieldPatch *patches, size_t patchCount) {
    if (schema == NULL || targetData == NULL || (patchCount > 0u && patches == NULL)) {
        return CelError.report(CEL_ERR_INVALID_ARG, "cels.schema", cel_source_here(),
                               "applyPatch received NULL schema, targetData, or patches");
    }
    if (size != schema->size) {
        return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                               "Target buffer size %zu mismatches schema size %zu", size, schema->size);
    }
    if (patchCount == 0u) {
        return CEL_OK;
    }
    CelArena {
        uint8_t *const staged = CelAllocArray(uint8_t, size);
        if (staged == NULL) {
            return CEL_ERR_OUT_OF_MEMORY;
        }
        memcpy(staged, targetData, size);
        for (size_t i = 0u; i < patchCount; ++i) {
            const CelFieldDesc *const f = _CelSchemaFindFieldById(schema, patches[i].fieldId);
            if (f == NULL || patches[i].data == NULL) {
                return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                       "Patch #%zu references unknown fieldId or NULL data", i);
            }
            if ((f->flags & (uint32_t)CEL_FIELD_FLAG_READONLY) != 0u) {
                return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                       "Patch #%zu attempts to mutate READONLY field '%s'", i, f->name);
            }
            const size_t span = (size_t)f->size * (size_t)f->count;
            if (patches[i].size != span) {
                return CelError.report(CEL_ERR_SCHEMA, "cels.schema", cel_source_here(),
                                       "Patch #%zu size (%zu) mismatches field '%s' (%zu)",
                                       i, patches[i].size, f->name, span);
            }
            memcpy(staged + f->offset, patches[i].data, span);
        }
        const CelResult vRes = _CelSchemaValidateValue(schema, staged, size);
        if (vRes != CEL_OK) {
            return vRes;
        }
        memcpy(targetData, staged, size);
    }
    return CEL_OK;
}

uint32_t _CelSchemaMigrateFields(const CelStructSchema *oldSchema, const void *oldData,
                                 const CelStructSchema *newSchema, void *newDataWithDefaults) {
    if (oldSchema == NULL || oldData == NULL || newSchema == NULL || newDataWithDefaults == NULL) {
        return 0u;
    }
    uint32_t migrated = 0u;
    for (uint32_t ni = 0u; ni < newSchema->fieldCount; ++ni) {
        const CelFieldDesc *const nf = &newSchema->fields[ni];
        if (nf->name == NULL || _CelFieldIsPointerBearing(nf)) {
            continue;
        }
        const CelFieldDesc *const of = _CelSchemaFindField(oldSchema, CelStrCstr(nf->name));
        if (of == NULL || _CelFieldIsPointerBearing(of) ||
            of->kind != nf->kind || of->size != nf->size || of->count != nf->count) {
            continue;
        }
        if (nf->kind == CEL_FIELD_OPAQUE &&
            (of->typeName == NULL || nf->typeName == NULL || strcmp(of->typeName, nf->typeName) != 0)) {
            continue;
        }
        const size_t span = (size_t)nf->size * (size_t)nf->count;
        if (((size_t)of->offset + span) > oldSchema->size ||
            ((size_t)nf->offset + span) > newSchema->size) {
            continue;
        }
        memcpy((uint8_t *)newDataWithDefaults + nf->offset, (const uint8_t *)oldData + of->offset, span);
        ++migrated;
    }
    return migrated;
}

static const CelStructSchema *s_structCatalog[CEL_SCHEMA_CATALOG_CAPACITY];
static uint32_t               s_structCount = 0u;
static const CelEnumSchema   *s_enumCatalog[CEL_SCHEMA_CATALOG_CAPACITY];
static uint32_t               s_enumCount   = 0u;

CelResult _CelSchemaRegisterStruct(const CelStructSchema *schema) {
    const CelResult vRes = _CelSchemaValidate(schema);
    if (vRes != CEL_OK) { return vRes; }
    const CelStr targetName = CelStrCstr(schema->typeName);
    for (uint32_t i = 0u; i < s_structCount; ++i) {
        if (s_structCatalog[i] == schema) { return CEL_OK; }
        if (CelString.equals(CelStrCstr(s_structCatalog[i]->typeName), targetName)) {
            return CelError.report(CEL_ERR_ALREADY_EXISTS, "cels.schema", cel_source_here(),
                                   "Conflicting struct schema registered for '%s'", schema->typeName);
        }
    }
    if (s_structCount >= CEL_SCHEMA_CATALOG_CAPACITY) {
        return CelError.report(CEL_ERR_CAPACITY, "cels.schema", cel_source_here(), "Struct catalog full");
    }
    s_structCatalog[s_structCount++] = schema;
    return CEL_OK;
}

const CelStructSchema *_CelSchemaLookupStruct(CelStr typeName) {
    if (typeName.data == NULL || typeName.length == 0u) { return NULL; }
    for (uint32_t i = 0u; i < s_structCount; ++i) {
        if (CelString.equals(CelStrCstr(s_structCatalog[i]->typeName), typeName)) {
            return s_structCatalog[i];
        }
    }
    return NULL;
}

CelResult _CelSchemaRegisterEnum(const CelEnumSchema *enumSchema) {
    if (enumSchema == NULL || enumSchema->typeName == NULL || enumSchema->typeName[0] == '\0' ||
        (enumSchema->constantCount > 0u && enumSchema->constants == NULL)) {
        return CelError.report(CEL_ERR_INVALID_ARG, "cels.schema", cel_source_here(), "Invalid enum schema");
    }
    const CelStr targetName = CelStrCstr(enumSchema->typeName);
    for (uint32_t i = 0u; i < s_enumCount; ++i) {
        if (s_enumCatalog[i] == enumSchema) { return CEL_OK; }
        if (CelString.equals(CelStrCstr(s_enumCatalog[i]->typeName), targetName)) {
            return CelError.report(CEL_ERR_ALREADY_EXISTS, "cels.schema", cel_source_here(),
                                   "Conflicting enum schema registered for '%s'", enumSchema->typeName);
        }
    }
    if (s_enumCount >= CEL_SCHEMA_CATALOG_CAPACITY) {
        return CelError.report(CEL_ERR_CAPACITY, "cels.schema", cel_source_here(), "Enum catalog full");
    }
    s_enumCatalog[s_enumCount++] = enumSchema;
    return CEL_OK;
}

const CelEnumSchema *_CelSchemaLookupEnum(CelStr enumTypeName) {
    if (enumTypeName.data == NULL || enumTypeName.length == 0u) { return NULL; }
    for (uint32_t i = 0u; i < s_enumCount; ++i) {
        if (CelString.equals(CelStrCstr(s_enumCatalog[i]->typeName), enumTypeName)) {
            return s_enumCatalog[i];
        }
    }
    return NULL;
}
