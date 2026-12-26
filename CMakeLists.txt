cmake_minimum_required(VERSION 3.27)
project(goose C CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# One C runtime for the compiler, TinyCC, SDL and the gfx library, and the
# one `cl game.c` links by default, so a program can link the same archives.
# The non-debug variant even in Debug builds: a /MTd archive does not link
# cleanly into a plain /MT program.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

add_executable(goose
    src/main.cpp
    src/process.cpp
    src/version.cpp
    src/process.h
    src/progress.cpp
    src/progress.h
    src/buildfile.h
    src/toolchain.h
    src/build.h
    src/packages.h
    src/json.h
    src/native.h
    src/lsp_rpc.h
    src/lsp_analysis.h
    src/lsp_workspace.h
    src/lsp_features.h
    src/lsp_editing.h
    src/lsp_hover_builtin.h
    src/lsp.h
    src/format.h
    src/builtin.h
    src/includes.h
    src/utils.h
    src/small_vector.h
    src/flat_map.h
    src/lexer.h
    src/ast.h
    src/dump.h
    src/clone.h
    src/parser.h
    src/resolve.h
    src/expansion_bind.h
    src/typecheck_expansion.h
    src/builtins.h
    src/typecheck.h
    src/type_queries.h
    src/typecheck_types.h
    src/typecheck_exprs.h
    src/typecheck_flow.h
    src/typecheck_linear.h
    src/typecheck_calls.h
    src/typecheck_builtins.h
    src/typecheck_nodes.h
    src/optimize.h
    src/optimize_basecase.h
    src/optimize_tre.h
    src/optimize_loops.h
    src/optimize_reassoc.h
    src/bce.h
    src/loopdep.h
    src/claims.h
    src/codegen.h
    src/codegen_types.h
    src/codegen_frames.h
    src/codegen_values.h
    src/codegen_construct.h
    src/codegen_stmts.h
    src/codegen_calls.h
    src/codegen_builtins.h
    src/codegen_render.h
    src/codegen_emit.h
    src/codegen_stacks.h
    src/codegen_merge.h
    src/codegen_nodes.h
    src/codegen_debugmap.h
    src/runtime_inline.h
    src/jit.h
    src/runtime/runtime.h
    src/runtime/runtime_impl.h
    src/runtime/runtime_threads.h
    src/runtime/runtime_ext.h
    src/runtime/runtime_os.h
    src/runtime/goose.h
    src/gfx.h
)

# Keep argv, CRT file access, filesystem paths and Win32's narrow APIs in
# the same encoding as Goose strings. Windows 10 1903+ applies this before
# the C runtime constructs argv; setlocale() in main would be too late.
# MSVC and Clang's lld-link embed src/goose.manifest through /MANIFEST:EMBED.
# Putting that manifest in goose.rc as well makes lld reject a duplicate
# resource. The resource script is for Windows linkers that do not embed one.
if(MSVC OR (WIN32 AND CMAKE_LINKER MATCHES "(^|[/\\\\])lld-link"))
    target_sources(goose PRIVATE src/goose.manifest)
elseif(WIN32)
    enable_language(RC)
    target_sources(goose PRIVATE src/goose.rc)
    set_property(SOURCE src/goose.rc APPEND PROPERTY OBJECT_DEPENDS
                 "${CMAKE_CURRENT_SOURCE_DIR}/src/goose.manifest")
endif()

# The compiler's version (src/version.cpp): GOOSE_VERSION where given, as a
# release gives its tag, else `git describe` of this tree at each build.
set(GOOSE_VERSION "" CACHE STRING "The compiler's version; empty for git describe")
set(goose_version_h "${CMAKE_CURRENT_BINARY_DIR}/version/goose_version.h")
add_custom_target(goose_version
    COMMAND "${CMAKE_COMMAND}" "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}" "-DOUT=${goose_version_h}"
            "-DVERSION=${GOOSE_VERSION}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.cmake"
    BYPRODUCTS "${goose_version_h}")
add_dependencies(goose goose_version)
target_include_directories(goose PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/version")

# The compile runs on a thread of its own, with a larger stack (main.cpp).
find_package(Threads REQUIRED)
target_link_libraries(goose PRIVATE Threads::Threads)
# The library the process runner (process.cpp) is built on.
target_include_directories(goose PRIVATE third_party/subprocess)

# A program run in-process runs on the main thread (main.cpp), whose stack the
# executable sets: 64 MB reserved, as for the compile thread, where Windows
# would give it 1 MB and macOS 8 MB. Only what a program's depth reaches is
# committed. On Windows this is also the reserve of every thread started
# without a size of its own (SDL's, a GPU driver's). Linux has no link
# option for the main thread's stack. The soft RLIMIT_STACK, commonly 8 MB,
# is raised to this same 64 MB at process start, in goose's main and in a
# built program's, before the runtime records the stack bounds. A limit
# already higher is left as it is, and the hard limit is not crossed.
set(goose_main_stack 67108864)
if(MSVC)
    target_link_options(goose PRIVATE "/STACK:${goose_main_stack}")
elseif(MINGW)
    # Statically link the runtime to avoid shipping libgcc, libstdc++, and libwinpthread DLLs.
    target_link_options(goose PRIVATE "LINKER:--stack,${goose_main_stack}" -static -static-libgcc -static-libstdc++)
elseif(APPLE)
    math(EXPR goose_main_stack_hex "${goose_main_stack}" OUTPUT_FORMAT HEXADECIMAL)
    target_link_options(goose PRIVATE "LINKER:-stack_size,${goose_main_stack_hex}")
endif()

# The shader compiler behind embed_shader: third-party C (third_party/
# cute_spirv), always built, so a gfx program typechecks and emits the same C
# with or without SDL.
add_library(goose_shaderc STATIC src/shaderc.c src/shaderc.h src/gfx_blob.h)
target_include_directories(goose_shaderc PRIVATE third_party/cute_spirv)
if(MSVC)
    # ckit.h uses typeof and C11 atomics, which MSVC has only in its latest C
    # mode. /W0 as for TinyCC: third-party warnings are not ours to act on.
    target_compile_options(goose_shaderc PRIVATE /W0 /std:clatest /experimental:c11atomics)
else()
    set_target_properties(goose_shaderc PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
    target_compile_options(goose_shaderc PRIVATE -w)
endif()
target_link_libraries(goose PRIVATE goose_shaderc)

# The in-process C backend: TinyCC, vendored under third_party/tinycc and
# built into every compiler (cmake/libtcc.cmake).
include(cmake/libtcc.cmake)
target_link_libraries(goose PRIVATE libtcc)
add_dependencies(goose tcc_runtime)

# `value` as a C string literal in `out`. Paths reach the compiler as such
# literals in generated headers rather than as -D definitions, which CMake
# drops when they hold a '#' (a checkout under ~/#projects, say).
function(goose_c_string out value)
    string(REPLACE "\\" "\\\\" value "${value}")
    string(REPLACE "\"" "\\\"" value "${value}")
    set(${out} "\"${value}\"" PARENT_SCOPE)
endfunction()

# A packager sets this to where it installs tcclib/, so the binary names no
# build directory. A tcclib/ beside the compiler still wins (src/jit.h).
set(GOOSE_TCC_LIB_PATH "${TCC_STAGE}" CACHE PATH "TinyCC's runtime directory")
# Likewise where it installs stdlib/. The compiler looks there after the
# directories around its executable (StdlibDirs in src/main.cpp); empty, it
# names no such directory.
set(GOOSE_STDLIB_PATH "${CMAKE_CURRENT_SOURCE_DIR}/stdlib" CACHE PATH "The standard library's directory")
goose_c_string(goose_tcc_lib_path "${GOOSE_TCC_LIB_PATH}")
goose_c_string(goose_stdlib_path "${GOOSE_STDLIB_PATH}")
# Installed paths are relative to the executable, so --prefix and a
# relocated install tree work without changing the build-tree defaults.
set(goose_install_tcc "${CMAKE_INSTALL_LIBDIR}/goose/tcclib")
set(goose_install_stdlib "${CMAKE_INSTALL_DATADIR}/goose/stdlib")
file(RELATIVE_PATH goose_tcc_rel "${CMAKE_INSTALL_FULL_BINDIR}"
     "${CMAKE_INSTALL_FULL_LIBDIR}/goose/tcclib")
file(RELATIVE_PATH goose_stdlib_rel "${CMAKE_INSTALL_FULL_BINDIR}"
     "${CMAKE_INSTALL_FULL_DATADIR}/goose/stdlib")
goose_c_string(goose_install_tcc_path "${goose_tcc_rel}")
goose_c_string(goose_install_stdlib_path "${goose_stdlib_rel}")
install(TARGETS goose RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY "${TCC_STAGE}/" DESTINATION "${goose_install_tcc}")
install(DIRECTORY stdlib/ DESTINATION "${goose_install_stdlib}")
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/generated/build_paths.h" CONTENT
     "// Generated by CMakeLists.txt: the paths this compiler was configured with.\n#pragma once\n\n#define GOOSE_TCC_LIB_PATH @goose_tcc_lib_path@\n#define GOOSE_STDLIB_PATH @goose_stdlib_path@\n#define GOOSE_INSTALL_TCC_LIB_PATH @goose_install_tcc_path@\n#define GOOSE_INSTALL_STDLIB_PATH @goose_install_stdlib_path@\n"
     @ONLY)
target_include_directories(goose PRIVATE "${CMAKE_BINARY_DIR}/generated")

# C headers included explicitly by a program see the same small host interface
# as generated C. These paths precede TinyCC's own compiler headers.
foreach(header stdint.h string.h stdlib.h math.h)
    configure_file(src/runtime/jit_c.h "${TCC_STAGE}/goose/include/${header}" COPYONLY)
endforeach()

# Register the functions declared by the separate-runtime interface. Reading
# the headers at configure time keeps this table in step with that interface.
set(jit_symbols "")
foreach(header runtime.h runtime_ext.h)
    set(path "${CMAKE_CURRENT_SOURCE_DIR}/src/runtime/${header}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(STRINGS "${path}" declarations REGEX "^GS_API ")
    foreach(declaration IN LISTS declarations)
        if(declaration MATCHES "(gs_[A-Za-z0-9_]+)\\(")
            string(APPEND jit_symbols "GS_JIT_SYMBOL(${CMAKE_MATCH_1})\n")
        endif()
    endforeach()
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/jit_symbols.inc" CONTENT "${jit_symbols}" @ONLY)
target_sources(goose PRIVATE src/jit_runtime.c src/jit_runtime.h)
# goose run -g walks an abort's stack from inside this file's runtime
# out to the program's frames by frame pointer (gs_jit_trace). MSVC's
# frames are unwound with their unwind data instead.
if(NOT MSVC)
    set_source_files_properties(src/jit_runtime.c PROPERTIES
        COMPILE_OPTIONS -fno-omit-frame-pointer)
endif()
target_include_directories(goose PRIVATE "${CMAKE_BINARY_DIR}")
set_property(TARGET goose PROPERTY C_STANDARD 11)

# The blessed packages GOOSE_BUILTIN_LIBS names (src/blessed.txt; `all`, or
# a list of their names), compiled into the compiler (cmake/package.cmake),
# so that their programs run with nothing else installed. Empty by default:
# the compiler builds alone, and a program importing one of them has it
# fetched and built into GOOSE_HOME on first use.
set(GOOSE_BUILTIN_LIBS "" CACHE STRING
    "Blessed packages to compile into the compiler: all, or a list of their names")
include(cmake/package.cmake)
goose_builtin_packages("${GOOSE_BUILTIN_LIBS}")
if(MSVC AND TARGET goose_gfx)
    # The system DLLs static SDL brings into goose with the gfx package:
    # delay-loaded, so that a compiler run which never opens a window does
    # not load them.
    foreach(dll IN ITEMS user32 gdi32 winmm imm32 ole32 oleaut32 version setupapi shell32)
        target_link_options(goose PRIVATE "/DELAYLOAD:${dll}.dll")
    endforeach()
    target_link_libraries(goose PRIVATE delayimp)
endif()

if(MSVC)
    # /bigobj: the compiler is one translation unit of header-inline
    # functions, past the object format's default COMDAT section limit.
    target_compile_options(goose PRIVATE /W4 /permissive- /utf-8 /EHsc /bigobj)
    target_compile_definitions(goose PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    # -Wmissing-field-initializers (in -Wextra) fires on every aggregate
    # initialised with a prefix of its fields, which is deliberate throughout:
    # the rest are value-initialised.
    target_compile_options(goose PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()

option(GOOSE_BUILD_LSP_TESTS "Build deterministic language server tests" OFF)
if(GOOSE_BUILD_LSP_TESTS)
    get_target_property(goose_lsp_sources goose SOURCES)
    list(REMOVE_ITEM goose_lsp_sources src/main.cpp)
    add_executable(goose_lsp_test test/lsp_server.cpp ${goose_lsp_sources})
    foreach(prop INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS LINK_OPTIONS LINK_LIBRARIES)
        set_property(TARGET goose_lsp_test PROPERTY ${prop} "$<TARGET_PROPERTY:goose,${prop}>")
    endforeach()
    add_dependencies(goose_lsp_test tcc_runtime)
    enable_testing()
    add_test(NAME lsp_call_hierarchy COMMAND goose_lsp_test
        "${CMAKE_CURRENT_SOURCE_DIR}/stdlib" "${CMAKE_CURRENT_BINARY_DIR}/lsp_calls.goose")
endif()
