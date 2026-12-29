cmake_minimum_required(VERSION 3.20)

project(rct1sw C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_compile_definitions(
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

# ── xboxrecomp toolkit (MIT, pinned in third_party/xboxrecomp) ──────────────
set(XBOXRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/xboxrecomp" CACHE PATH
    "Path to the vendored xboxrecomp toolkit root")

set(XBOXRECOMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
if(NINTENDO_SWITCH)
    set(XBOXRECOMP_BUILD_D3D8 OFF CACHE BOOL "" FORCE)
endif()
add_subdirectory(${XBOXRECOMP_DIR} ${CMAKE_BINARY_DIR}/xboxrecomp)

# ── Lifted game code (gen/ — rebuilt by tools/regen.py, never hand-edited) ──
file(GLOB RECOMP_GEN_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gen/*.c")
if(NOT RECOMP_GEN_SOURCES)
    message(FATAL_ERROR
        "No lifted C files found in gen/. Run 'python tools/regen.py' first.")
endif()

add_library(rct1_gen STATIC ${RECOMP_GEN_SOURCES})
target_compile_definitions(rct1_gen PRIVATE RECOMP_LOCAL_REGS=1)

# Pure single-threaded RCT1 game-core chunks (0x00010000..0x0018CE97 and
# 0x001AF7FC..0x0038DAC5; strictly excluding XDK/CRT/D3D/DSOUND/XPP/DOLBY
# spin-wait sections): allow non-volatile RAM access so the compiler can
# eliminate redundant loads on sub/add/cmp, hoist loop invariants, and
# optimize inner sprite-blitting & peep-simulation loops.
foreach(_chunk_idx RANGE 0 29)
    string(LENGTH "${_chunk_idx}" _idx_len)
    if(_idx_len EQUAL 1)
        set(_chunk_file "${CMAKE_CURRENT_SOURCE_DIR}/gen/recomp_000${_chunk_idx}.c")
    else()
        set(_chunk_file "${CMAKE_CURRENT_SOURCE_DIR}/gen/recomp_00${_chunk_idx}.c")
    endif()
    if(EXISTS "${_chunk_file}")
        set_source_files_properties("${_chunk_file}" PROPERTIES COMPILE_DEFINITIONS "RECOMP_NONVOLATILE_MEM=1")
    endif()
endforeach()
foreach(_chunk_idx RANGE 34 65)
    set(_chunk_file "${CMAKE_CURRENT_SOURCE_DIR}/gen/recomp_00${_chunk_idx}.c")
    if(EXISTS "${_chunk_file}")
        set_source_files_properties("${_chunk_file}" PROPERTIES COMPILE_DEFINITIONS "RECOMP_NONVOLATILE_MEM=1")
    endif()
endforeach()

if(WIN32)
    # Observe the call at 0x00011010 before the XDK tick counter increments.
    target_compile_definitions(rct1_gen PRIVATE RECOMP_CALL_PROFILE=1 RECOMP_CALL_PROFILE_VA=0x00195790u RECOMP_CALL_PROFILE_VA2=0x00195680u RECOMP_CALL_PROFILE_VA3=0x00195770u RECOMP_CALL_PROFILE_VA4=0x00190B00u)
endif()
target_include_directories(rct1_gen PRIVATE
    ${XBOXRECOMP_DIR}/templates/runtime
    ${CMAKE_CURRENT_SOURCE_DIR}/gen
    ${XBOXRECOMP_DIR}/include
)

# Gate G5 Compiler Discipline:
# - Guest memory accesses alias arbitrarily -> -fno-strict-aliasing
# - No FMA contraction or fast-math reassociation -> -ffp-contract=off -fno-fast-math / /fp:strict
if(MSVC)
    target_compile_options(rct1_gen PRIVATE /fp:strict /bigobj /W0)
else()
    target_compile_options(rct1_gen PRIVATE
        -fno-strict-aliasing
        -ffp-contract=off
        -fno-fast-math
        -w
    )
endif()

# ── Host / Switch executable ────────────────────────────────────────────────
set(RCT1SW_SOURCES
    src/boot/main.c
    src/overrides/native_blitters.c
    src/overrides/native_paint_mt.c
    src/overrides/recomp_manual.c
    src/platform/enhancements.c
    src/platform/enhancements_test.c
    src/platform/gles2_nv2a.c
    src/platform/joycon_preview.c
    src/platform/nx_profile.c
    src/platform/switch_labels.c
    src/platform/switch_nx.c
    src/platform/touch_cursor.c
    src/platform/vk_nv2a.c
)
if(WIN32)
    list(APPEND RCT1SW_SOURCES src/boot/verify.c)
endif()

add_executable(rct1sw ${RCT1SW_SOURCES})

target_include_directories(rct1sw PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/gen
    ${XBOXRECOMP_DIR}/templates/runtime
    ${XBOXRECOMP_DIR}/include
    ${XBOXRECOMP_DIR}/src/d3d
)

target_link_libraries(rct1sw PRIVATE
    rct1_gen
    xboxrecomp
)

if(WIN32)
    target_link_libraries(rct1sw PRIVATE
        d3d11
        dxgi
        dxguid
        $<IF:$<BOOL:${MINGW}>,xinput1_4,xinput>
        winmm
        dbghelp
        bcrypt
    )
elseif(NINTENDO_SWITCH)
    option(RCT1SW_ENABLE_PROFILER "Enable 1 kHz Switch profiler call hook in rct1_gen" OFF)
    target_compile_definitions(rct1_gen PRIVATE RECOMP_SOFT_MMIO=1)
    if(RCT1SW_ENABLE_PROFILER)
        target_compile_definitions(rct1_gen PRIVATE RECOMP_NX_PROFILE_HOOK=1)
    endif()
    target_compile_definitions(rct1sw PRIVATE RECOMP_SOFT_MMIO=1)
    find_package(SDL2 REQUIRED)
    if(TARGET SDL2::SDL2-static)
        set_property(TARGET SDL2::SDL2-static APPEND PROPERTY INTERFACE_LINK_LIBRARIES m)
    endif()
    target_link_libraries(rct1sw PRIVATE
        SDL2::SDL2
        GLESv2
        EGL
        glapi
        drm_nouveau
        stdc++
        nx
        m
    )
    set_target_properties(rct1sw PROPERTIES SUFFIX ".elf")
    if(SWITCH_NACPTOOL AND SWITCH_ELF2NRO)
        set(RCT1SW_NACP "${CMAKE_CURRENT_BINARY_DIR}/rct1sw.nacp")
        set(RCT1SW_NRO  "${CMAKE_CURRENT_BINARY_DIR}/rct1sw.nro")
        set(RCT1SW_ICON "${CMAKE_CURRENT_BINARY_DIR}/icon.jpg")
        set(RCT1SW_ICON_ARG "")
        if(EXISTS "${RCT1SW_ICON}")
            set(RCT1SW_ICON_ARG "--icon=${RCT1SW_ICON}")
        endif()
        add_custom_command(TARGET rct1sw POST_BUILD
            COMMAND ${SWITCH_NACPTOOL} --create "RollerCoaster Tycoon" "rct1-sw" "0.8.1" "${RCT1SW_NACP}"
            COMMAND ${SWITCH_ELF2NRO} "$<TARGET_FILE:rct1sw>" "${RCT1SW_NRO}" "--nacp=${RCT1SW_NACP}" ${RCT1SW_ICON_ARG}
            COMMENT "Packaging Nintendo Switch NRO: ${RCT1SW_NRO}"
            VERBATIM
        )
    endif()
endif()

if(MSVC)
    target_compile_options(rct1sw PRIVATE /fp:strict /W3)
    target_link_options(rct1sw PRIVATE /LARGEADDRESSAWARE /MAP)
else()
    target_compile_options(rct1sw PRIVATE
        -fno-strict-aliasing
        -ffp-contract=off
        -fno-fast-math
    )
endif()
