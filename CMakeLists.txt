#
#   module  : CMakeLists.txt
#   version : 1.37
#   date    : 02/18/25
#
cmake_minimum_required(VERSION 3.28)
foreach(part MAJOR MINOR PATCH)
  file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/include/joy/joy.h line REGEX "^#define JOY_VERSION_${part} ")
  string(REGEX REPLACE ".* ([0-9]+)$" "\\1" JOY_VERSION_${part} "${line}")
endforeach()
project(Joy VERSION ${JOY_VERSION_MAJOR}.${JOY_VERSION_MINOR}.${JOY_VERSION_PATCH} LANGUAGES C)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(FATAL_ERROR "In-source builds are not supported. Use cmake -S . -B build")
endif()

if("${CMAKE_BUILD_TYPE}" STREQUAL "")
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING "" FORCE)
endif()

if("${CMAKE_BUILD_TYPE}" STREQUAL "Debug")
  option(RUN_TESTS "Run standard tests" ON)
else()
  option(RUN_TESTS "Run standard tests" OFF)
endif()

set(JOY_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${JOY_GENERATED_DIR}")

file(GLOB JOY_PRIMITIVE_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/src/builtin/*.c"
  "${CMAKE_SOURCE_DIR}/src/builtin/*.h")

add_custom_command(
  OUTPUT "${JOY_GENERATED_DIR}/builtin.c" "${JOY_GENERATED_DIR}/builtin.h"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${JOY_GENERATED_DIR}"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/gen_builtins.py"
          "${CMAKE_SOURCE_DIR}" "${JOY_GENERATED_DIR}"
  DEPENDS ${JOY_PRIMITIVE_SOURCES} "${CMAKE_SOURCE_DIR}/tools/gen_builtins.py"
  VERBATIM
)

add_custom_command(
  OUTPUT "${JOY_GENERATED_DIR}/table.c"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${JOY_GENERATED_DIR}"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/gen_table.py"
          "${CMAKE_SOURCE_DIR}" "${JOY_GENERATED_DIR}/table.c"
  DEPENDS ${JOY_PRIMITIVE_SOURCES} "${CMAKE_SOURCE_DIR}/tools/gen_table.py"
  VERBATIM
)

add_custom_command(
  OUTPUT "${JOY_GENERATED_DIR}/lsp_builtins.h"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${JOY_GENERATED_DIR}"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/gen_lsp_builtins.py"
          "${CMAKE_SOURCE_DIR}" "${JOY_GENERATED_DIR}/lsp_builtins.h"
  DEPENDS ${JOY_PRIMITIVE_SOURCES} "${CMAKE_SOURCE_DIR}/tools/gen_lsp_builtins.py"
  VERBATIM
)

add_custom_target(joy_generated
  DEPENDS
    "${JOY_GENERATED_DIR}/builtin.c"
    "${JOY_GENERATED_DIR}/builtin.h"
    "${JOY_GENERATED_DIR}/table.c")

add_custom_target(lsp_generated
  DEPENDS
    "${JOY_GENERATED_DIR}/lsp_builtins.h")

set(JOY_CORE_SOURCES
  src/error.c
  src/factor.c
  src/gc.c
  src/interp.c
  src/iolib.c
  src/joy.c
  src/module.c
  src/optable.c
  src/print.c
  src/repl.c
  src/scan.c
  src/setraw.c
  src/symbol.c
  src/undefs.c
  src/utils.c
  src/write.c
)

add_library(joycore_static STATIC ${JOY_CORE_SOURCES})
add_library(joycore_shared SHARED ${JOY_CORE_SOURCES})

add_dependencies(joycore_static joy_generated)
add_dependencies(joycore_shared joy_generated)

set(JOY_PUBLIC_INCLUDES "${CMAKE_SOURCE_DIR}/include")

foreach(target joycore_static joycore_shared)
  target_include_directories(${target}
    PUBLIC "${JOY_PUBLIC_INCLUDES}"
    PRIVATE "${JOY_GENERATED_DIR}" "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/src/builtin")
  target_compile_features(${target} PUBLIC c_std_11)
endforeach()

if(MSVC)
  set(JOY_RELEASE_COMPILER_FLAGS "/DNOBDW /W4 /WX")
  set(JOY_DEBUG_COMPILER_FLAGS "${JOY_RELEASE_COMPILER_FLAGS}")
  foreach(target joycore_static joycore_shared)
    target_compile_definitions(${target}
      PUBLIC NOBDW _CRT_SECURE_NO_DEPRECATE)
    target_compile_definitions(${target}
      PUBLIC
        VERS="NOBDW $<CONFIG> ${PROJECT_VERSION}"
        LINK="${CMAKE_EXE_LINKER_FLAGS}"
        COMP="$<IF:$<CONFIG:Debug>,${JOY_DEBUG_COMPILER_FLAGS},${JOY_RELEASE_COMPILER_FLAGS}>")
  endforeach()
else()
  set(JOY_RELEASE_COMPILER_FLAGS "-DNOBDW -O3 -Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter -Wno-unused-result")
  set(JOY_DEBUG_COMPILER_FLAGS "${JOY_RELEASE_COMPILER_FLAGS} --coverage -fprofile-arcs -ftest-coverage")
  foreach(target joycore_static joycore_shared)
    target_compile_options(${target}
      PRIVATE -Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter -Wno-unused-result
      PRIVATE -fopenmp-simd)  # Enable #pragma omp simd for vectorization
    target_compile_definitions(${target}
      PUBLIC NOBDW
      PUBLIC
        VERS="NOBDW $<CONFIG> ${PROJECT_VERSION}"
        LINK="${CMAKE_EXE_LINKER_FLAGS}"
        COMP="$<IF:$<CONFIG:Debug>,${JOY_DEBUG_COMPILER_FLAGS},${JOY_RELEASE_COMPILER_FLAGS}>")
  endforeach()
  foreach(target joycore_static joycore_shared)
    target_link_libraries(${target} PUBLIC m)
  endforeach()
endif()

# Tree-sitter library (core parser runtime)
add_library(tree-sitter STATIC
  ext/tree-sitter/src/lib.c
)
target_include_directories(tree-sitter PUBLIC
  ext/tree-sitter/include
  ext/tree-sitter/src
)
if(NOT MSVC)
  target_compile_options(tree-sitter PRIVATE -Wno-unused-parameter -Wno-unused-but-set-variable)
endif()

# Tree-sitter-joy grammar
add_library(tree-sitter-joy STATIC
  ext/tree-sitter-joy/parser.c
  ext/tree-sitter-joy/scanner.c
)
target_include_directories(tree-sitter-joy PUBLIC
  ext/tree-sitter/include
  ext/tree-sitter-joy
)
target_link_libraries(tree-sitter-joy PUBLIC tree-sitter)
if(NOT MSVC)
  target_compile_options(tree-sitter-joy PRIVATE -Wno-unused-parameter)
endif()

# Linenoise library for REPL line editing with syntax highlighting
add_library(linenoise STATIC
  ext/linenoise/linenoise.c
  ext/linenoise/internal/utf8.c
  ext/linenoise/internal/history.c
  ext/linenoise/internal/completion.c
  ext/linenoise/internal/keyparser.c
  ext/linenoise/internal/render.c
  ext/linenoise/internal/terminal_posix.c
  ext/linenoise/syntax/theme.c
  ext/linenoise/syntax/joy.c
)
target_include_directories(linenoise PUBLIC
  ext/linenoise
  ext/tree-sitter/include
)
target_link_libraries(linenoise PUBLIC tree-sitter-joy)
if(NOT MSVC)
  target_compile_options(linenoise PRIVATE -Wno-unused-result -Wno-unused-parameter)
endif()

add_executable(joy src/cli/main.c)
target_link_libraries(joy PRIVATE joycore_static linenoise)
target_include_directories(joy PRIVATE "${JOY_PUBLIC_INCLUDES}" "${JOY_GENERATED_DIR}" "${CMAKE_SOURCE_DIR}" ext)
target_compile_definitions(joy PRIVATE USE_LINENOISE)
add_dependencies(joy joy_generated)

# LSP server (standalone, no joycore dependency)
add_executable(joy-lsp
  src/lsp/main.c
  src/lsp/transport.c
  src/lsp/json.c
  src/lsp/server.c
  src/lsp/document.c
  src/lsp/completion.c
  src/lsp/hover.c
  src/lsp/definition.c
  src/lsp/diagnostics.c
  src/lsp/symbols.c
)
target_link_libraries(joy-lsp PRIVATE tree-sitter-joy)
target_include_directories(joy-lsp PRIVATE
  "${CMAKE_SOURCE_DIR}/src/lsp"
  "${CMAKE_SOURCE_DIR}/include"
  "${JOY_GENERATED_DIR}"
)
target_compile_features(joy-lsp PRIVATE c_std_11)
if(NOT MSVC)
  target_compile_options(joy-lsp PRIVATE -Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter)
endif()
add_dependencies(joy-lsp lsp_generated)

# Optional: Build embedding examples
option(BUILD_EXAMPLES "Build embedding examples" OFF)
if(BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

# Optional: Enable parallel combinators (pmap, pfork)
# Requires OpenMP support
# - macOS: brew install libomp
# - Linux: Usually built into GCC/Clang
option(JOY_PARALLEL "Enable parallel combinators using OpenMP" OFF)
# Optional: Enable BLAS for optimized linear algebra
# Uses system BLAS: Apple Accelerate (macOS), OpenBLAS, Intel MKL, or reference BLAS
option(JOY_BLAS "Enable BLAS for optimized matrix/vector operations" OFF)
if(JOY_BLAS)
  if(APPLE)
    # macOS: Use Accelerate framework (includes vecLib/BLAS)
    find_library(ACCELERATE_FRAMEWORK Accelerate)
    if(ACCELERATE_FRAMEWORK)
      foreach(target joycore_static joycore_shared)
        target_compile_definitions(${target} PUBLIC JOY_BLAS ACCELERATE_NEW_LAPACK)
        target_link_libraries(${target} PUBLIC ${ACCELERATE_FRAMEWORK})
      endforeach()
      message(STATUS "BLAS enabled via Apple Accelerate framework")
    else()
      message(WARNING "Accelerate framework not found - BLAS disabled")
    endif()
  else()
    # Linux/other: Use FindBLAS to detect available BLAS
    # Tries: Intel MKL, OpenBLAS, ATLAS, reference BLAS
    set(BLA_VENDOR OpenBLAS)  # Prefer OpenBLAS
    find_package(BLAS)
    if(NOT BLAS_FOUND)
      unset(BLA_VENDOR)
      find_package(BLAS)  # Try any BLAS
    endif()
    if(BLAS_FOUND)
      foreach(target joycore_static joycore_shared)
        target_compile_definitions(${target} PUBLIC JOY_BLAS)
        target_link_libraries(${target} PUBLIC ${BLAS_LIBRARIES})
      endforeach()
      message(STATUS "BLAS enabled: ${BLAS_LIBRARIES}")
    else()
      message(WARNING "BLAS not found - install OpenBLAS: apt install libopenblas-dev")
    endif()
  endif()
endif()

# Optional: Enable native contiguous vector/matrix types
# Provides v[...] and m[[...]] literals with direct BLAS support
option(JOY_NATIVE_TYPES "Enable native vector/matrix types" ON)
if(JOY_NATIVE_TYPES)
  foreach(target joycore_static joycore_shared)
    target_compile_definitions(${target} PUBLIC JOY_NATIVE_TYPES)
  endforeach()
  message(STATUS "Native vector/matrix types enabled")
endif()

# Optional: Enable persistent sessions using SQLite
option(JOY_SESSION "Enable persistent sessions using SQLite" OFF)
if(JOY_SESSION)
  find_package(SQLite3)
  if(SQLite3_FOUND)
    foreach(target joycore_static joycore_shared)
      target_compile_definitions(${target} PUBLIC JOY_SESSION)
      target_link_libraries(${target} PUBLIC SQLite::SQLite3)
    endforeach()
    message(STATUS "SQLite sessions enabled: ${SQLite3_VERSION}")
  else()
    message(WARNING "SQLite3 not found - sessions disabled. Install: apt install libsqlite3-dev")
  endif()
endif()

# Debug aid: collect at every allocation outside ensure_capacity reservations
option(JOY_GC_STRESS "Collect garbage at every allocation (slow; for testing)" OFF)
if(JOY_GC_STRESS)
  foreach(target joycore_static joycore_shared)
    target_compile_definitions(${target} PUBLIC JOY_GC_STRESS)
  endforeach()
endif()

# Optional: Enable calls to C functions in shared libraries (ffi, ffi-call)
# Requires libffi: brew install libffi, or apt install libffi-dev
option(JOY_FFI "Enable the foreign function interface using libffi" OFF)
set(JOY_FFI_ENABLED OFF)
if(JOY_FFI)
  set(LIBFFI_HINTS "")
  if(APPLE)
    execute_process(COMMAND brew --prefix libffi
                    OUTPUT_VARIABLE LIBFFI_HINTS
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  endif()
  find_path(LIBFFI_INCLUDE_DIR ffi.h HINTS "${LIBFFI_HINTS}/include")
  find_library(LIBFFI_LIBRARY ffi HINTS "${LIBFFI_HINTS}/lib")
  if(MSVC OR NOT LIBFFI_INCLUDE_DIR OR NOT LIBFFI_LIBRARY)
    message(WARNING "libffi not usable - ffi builtins will raise an error")
  else()
    foreach(target joycore_static joycore_shared)
      target_compile_definitions(${target} PUBLIC JOY_FFI)
      target_include_directories(${target} PRIVATE ${LIBFFI_INCLUDE_DIR})
      target_link_libraries(${target} PUBLIC ${LIBFFI_LIBRARY} ${CMAKE_DL_LIBS})
    endforeach()
    set(JOY_FFI_ENABLED ON)
    message(STATUS "FFI enabled: ${LIBFFI_LIBRARY}")
  endif()
endif()

if(JOY_PARALLEL)
  foreach(target joycore_static joycore_shared)
    target_compile_definitions(${target} PUBLIC JOY_PARALLEL)
  endforeach()

  if(APPLE)
    # macOS requires libomp from Homebrew
    execute_process(
      COMMAND brew --prefix libomp
      OUTPUT_VARIABLE LIBOMP_PREFIX
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
    )
    if(LIBOMP_PREFIX)
      foreach(target joycore_static joycore_shared)
        target_include_directories(${target} PUBLIC "${LIBOMP_PREFIX}/include")
        target_link_directories(${target} PUBLIC "${LIBOMP_PREFIX}/lib")
        target_compile_options(${target} PUBLIC -Xpreprocessor -fopenmp)
        target_link_libraries(${target} PUBLIC omp)
      endforeach()
      message(STATUS "OpenMP enabled via libomp at ${LIBOMP_PREFIX}")
    else()
      message(WARNING "libomp not found - install with: brew install libomp")
    endif()
  else()
    # Linux/other: standard OpenMP support
    find_package(OpenMP)
    if(OpenMP_C_FOUND)
      foreach(target joycore_static joycore_shared)
        target_link_libraries(${target} PUBLIC OpenMP::OpenMP_C)
      endforeach()
      message(STATUS "OpenMP enabled")
    else()
      message(WARNING "OpenMP not found - parallel combinators will run sequentially")
    endif()
  endif()
endif()

# Tests come last: they read the feature options above
if(RUN_TESTS)
  enable_testing()
  add_subdirectory(lib)
  add_subdirectory(tests/test2)
  add_subdirectory(tests/test4)
endif()
