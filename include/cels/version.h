/** @file version.h
 * @brief Semantic version constants and inline query helpers for cels 1.0.0.
 */
#ifndef CELS_VERSION_H
#define CELS_VERSION_H

#include <stdint.h>
#include "cels/base/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CELS_VERSION_MAJOR 1
#define CELS_VERSION_MINOR 0
#define CELS_VERSION_PATCH 0

#define CELS_VERSION_STRING "1.0.0"

#define CELS_VERSION_HEX 0x01000000u
#define CELS_VERSION_CODE CELS_VERSION_HEX

CEL_INLINE const char *CelsGetVersionString(void) {
    return CELS_VERSION_STRING;
}

CEL_INLINE uint32_t CelsGetVersionCode(void) {
    return CELS_VERSION_HEX;
}

#ifdef __cplusplus
}
#endif

#endif /* CELS_VERSION_H */
