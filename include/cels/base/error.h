/** @file error.h
 * @brief Canonical CelResult status codes and quiet thread-local CelError diagnostics.
 */
#ifndef CELS_BASE_ERROR_H
#define CELS_BASE_ERROR_H

#include <stdarg.h>
#include "cels/base/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CEL_RESULT_DEFINED
#define CEL_RESULT_DEFINED
typedef enum CelResult {
    CEL_OK = 0,
    CEL_ERR_INVALID_ARG,
    CEL_ERR_OUT_OF_MEMORY,
    CEL_ERR_CAPACITY,
    CEL_ERR_NOT_FOUND,
    CEL_ERR_STATE,
    CEL_ERR_SCHEMA,
    CEL_ERR_IO,
    CEL_ERR_TIMEOUT,
    CEL_ERR_THREAD,
    CEL_ERR_OUT_OF_BOUNDS,
    CEL_ERR_ALREADY_EXISTS,
    CEL_ERR_CORRUPT_DATA,
    CEL_ERR_DID_NOT_CONVERGE,
    CEL_ERR_UNSUPPORTED,
    /* Domain aliases sharing canonical state/schema status codes */
    CEL_ERR_INVALID_STATE     = CEL_ERR_STATE,
    CEL_ERR_SCHEMA_MISMATCH   = CEL_ERR_SCHEMA,
    CEL_ERR_VERSION_MISMATCH  = CEL_ERR_SCHEMA,
    CEL_ERR_VALIDATION_FAILED = CEL_ERR_SCHEMA
} CelResult;
#endif /* CEL_RESULT_DEFINED */

typedef struct CelErrorRecord {
    CelResult    code;
    const char  *domain;
    CelSourceLoc loc;
    char         message[256];
} CelErrorRecord;

typedef struct CelErrorApi {
    CelResult             (*report)(CelResult code, const char *domain, CelSourceLoc loc, const char *fmt, ...) CEL_PRINTF_FMT(4, 5);
    CelResult             (*reportV)(CelResult code, const char *domain, CelSourceLoc loc, const char *fmt, va_list args) CEL_PRINTF_FMT(4, 0);
    const CelErrorRecord *(*last)(void);
    CelResult             (*code)(void);
    const char           *(*message)(void);
    const char           *(*name)(CelResult code);
    void                  (*clear)(void);
    void                  (*print)(void);
} CelErrorApi;

CelResult             _CelErrorReport(CelResult code, const char *domain, CelSourceLoc loc, const char *fmt, ...) CEL_PRINTF_FMT(4, 5);
CelResult             _CelErrorReportV(CelResult code, const char *domain, CelSourceLoc loc, const char *fmt, va_list args) CEL_PRINTF_FMT(4, 0);
const CelErrorRecord *_CelErrorLast(void);
CelResult             _CelErrorCode(void);
const char           *_CelErrorMessage(void);
const char           *_CelErrorName(CelResult code);
void                  _CelErrorClear(void);
void                  _CelErrorPrint(void);

#define CEL_ERROR_API_INIT { \
    _CelErrorReport, \
    _CelErrorReportV, \
    _CelErrorLast, \
    _CelErrorCode, \
    _CelErrorMessage, \
    _CelErrorName, \
    _CelErrorClear, \
    _CelErrorPrint \
}

extern const CelErrorApi CelError;

#ifdef __cplusplus
}
#endif

#endif /* CELS_BASE_ERROR_H */
