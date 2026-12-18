# The gfx package's native part: SDL3, and the C layers that gfx.goose (over
# SDL_GPU), audio.goose (SDL's audio) and ui.goose (Nuklear, drawn through
# gfx) declare their extern fns against, under src/. One package, since the
# three share SDL and ui draws through gfx. Built by the Goose compiler
# through its wrapper project when a program needs the package
# (docs/design/packages.md §5.2), or into the compiler itself as a builtin
# package (§7.1). What a user of the package links is goose_gfx_package,
# which carries all three layers and SDL.

cmake_minimum_required(VERSION 3.20)
project(goose_gfx_package C)

# SDL3 and Nuklear: the submodules beside this file, or the Goose tree's own
# while the package lives in that tree. Without either the package builds
# nothing, and says so.
foreach(dep IN ITEMS SDL nuklear)
    set(GOOSE_GFX_${dep} "" CACHE PATH "The ${dep} source tree")
    if(NOT GOOSE_GFX_${dep})
        foreach(cand "${CMAKE_CURRENT_SOURCE_DIR}/third_party/${dep}"
                     "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/${dep}")
            if(EXISTS "${cand}/CMakeLists.txt" OR EXISTS "${cand}/nuklear.h")
                set(GOOSE_GFX_${dep} "${cand}")
                break()
            endif()
        endforeach()
    endif()
    if(NOT GOOSE_GFX_${dep})
        message(STATUS "gfx: ${dep} not found (the third_party/${dep} submodule); building nothing")
        return()
    endif()
endforeach()

# --- a video backend on Linux ------------------------------------------------
# SDL's configure does not fail without the X11 and Wayland development
# headers: it quietly builds an SDL that cannot open a window. Build nothing
# instead, saying what to install.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(X11 QUIET)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(GFX_WAYLAND QUIET wayland-client)
    endif()
    if(NOT X11_FOUND AND NOT GFX_WAYLAND_FOUND)
        message(STATUS "gfx: neither the X11 nor the Wayland development files were found, "
                       "so SDL could not open a window; building nothing. "
                       "Install the packages in SDL's docs/README-linux.md "
                       "(at least libx11-dev libxext-dev, or libwayland-dev libxkbcommon-dev "
                       "wayland-protocols) and reconfigure.")
        return()
    endif()
endif()

# --- SDL ---------------------------------------------------------------------
# Static only. SDL_DEPS_SHARED stays on: on Linux SDL then links only the C
# library and loads X11, Wayland, audio and udev at runtime, so a program
# gains no hard GUI dependencies. SDL_GPU draws through neither the 2D
# renderer nor OpenGL, and nothing uses the camera, so those are left out.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${GOOSE_GFX_SDL}" SDL EXCLUDE_FROM_ALL)

# SDL_GPU's Metal backend views the mip and layer a compute pass writes with
# the texture's own type, which Metal refuses for one face of a cube (a cube
# view needs a multiple of 6 slices) and which hands a 2D array view to a
# shader's texture2d. Its Vulkan backend views one layer as 2D, and a 3D
# texture as 3D; SDL_gpu_metal.m is compiled from a copy that does the same.
get_target_property(gfx_sdl_sources SDL3-static SOURCES)
set(gfx_metal_src ${gfx_sdl_sources})
list(FILTER gfx_metal_src INCLUDE REGEX "/src/gpu/metal/SDL_gpu_metal\\.m$")
if(gfx_metal_src)
    file(READ "${gfx_metal_src}" gfx_metal)
    set(gfx_view_type "textureType:SDLToMetal_TextureType(textureContainer->header.info.type, false)")
    string(FIND "${gfx_metal}" "${gfx_view_type}" gfx_at)
    if(gfx_at EQUAL -1)
        message(FATAL_ERROR "gfx: ${gfx_metal_src} no longer views a compute pass's "
                            "storage textures as CMakeLists.txt expects: if SDL views one "
                            "layer as 2D now, drop the copy made here")
    endif()
    string(REPLACE "${gfx_view_type}"
           "textureType:(textureContainer->header.info.type == SDL_GPU_TEXTURETYPE_3D ? MTLTextureType3D : MTLTextureType2D)"
           gfx_metal "${gfx_metal}")
    set(gfx_metal_copy "${CMAKE_CURRENT_BINARY_DIR}/sdl_metal/SDL_gpu_metal.m")
    set(gfx_old "")
    if(EXISTS "${gfx_metal_copy}")
        file(READ "${gfx_metal_copy}" gfx_old)
    endif()
    if(NOT gfx_old STREQUAL gfx_metal)
        file(WRITE "${gfx_metal_copy}" "${gfx_metal}")
    endif()
    list(REMOVE_ITEM gfx_sdl_sources "${gfx_metal_src}")
    list(APPEND gfx_sdl_sources "${gfx_metal_copy}")
    set_property(TARGET SDL3-static PROPERTY SOURCES ${gfx_sdl_sources})
    # The copy's "../SDL_sysgpu.h" and "Metal_Blit.h", from where the original is.
    get_filename_component(gfx_metal_dir "${gfx_metal_src}" DIRECTORY)
    target_include_directories(SDL3-static PRIVATE "${gfx_metal_dir}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${gfx_metal_src}")
endif()

# --- the gfx layer -----------------------------------------------------------
add_library(goose_gfx STATIC
    src/gfx/gfx_api.h
    src/gfx/gfx_blob.h
    src/gfx/gfx_internal.h
    src/gfx/gfx_device.c
    src/gfx/gfx_resources.c
    src/gfx/gfx_pipeline.c
    src/gfx/gfx_draw.c
)
target_link_libraries(goose_gfx PUBLIC SDL3::SDL3-static)

# --- the audio layer: the PCM mixer, no window ---------------------------------
# miniaudio is third-party and one translation unit. Warnings are not ours
# to act on; MSVC needs /bigobj for a file of this size.
add_library(goose_miniaudio OBJECT third_party/miniaudio/miniaudio.c)
target_include_directories(goose_miniaudio PRIVATE third_party/miniaudio)
set_target_properties(goose_miniaudio PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON
                      LINKER_LANGUAGE C INTERPROCEDURAL_OPTIMIZATION OFF)
if(MSVC)
    target_compile_options(goose_miniaudio PRIVATE /W0 /utf-8 /bigobj)
else()
    target_compile_options(goose_miniaudio PRIVATE -w)
endif()

add_library(goose_audio STATIC
    src/audio/audio.c
    src/audio/audio_decode.c
    src/audio/audio_api.h
    src/audio/audio_decode.h)
target_include_directories(goose_audio PRIVATE third_party/miniaudio)
target_link_libraries(goose_audio PUBLIC SDL3::SDL3-static PRIVATE goose_miniaudio)

# --- the ui layer: Nuklear, one header, compiled once in ui_nuklear.c ----------
set(ui_layer_sources
    src/ui/ui_core.c
    src/ui/ui_font.c
    src/ui/ui_window.c
    src/ui/ui_widget.c
    src/ui/ui_style.c
    src/ui/ui_draw.c
)
add_library(goose_ui STATIC src/ui/ui_api.h src/ui/ui_internal.h src/ui/ui_nuklear.c ${ui_layer_sources})
target_include_directories(goose_ui PRIVATE "${GOOSE_GFX_nuklear}")
if(NOT WIN32)
    target_link_libraries(goose_ui PUBLIC m)
endif()

foreach(t IN ITEMS goose_gfx goose_audio goose_ui)
    set_target_properties(${t} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON
                          INTERPROCEDURAL_OPTIMIZATION OFF)
endforeach()
# Warnings for the layers, none for Nuklear's implementation: third-party
# code is not ours to act on.
if(MSVC)
    foreach(t IN ITEMS goose_gfx goose_audio)
        target_compile_options(${t} PRIVATE /W4 /utf-8)
    endforeach()
    set_source_files_properties(${ui_layer_sources} PROPERTIES COMPILE_OPTIONS "/W4;/utf-8")
    set_source_files_properties(src/ui/ui_nuklear.c PROPERTIES COMPILE_OPTIONS "/W0;/utf-8")
    foreach(t IN ITEMS goose_gfx goose_audio goose_ui)
        target_compile_definitions(${t} PRIVATE _CRT_SECURE_NO_WARNINGS)
    endforeach()
else()
    foreach(t IN ITEMS goose_gfx goose_audio)
        target_compile_options(${t} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    endforeach()
    set_source_files_properties(${ui_layer_sources} PROPERTIES COMPILE_OPTIONS
                                "-Wall;-Wextra;-Wno-missing-field-initializers")
    set_source_files_properties(src/ui/ui_nuklear.c PROPERTIES COMPILE_OPTIONS "-w")
endif()

# --- the package -------------------------------------------------------------
add_library(goose_gfx_package INTERFACE)
target_link_libraries(goose_gfx_package INTERFACE goose_gfx goose_audio goose_ui)

# The audio layer's own test, never part of a normal build: SDL's dummy
# driver, no device.
add_executable(goose_audio_test EXCLUDE_FROM_ALL test/audio_device.c)
target_link_libraries(goose_audio_test PRIVATE goose_audio)
set_target_properties(goose_audio_test PROPERTIES C_STANDARD 11)

# The window input test requires a display and GPU.
add_executable(goose_gfx_input_test EXCLUDE_FROM_ALL test/window/gfx_input.c)
target_link_libraries(goose_gfx_input_test PRIVATE goose_gfx)
set_target_properties(goose_gfx_input_test PROPERTIES C_STANDARD 11)

file(STRINGS "${GOOSE_GFX_SDL}/include/SDL3/SDL_version.h" gfx_sdl_version
     REGEX "^#define SDL_(MAJOR|MINOR|MICRO)_VERSION +[0-9]+")
string(REGEX REPLACE "[^;]* ([0-9]+);[^;]* ([0-9]+);[^;]* ([0-9]+)" "\\1.\\2.\\3"
       gfx_sdl_version "${gfx_sdl_version}")
file(READ "${GOOSE_GFX_nuklear}/clib.json" ui_clib)
string(REGEX MATCH "\"version\": *\"([0-9.]+)\"" ui_version_match "${ui_clib}")
message(STATUS "gfx: SDL ${gfx_sdl_version} and Nuklear ${CMAKE_MATCH_1}, static")
