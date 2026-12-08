/** @file schema.h
 * @brief Runtime reflection descriptors (CelFieldKind, CelFieldDesc, CelStructSchema)
 *        and CelSchema inspection, validation, diff/patch, and field-migration API.
 */
#ifndef CELS_DATA_SCHEMA_H
#define CELS_DATA_SCHEMA_H

#include "cels/base/platform.h"
#include "cels/base/error.h"
#include "cels/text/slice.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum CelFieldKind {
    CEL_FIELD_BOOL = 1,
    CEL_FIELD_I8,
    CEL_FIELD_U8,
    CEL_FIELD_I16,
    CEL_FIELD_U16,
    CEL_FIELD_I32,
    CEL_FIELD_U32,
    CEL_FIELD_I64,
    CEL_FIELD_U64,
    CEL_FIELD_F32,
    CEL_FIELD_F64,
    CEL_FIELD_STR,
    CEL_FIELD_BYTES,
    CEL_FIELD_HANDLE,
    CEL_FIELD_PTR,
    CEL_FIELD_OPAQUE
} CelFieldKind;

typedef enum CelFieldFlags {
    CEL_FIELD_FLAG_NONE         = 0u,
    CEL_FIELD_FLAG_MIN          = 1u << 0,
    CEL_FIELD_FLAG_MAX          = 1u << 1,
    CEL_FIELD_FLAG_FINITE       = 1u << 2,
    CEL_FIELD_FLAG_BORROWED_PTR = 1u << 3,
    CEL_FIELD_FLAG_READONLY     = 1u << 4
} CelFieldFlags;

typedef struct CelFieldDesc {
    const char  *name;
    const char  *typeName;
    CelFieldKind kind;
    uint32_t     offset;
    uint32_t     size;
    uint32_t     count;
    uint32_t     flags;
    double       minimum;
    double       maximum;
} CelFieldDesc;

typedef struct CelEnumConstant {
    const char *name;
    int32_t     value;
} CelEnumConstant;

typedef struct CelEnumSchema {
    const char            *typeName;
    const CelEnumConstant *constants;
    uint32_t               constantCount;
} CelEnumSchema;

typedef struct CelStructSchema {
    const char         *typeName;
    uint64_t            typeId;
    uint64_t            layoutHash;
    size_t              size;
    size_t              align;
    uint32_t            fieldCount;
    bool                hasPointerFields;
    const CelFieldDesc *fields;
    const void         *defaultValue;
} CelStructSchema;

typedef struct CelSchemaFieldPatch {
    uint64_t    fieldId;
    const void *data;
    size_t      size;
} CelSchemaFieldPatch;

void                   _CelSchemaInitLazy(CelStructSchema *schema, CelFieldDesc *mutableFields);
uint64_t               _CelSchemaTypeId(const CelStructSchema *schema);
uint64_t               _CelSchemaFieldId(const CelStructSchema *schema, const CelFieldDesc *field);
uint64_t               _CelSchemaComputeLayoutHash(const CelStructSchema *schema);
bool                   _CelSchemaHasPointerFields(const CelStructSchema *schema);
const CelFieldDesc    *_CelSchemaFindField(const CelStructSchema *schema, CelStr name);
const CelFieldDesc    *_CelSchemaFindFieldById(const CelStructSchema *schema, uint64_t fieldId);
CelResult              _CelSchemaValidate(const CelStructSchema *schema);
CelResult              _CelSchemaValidateValue(const CelStructSchema *schema, const void *data, size_t size);
CelResult              _CelSchemaDiffFields(const CelStructSchema *schema, const void *baseData,
                                            const void *modifiedData, CelSchemaFieldPatch **outPatches,
                                            size_t *outCount);
CelResult              _CelSchemaApplyPatch(const CelStructSchema *schema, void *targetData, size_t size,
                                            const CelSchemaFieldPatch *patches, size_t patchCount);
uint32_t               _CelSchemaMigrateFields(const CelStructSchema *oldSchema, const void *oldData,
                                               const CelStructSchema *newSchema, void *newDataWithDefaults);
CelResult              _CelSchemaRegisterStruct(const CelStructSchema *schema);
const CelStructSchema *_CelSchemaLookupStruct(CelStr typeName);
CelResult              _CelSchemaRegisterEnum(const CelEnumSchema *enumSchema);
const CelEnumSchema   *_CelSchemaLookupEnum(CelStr enumTypeName);

typedef struct CelSchemaApi {
    uint64_t               (*typeId)(const CelStructSchema *schema);
    uint64_t               (*fieldId)(const CelStructSchema *schema, const CelFieldDesc *field);
    uint64_t               (*computeLayoutHash)(const CelStructSchema *schema);
    bool                   (*hasPointerFields)(const CelStructSchema *schema);
    const CelFieldDesc    *(*findField)(const CelStructSchema *schema, CelStr name);
    const CelFieldDesc    *(*findFieldById)(const CelStructSchema *schema, uint64_t fieldId);
    CelResult              (*validate)(const CelStructSchema *schema);
    CelResult              (*validateValue)(const CelStructSchema *schema, const void *data, size_t size);
    CelResult              (*diffFields)(const CelStructSchema *schema, const void *baseData,
                                         const void *modifiedData, CelSchemaFieldPatch **outPatches,
                                         size_t *outCount);
    CelResult              (*applyPatch)(const CelStructSchema *schema, void *targetData, size_t size,
                                         const CelSchemaFieldPatch *patches, size_t patchCount);
    uint32_t               (*migrateFields)(const CelStructSchema *oldSchema, const void *oldData,
                                            const CelStructSchema *newSchema, void *newDataWithDefaults);
    CelResult              (*registerStruct)(const CelStructSchema *schema);
    const CelStructSchema *(*lookupStruct)(CelStr typeName);
    CelResult              (*registerEnum)(const CelEnumSchema *enumSchema);
    const CelEnumSchema   *(*lookupEnum)(CelStr enumTypeName);
} CelSchemaApi;

#define CEL_SCHEMA_API_INIT { \
    _CelSchemaTypeId, \
    _CelSchemaFieldId, \
    _CelSchemaComputeLayoutHash, \
    _CelSchemaHasPointerFields, \
    _CelSchemaFindField, \
    _CelSchemaFindFieldById, \
    _CelSchemaValidate, \
    _CelSchemaValidateValue, \
    _CelSchemaDiffFields, \
    _CelSchemaApplyPatch, \
    _CelSchemaMigrateFields, \
    _CelSchemaRegisterStruct, \
    _CelSchemaLookupStruct, \
    _CelSchemaRegisterEnum, \
    _CelSchemaLookupEnum \
}

static CEL_MAYBE_UNUSED const CelSchemaApi CelSchema = CEL_SCHEMA_API_INIT;

#define cel_schema(Type) CelGetSchema_##Type()

/* Manual schema helpers for pre-existing C99 structs and enums */
#define CEL_FIELD_DESC(StructType, fieldName, FieldType, fieldKind, fieldFlags, minVal, maxVal) \
    { #fieldName, #FieldType, (fieldKind), (uint32_t)offsetof(StructType, fieldName), \
      (uint32_t)sizeof(((StructType *)0)->fieldName), 1u, (fieldFlags), (minVal), (maxVal) }

#define CEL_STRUCT_SCHEMA(Type, ...) \
    static CEL_MAYBE_UNUSED const Type _CelDefaults_##Type = { 0 }; \
    static CEL_MAYBE_UNUSED CEL_NOINLINE Type _CelCleanCopy_##Type(const Type *src) { \
        Type _cel_out; \
        memset(&_cel_out, 0, sizeof(Type)); \
        memcpy(&_cel_out, src, sizeof(Type)); \
        return _cel_out; \
    } \
    typedef struct _CelAlignWrap_##Type { char _c; Type _v; } _CelAlignWrap_##Type; \
    static CelFieldDesc _CelFields_##Type[] = { __VA_ARGS__ }; \
    static CelStructSchema _CelSchema_##Type = { \
        #Type, 0u, 0u, sizeof(Type), offsetof(_CelAlignWrap_##Type, _v), \
        (uint32_t)(sizeof(_CelFields_##Type) / sizeof(_CelFields_##Type[0])), \
        false, _CelFields_##Type, &_CelDefaults_##Type \
    }; \
    CEL_INLINE CEL_MAYBE_UNUSED const CelStructSchema *CelGetSchema_##Type(void) { \
        if (_CelSchema_##Type.typeId == 0u) { \
            _CelSchemaInitLazy(&_CelSchema_##Type, _CelFields_##Type); \
        } \
        return &_CelSchema_##Type; \
    } \
    CEL_STATIC_ASSERT(sizeof(Type) > 0u, cel_struct_schema_complete_##Type)

#define CEL_ENUM_SCHEMA(EnumType, ...) \
    static const CelEnumConstant _CelEnumConsts_##EnumType[] = { __VA_ARGS__ }; \
    static CEL_MAYBE_UNUSED const CelEnumSchema _CelEnumSchema_##EnumType = { \
        #EnumType, _CelEnumConsts_##EnumType, \
        (uint32_t)(sizeof(_CelEnumConsts_##EnumType) / sizeof(_CelEnumConsts_##EnumType[0])) \
    }; \
    CEL_INLINE CEL_MAYBE_UNUSED const CelEnumSchema *CelGetEnumSchema_##EnumType(void) { \
        return &_CelEnumSchema_##EnumType; \
    } \
    CEL_STATIC_ASSERT(sizeof(EnumType) > 0u, cel_enum_schema_complete_##EnumType)

#ifdef __cplusplus
}
#endif

#endif /* CELS_DATA_SCHEMA_H */
