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
add_subdirectory(${XBOXRECOMP_DIR} ${CMAKE_BINARY_DIR}/xboxrecomp)

# ── Lifted game code (gen/ — rebuilt by tools/regen.py, never hand-edited) ──
file(GLOB RECOMP_GEN_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gen/*.c")
if(NOT RECOMP_GEN_SOURCES)
    message(FATAL_ERROR
        "No lifted C files found in gen/. Run 'python tools/regen.py' first.")
endif()

add_library(rct1_gen STATIC ${RECOMP_GEN_SOURCES})
# Observe the call at 0x00011010 before the XDK tick counter increments.
target_compile_definitions(rct1_gen PRIVATE RECOMP_CALL_PROFILE=1 RECOMP_CALL_PROFILE_VA=0x00195790u RECOMP_CALL_PROFILE_VA2=0x00195680u RECOMP_CALL_PROFILE_VA3=0x00195770u RECOMP_CALL_PROFILE_VA4=0x00190B00u)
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

# ── PC host executable ──────────────────────────────────────────────────────
set(RCT1SW_SOURCES
    src/boot/main.c
    src/boot/verify.c
    src/overrides/recomp_manual.c
    src/platform/enhancements.c
    src/platform/enhancements_test.c
    src/platform/joycon_preview.c
    src/platform/switch_labels.c
    src/platform/touch_cursor.c
    src/platform/vk_nv2a.c
)

add_executable(rct1sw ${RCT1SW_SOURCES})

target_include_directories(rct1sw PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/gen
    ${XBOXRECOMP_DIR}/templates/runtime
    ${XBOXRECOMP_DIR}/include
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
