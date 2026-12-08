/** @file cels_api.c
 * @brief Canonical process-wide immutable CelsApiV1() service table instance.
 */
#define CELS_NO_KWARGS 1
#include "cels/cels.h"

static const CelsApi s_celsApiV1 = CEL_API_V1_INIT;

const CelsApi *CelsApiV1(void) {
    return &s_celsApiV1;
}
