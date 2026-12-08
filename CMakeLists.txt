cmake_minimum_required(VERSION 3.16)

project(cels VERSION 1.0.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(CELS_IS_TOP_LEVEL ON)
else()
    set(CELS_IS_TOP_LEVEL OFF)
endif()

# Build options
option(CELS_ENABLE_THREADS         "Enable multi-threaded CelEngine worker sessions & mutexes" ON)
option(CELS_ENABLE_TASKS           "Enable stackful CelTask cooperative coroutines" ON)
option(CELS_FREESTANDING           "Build pure freestanding ISO C99 kernel without OS virtual memory, threads, or tasks" OFF)
option(CELS_BUILD_TESTS            "Build CELS unit tests" ${CELS_IS_TOP_LEVEL})
option(CELS_BUILD_EXAMPLES         "Build CELS standalone TUI examples" ${CELS_IS_TOP_LEVEL})
option(CELS_BUILD_BENCHMARKS       "Build CELS benchmarks" ${CELS_IS_TOP_LEVEL})
option(CELS_BUILD_CPP_INTEROP_TEST "Build C++20 -fno-exceptions -fno-rtti header/bridge test" ON)

if(CELS_FREESTANDING)
    set(CELS_ENABLE_THREADS OFF CACHE BOOL "Disabled in freestanding mode" FORCE)
    set(CELS_ENABLE_TASKS   OFF CACHE BOOL "Disabled in freestanding mode" FORCE)
endif()

function(cels_apply_c99_warnings target_name)
    set_target_properties(${target_name} PROPERTIES
        C_STANDARD 99
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall -Wextra -Wpedantic -Wvla -Werror -Wno-unused-parameter
        )
    endif()
endfunction()

function(cels_keep_release_assertions target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${target_name} PRIVATE -UNDEBUG)
    endif()
endfunction()

# =============================================================================
# Core Static Library: cels (exported as Cel::Cels)
# =============================================================================
add_library(cels STATIC
    src/cels_api.c
    src/base/error.c
    src/memory/memory_virtual.c
    src/memory/memory_arena.c
    src/text/utf8_hash.c
    src/text/format.c
    src/data/schema.c
    src/container/slot_pool.c
    src/session/session_lifecycle.c
    src/session/session_reconcile.c
    src/session/session_tree.c
    src/session/session_slots.c
    src/session/session_context.c
    src/state/state_registry.c
    src/state/state_migration.c
    src/event/event_queue.c
    src/event/transaction_batch.c
    src/motion/transition.c
    src/task/task_runtime.c
    src/task/task_await.c
    src/engine/engine.c
    src/engine/engine_broadcast.c
    src/platform/thread_platform.c
    src/platform/fiber_platform.c
)
add_library(Cel::Cels ALIAS cels)

cels_apply_c99_warnings(cels)
set_target_properties(cels PROPERTIES
    EXPORT_NAME Cels
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(cels
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(cels PUBLIC
    CELS_ENABLE_THREADS=$<BOOL:${CELS_ENABLE_THREADS}>
    CELS_ENABLE_TASKS=$<BOOL:${CELS_ENABLE_TASKS}>
    $<$<BOOL:${CELS_FREESTANDING}>:CELS_FREESTANDING=1>
)

if(CELS_ENABLE_THREADS)
    set(THREADS_PREFER_PTHREAD_FLAG TRUE)
    find_package(Threads REQUIRED)
    target_link_libraries(cels PRIVATE Threads::Threads)
endif()

# =============================================================================
# Standalone Single-Binary TUI Examples (Windows PDCurses / POSIX ANSI VT100)
# =============================================================================
if(CELS_BUILD_EXAMPLES AND NOT CELS_FREESTANDING)
    if(WIN32)
        file(GLOB PDCURSES_SOURCES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdcurses/pdcurses/*.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdcurses/wincon/*.c"
        )
        add_library(cels_pdcurses STATIC ${PDCURSES_SOURCES})
        set_target_properties(cels_pdcurses PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
        if(MSVC)
            target_compile_options(cels_pdcurses PRIVATE /w)
        else()
            target_compile_options(cels_pdcurses PRIVATE -w)
        endif()
        target_include_directories(cels_pdcurses PUBLIC
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdcurses"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdcurses/wincon"
        )
        target_compile_definitions(cels_pdcurses PUBLIC PDC_WIDE)
    endif()

    add_library(cels_example_common STATIC
        examples/common/terminal.c
        examples/common/tui_runner.c
    )
    cels_apply_c99_warnings(cels_example_common)
    target_include_directories(cels_example_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/examples/common")
    target_link_libraries(cels_example_common PUBLIC Cel::Cels)
    if(WIN32)
        target_link_libraries(cels_example_common PRIVATE cels_pdcurses)
    endif()

    add_executable(cel_example_window
        examples/window/app/app.c
        examples/window/app/composition/window.c
        examples/window/app/composition/window_content.c
    )
    cels_apply_c99_warnings(cel_example_window)
    target_include_directories(cel_example_window PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/examples/window/app"
        "${CMAKE_CURRENT_SOURCE_DIR}/examples/window/app/composition"
    )
    target_link_libraries(cel_example_window PRIVATE cels_example_common Cel::Cels)

    add_executable(cel_example_task examples/task/app/app.c)
    cels_apply_c99_warnings(cel_example_task)
    target_include_directories(cel_example_task PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/examples/task/app")
    target_link_libraries(cel_example_task PRIVATE cels_example_common Cel::Cels)

    add_executable(cel_example_transition examples/transition/app/app.c)
    cels_apply_c99_warnings(cel_example_transition)
    target_include_directories(cel_example_transition PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/examples/transition/app")
    target_link_libraries(cel_example_transition PRIVATE cels_example_common Cel::Cels)

    add_executable(cel_example_event examples/event/app/app.c)
    cels_apply_c99_warnings(cel_example_event)
    target_include_directories(cel_example_event PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/examples/event/app")
    target_link_libraries(cel_example_event PRIVATE cels_example_common Cel::Cels)
endif()

# =============================================================================
# Benchmarks
# =============================================================================
if(CELS_BUILD_BENCHMARKS AND NOT CELS_FREESTANDING)
    add_executable(benchmark
        test/benchmark/benchmark_main.c
        test/benchmark/bench_workloads.c
    )
    cels_apply_c99_warnings(benchmark)
    target_include_directories(benchmark PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/test/benchmark")
    target_link_libraries(benchmark PRIVATE Cel::Cels)
endif()

# =============================================================================
# Unit, Compile-Rejection, C++20 Bridge & Example Smoke Tests
# =============================================================================
if(CELS_BUILD_TESTS)
    enable_testing()

    add_test(
        NAME release_hygiene
        COMMAND "${CMAKE_COMMAND}"
            "-DREPO_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_line_limits.cmake"
    )

    add_executable(test_cli
        test/cli/test_suite.c
        test/base/test_error_and_platform.c
        test/memory/test_arena_and_memory.c
        test/text/test_string_and_utf8.c
        test/data/test_schema_and_cel_data.c
        test/container/test_slot_pool.c
        test/slab/test_slab.c
        test/tree/test_tree.c
        test/lifecycle/test_lifecycle.c
        test/state_lifetime/test_state_lifetime.c
        test/state_lifetime/test_state_hoisting.c
        test/state_migration/test_state_migration.c
        test/event/test_event.c
        test/transaction/test_transaction.c
        test/transition/test_transition.c
        test/task/test_task.c
        test/benchmark/test_benchmark.c
        test/benchmark/bench_workloads.c
    )
    cels_apply_c99_warnings(test_cli)
    cels_keep_release_assertions(test_cli)
    target_include_directories(test_cli PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/test"
        "${CMAKE_CURRENT_SOURCE_DIR}/test/benchmark"
    )
    target_link_libraries(test_cli PRIVATE Cel::Cels)
    add_test(NAME test_cli COMMAND test_cli)

    add_executable(test_state_watch
        test/state_watch/test_state_watch.c
        test/state_lifetime/test_state_lifetime.c
        test/state_lifetime/test_state_hoisting.c
    )
    cels_apply_c99_warnings(test_state_watch)
    cels_keep_release_assertions(test_state_watch)
    target_include_directories(test_state_watch PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/test")
    target_link_libraries(test_state_watch PRIVATE Cel::Cels)
    add_test(NAME test_state_watch COMMAND test_state_watch)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        set(CELS_WATCH_COMPILE_ARGS)
        if(MSVC)
            list(APPEND CELS_WATCH_COMPILE_ARGS --msvc)
        endif()
        add_test(
            NAME test_state_watch_compile
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/state_watch/check_compile.py"
                --compiler "${CMAKE_C_COMPILER}"
                --include "${CMAKE_CURRENT_SOURCE_DIR}/include"
                ${CELS_WATCH_COMPILE_ARGS}
        )
    endif()

    if(CELS_BUILD_CPP_INTEROP_TEST)
        enable_language(CXX)
        add_executable(test_cels_cpp20 test/cpp_interop/test_cels_cpp20.cpp)
        set_target_properties(test_cels_cpp20 PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        if(MSVC)
            target_compile_options(test_cels_cpp20 PRIVATE /W4 /WX /GR- /EHs-c- /UNDEBUG)
        else()
            target_compile_options(test_cels_cpp20 PRIVATE
                -fno-exceptions -fno-rtti
                -Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter -UNDEBUG
            )
        endif()
        target_link_libraries(test_cels_cpp20 PRIVATE Cel::Cels)
        add_test(NAME test_cels_cpp20 COMMAND test_cels_cpp20)
    endif()

    if(CELS_BUILD_EXAMPLES AND NOT CELS_FREESTANDING)
        add_test(NAME example_window_smoke COMMAND cel_example_window --frames 5 --key b --key +)
        if(CELS_ENABLE_TASKS)
            add_test(NAME example_task_smoke COMMAND cel_example_task --frames 20)
        endif()
        add_test(NAME example_transition_smoke COMMAND cel_example_transition --frames 25 --key d)
        add_test(NAME example_event_smoke COMMAND cel_example_event --frames 15)
    endif()
endif()

# =============================================================================
# Package Installation & Cel::Cels Export
# =============================================================================
install(TARGETS cels
    EXPORT CelsTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
install(DIRECTORY include/cels DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(EXPORT CelsTargets
    FILE CelsTargets.cmake
    NAMESPACE Cel::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Cels"
)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CelsConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/CelsConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Cels"
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/CelsConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/CelsConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/CelsConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/Cels"
)
