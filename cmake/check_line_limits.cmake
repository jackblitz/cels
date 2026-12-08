# cmake/check_line_limits.cmake
# Enforces CELS 1.0 repository hygiene gates:
#   1. Every .h, .hpp, .c, or .cpp file under include/, src/, test/, or examples/
#      has strictly fewer than 500 lines (<= 499 lines).
#   2. Every public header under include/ contains ZERO forbidden OS/system headers:
#      <windows.h>, <pthread.h>, <dlfcn.h>, <unistd.h>, <malloc.h>, <ucontext.h>,
#      <flecs.h>, or <curses.h>.
#   3. Every public header under include/ contains ZERO forbidden legacy or
#      non-standard tokens: ##__VA_ARGS__, CEL_SLAB, CelScope, CelOutScope,
#      CelScopeSlab, CelsAppManifest, CelsAppModule, CelsSlotTable,
#      cel_remember_state, cel_set_context, cel_signal_to, cel_bind.

if(NOT DEFINED REPO_ROOT OR "${REPO_ROOT}" STREQUAL "")
    get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
else()
    get_filename_component(REPO_ROOT "${REPO_ROOT}" ABSOLUTE)
endif()

if(NOT EXISTS "${REPO_ROOT}")
    message(FATAL_ERROR "REPO_ROOT does not exist: ${REPO_ROOT}")
endif()

set(HYGIENE_ERRORS "")

# ---------------------------------------------------------------------------
# 1. Strict < 500-line (< 500, i.e. <= 499 lines) check across code trees
# ---------------------------------------------------------------------------
set(CODE_DIRS "include" "src" "test" "examples")
set(SOURCE_FILES "")

foreach(DIR IN LISTS CODE_DIRS)
    if(EXISTS "${REPO_ROOT}/${DIR}")
        file(GLOB_RECURSE DIR_FILES
            "${REPO_ROOT}/${DIR}/*.h"
            "${REPO_ROOT}/${DIR}/*.hpp"
            "${REPO_ROOT}/${DIR}/*.c"
            "${REPO_ROOT}/${DIR}/*.cpp"
        )
        list(APPEND SOURCE_FILES ${DIR_FILES})
    endif()
endforeach()

foreach(FILE_PATH IN LISTS SOURCE_FILES)
    file(RELATIVE_PATH REL_PATH "${REPO_ROOT}" "${FILE_PATH}")
    file(READ "${FILE_PATH}" CONTENT)
    string(REGEX MATCHALL "\n" NEWLINES "${CONTENT}")
    list(LENGTH NEWLINES LINE_COUNT)
    if(NOT "${CONTENT}" STREQUAL "" AND NOT "${CONTENT}" MATCHES "\n$")
        math(EXPR LINE_COUNT "${LINE_COUNT} + 1")
    endif()
    if(LINE_COUNT GREATER_EQUAL 500)
        list(APPEND HYGIENE_ERRORS
            "File exceeds 499-line limit (${LINE_COUNT} >= 500 lines): ${REL_PATH}")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# 2. Public header checks under include/ (zero OS headers & zero legacy tokens)
# ---------------------------------------------------------------------------
file(GLOB_RECURSE PUBLIC_HEADERS
    "${REPO_ROOT}/include/*.h"
    "${REPO_ROOT}/include/*.hpp"
)

set(FORBIDDEN_OS_HEADERS
    "windows.h"
    "pthread.h"
    "dlfcn.h"
    "unistd.h"
    "malloc.h"
    "ucontext.h"
    "flecs.h"
    "curses.h"
)

set(FORBIDDEN_HEADER_IDENTIFIERS
    "CEL_SLAB"
    "CelScope"
    "CelOutScope"
    "CelScopeSlab"
    "CelsAppManifest"
    "CelsAppModule"
    "CelsSlotTable"
    "cel_remember_state"
    "cel_set_context"
    "cel_signal_to"
    "cel_bind"
)

foreach(HDR_PATH IN LISTS PUBLIC_HEADERS)
    file(RELATIVE_PATH REL_HDR "${REPO_ROOT}" "${HDR_PATH}")
    file(READ "${HDR_PATH}" HDR_TEXT)

    foreach(OS_HDR IN LISTS FORBIDDEN_OS_HEADERS)
        string(REPLACE "." "\\." OS_HDR_ESC "${OS_HDR}")
        if("${HDR_TEXT}" MATCHES "<[ \t]*${OS_HDR_ESC}[ \t]*>")
            list(APPEND HYGIENE_ERRORS
                "Forbidden header <${OS_HDR}> found in public header: ${REL_HDR}")
        endif()
    endforeach()

    if("${HDR_TEXT}" MATCHES "##__VA_ARGS__")
        list(APPEND HYGIENE_ERRORS
            "Forbidden GNU extension '##__VA_ARGS__' found in public header: ${REL_HDR}")
    endif()

    foreach(TOK IN LISTS FORBIDDEN_HEADER_IDENTIFIERS)
        if("${HDR_TEXT}" MATCHES "(^|[^A-Za-z0-9_])${TOK}([^A-Za-z0-9_]|$)")
            list(APPEND HYGIENE_ERRORS
                "Forbidden legacy token '${TOK}' found in public header: ${REL_HDR}")
        endif()
    endforeach()
endforeach()

# ---------------------------------------------------------------------------
# Report results
# ---------------------------------------------------------------------------
if(HYGIENE_ERRORS)
    message(STATUS "=== CELS 1.0 HYGIENE CHECK FAILURES ===")
    foreach(ERR IN LISTS HYGIENE_ERRORS)
        message(STATUS "  [FAIL] ${ERR}")
    endforeach()
    list(LENGTH HYGIENE_ERRORS ERR_COUNT)
    message(FATAL_ERROR "CELS 1.0 hygiene check failed with ${ERR_COUNT} error(s).")
endif()

list(LENGTH SOURCE_FILES CHECKED_COUNT)
list(LENGTH PUBLIC_HEADERS HEADER_COUNT)
message(STATUS
    "CELS 1.0 hygiene check passed (${CHECKED_COUNT} source/header files < 500 lines, "
    "${HEADER_COUNT} public headers clean).")
