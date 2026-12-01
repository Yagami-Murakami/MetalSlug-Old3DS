cmake_minimum_required(VERSION 3.21)
project(MetalSlugOld3DS LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT NINTENDO_3DS)
    message(FATAL_ERROR "Configure with the devkitARM 3DS toolchain file ($DEVKITPRO/cmake/3DS.cmake)")
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "armv6k")
    message(FATAL_ERROR "Expected the Old 3DS ARMv6K target; got '${CMAKE_SYSTEM_PROCESSOR}'")
endif()

if(NOT DEVKITPRO)
    if(DEFINED ENV{DEVKITPRO})
        set(DEVKITPRO "$ENV{DEVKITPRO}")
    else()
        message(FATAL_ERROR "Set DEVKITPRO (for example: export DEVKITPRO=/opt/devkitpro)")
    endif()
endif()

get_filename_component(MSLUG_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(NEOGEORECOMP_DIR "${MSLUG_ROOT}/neogeorecomp" CACHE PATH "NeoGeoRecomp submodule")

# The Linux host build creates the game C and the Musashi opcode source. This
# project consumes those outputs; it deliberately does not add the recompiler
# or m68kmake targets, which would be ARM binaries that cannot run on the host.
set(MSLUG_GENERATED_DIR "${MSLUG_ROOT}/build/generated" CACHE PATH
    "Host-generated Metal Slug C directory (never commit or distribute)")
get_filename_component(MSLUG_GENERATED_DIR "${MSLUG_GENERATED_DIR}" ABSOLUTE)
get_filename_component(_mslug_host_build_dir "${MSLUG_GENERATED_DIR}" DIRECTORY)
set(MSLUG_MUSASHI_GENERATED_DIR "${_mslug_host_build_dir}/neogeorecomp_build/musashi_gen" CACHE PATH
    "Host-generated Musashi opcode C and header")
get_filename_component(MSLUG_MUSASHI_GENERATED_DIR "${MSLUG_MUSASHI_GENERATED_DIR}" ABSOLUTE)
set(MSLUG_DIST_DIR "${MSLUG_ROOT}/dist" CACHE PATH "Directory for local 3DS packages")
get_filename_component(MSLUG_DIST_DIR "${MSLUG_DIST_DIR}" ABSOLUTE)

foreach(required_file
        "${NEOGEORECOMP_DIR}/CMakeLists.txt"
        "${MSLUG_GENERATED_DIR}/recomp_table.c"
        "${MSLUG_GENERATED_DIR}/recomp_common.h"
        "${MSLUG_GENERATED_DIR}/z80_recomp_mslug.inc"
        "${MSLUG_MUSASHI_GENERATED_DIR}/m68kops.c"
        "${MSLUG_MUSASHI_GENERATED_DIR}/m68kops.h")
    if(NOT EXISTS "${required_file}")
        message(FATAL_ERROR "Missing host-build input: ${required_file}. Build the Linux host target first.")
    endif()
endforeach()

set(MSLUG_RECOMPILED_SOURCES)
set(_mslug_generated_bytes 0)
foreach(index RANGE 0 15)
    if(index LESS 10)
        set(source "${MSLUG_GENERATED_DIR}/recomp_0${index}.c")
    else()
        set(source "${MSLUG_GENERATED_DIR}/recomp_${index}.c")
    endif()
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "Missing generated file ${source}; the host generator must emit all 16 units.")
    endif()
    file(SIZE "${source}" source_size)
    math(EXPR _mslug_generated_bytes "${_mslug_generated_bytes} + ${source_size}")
    list(APPEND MSLUG_RECOMPILED_SOURCES "${source}")
endforeach()
file(SIZE "${MSLUG_GENERATED_DIR}/recomp_table.c" _mslug_table_bytes)
math(EXPR _mslug_generated_bytes "${_mslug_generated_bytes} + ${_mslug_table_bytes}")

set(NG_EXT "${NEOGEORECOMP_DIR}/ext")
set(NG_SRC "${NEOGEORECOMP_DIR}/src")
set(MUSASHI_DIR "${NG_EXT}/musashi")
set(Z80_DIR "${NG_EXT}/z80")
set(MSLUG_YMFM_DIR "${NG_EXT}/ymfm/src" CACHE PATH "YMFM source directory (allow V8 isolation build)")
set(YMFM_DIR "${MSLUG_YMFM_DIR}")
option(MSLUG_YMFM_V8 "Build against V8 ymfm sources without set_adpcm_roms" OFF)
option(MSLUG_AUDIO_V8_DEFAULT "Default audio NDSP/SPSC sync to V8 behavior" OFF)
option(MSLUG_VIDEO_DEFAULT_C3D_EXP "Default video to experimental V9 Citro3D direct backend" OFF)
set(MSLUG_BUILD_VARIANT "v9.1-HardwareFix" CACHE STRING "Variant tag printed in port.log")
set(MSLUG_SMDH_TITLE "Metal Slug - Old 3DS" CACHE STRING "SMDH short title")
set(MSLUG_SMDH_SUBTITLE "Neo Geo static recompilation" CACHE STRING "SMDH long description")

foreach(required_file
        "${MUSASHI_DIR}/m68kcpu.c"
        "${MUSASHI_DIR}/m68kdasm.c"
        "${MUSASHI_DIR}/softfloat/softfloat.c"
        "${Z80_DIR}/z80.c"
        "${YMFM_DIR}/ymfm_opn.cpp"
        "${YMFM_DIR}/ymfm_adpcm.cpp"
        "${YMFM_DIR}/ymfm_ssg.cpp"
        "${YMFM_DIR}/ymfm_misc.cpp")
    if(NOT EXISTS "${required_file}")
        message(FATAL_ERROR "Missing NeoGeoRecomp source/submodule file: ${required_file}")
    endif()
endforeach()

find_program(MSLUG_PICASSO picasso HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(MSLUG_TEX3DS tex3ds HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(MSLUG_3DSXTOOL 3dsxtool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(MSLUG_BANNERTOOL bannertool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(MSLUG_MAKEROM makerom HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
set(MSLUG_SMDH_ICON "${MSLUG_ROOT}/assets/v9.2/icon.png" CACHE FILEPATH "3DS HOME menu icon PNG (48x48)")
set(MSLUG_BANNER_IMAGE "${MSLUG_ROOT}/assets/v9.2/banner.png" CACHE FILEPATH "3DS HOME banner image PNG (256x128)")
set(MSLUG_BANNER_AUDIO "" CACHE FILEPATH "Optional 3DS HOME banner WAV (PCM16 mono); defaults to generated 0.25s silent WAV")
set(MSLUG_SMDH_CIA_FLAGS "visible,allow3d,recordusage,extendedbanner" CACHE STRING "SMDH flags for CIA package")
set(MSLUG_PACKAGE_BASENAME "MetalSlug-Old3DS" CACHE STRING "Base filename for local 3DS packages")
set(MSLUG_OPENDSP_INCLUDE_DIR "" CACHE PATH "OpenDSP library include directory")
set(MSLUG_OPENDSP_LIBRARY "" CACHE FILEPATH "OpenDSP archive built for ARMv6K")
option(NG_NO_VERIFY "Disable --verify oracle overhead and Musashi disassembler on 3DS" ON)
option(MSLUG_DIAGNOSTIC_BUILD "Build the initialization diagnostic edition" OFF)
option(MSLUG_RECOMP_OPT_O3 "Compile generated 68000 C with -O3 instead of -Os" OFF)
option(MSLUG_OLD3DS_LTO "Enable Link-Time Optimization on C/C++ runtime/ymfm/z80 targets" ON)
set(MSLUG_OLD3DS_COMMON_FLAGS
    -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -ffast-math
    -fno-strict-aliasing -ffunction-sections -fdata-sections)
set(MSLUG_OLD3DS_OPT_FLAGS -O3 ${MSLUG_OLD3DS_COMMON_FLAGS})
set(MSLUG_OLD3DS_SIZE_FLAGS -Os ${MSLUG_OLD3DS_COMMON_FLAGS})
set(MSLUG_OLD3DS_BALANCED_FLAGS -O2 ${MSLUG_OLD3DS_COMMON_FLAGS})
if(MSLUG_OLD3DS_LTO)
    set(MSLUG_LTO_FLAGS -flto=auto -ffat-lto-objects)
else()
    set(MSLUG_LTO_FLAGS)
endif()
set(MSLUG_RSF "${CMAKE_CURRENT_LIST_DIR}/MetalSlug-Old3DS.rsf" CACHE FILEPATH
    "CIA exheader configuration")
if(NOT EXISTS "${MSLUG_SMDH_ICON}")
    message(FATAL_ERROR "Missing icon input for SMDH: ${MSLUG_SMDH_ICON}")
endif()
if(NOT EXISTS "${MSLUG_BANNER_IMAGE}")
    message(FATAL_ERROR "Missing banner image input: ${MSLUG_BANNER_IMAGE}")
endif()
if(MSLUG_BANNER_AUDIO)
    if(NOT EXISTS "${MSLUG_BANNER_AUDIO}")
        message(FATAL_ERROR "Missing banner audio input: ${MSLUG_BANNER_AUDIO}")
    endif()
    set(_mslug_banner_audio_file "${MSLUG_BANNER_AUDIO}")
    set(_mslug_banner_audio_dep "${MSLUG_BANNER_AUDIO}")
else()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(_mslug_banner_audio_file "${CMAKE_CURRENT_BINARY_DIR}/banner_silent.wav")
    add_custom_command(OUTPUT "${_mslug_banner_audio_file}"
        COMMAND "${Python3_EXECUTABLE}" "${MSLUG_ROOT}/scripts/generate_v92_assets.py"
            --wav-only "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${MSLUG_ROOT}/scripts/generate_v92_assets.py"
        COMMENT "Generating minimal silent PCM16 WAV for HOME banner"
        VERBATIM)
    set(_mslug_banner_audio_dep "${_mslug_banner_audio_file}")
endif()

set(MSLUG_MUSASHI_SOURCES
    "${MUSASHI_DIR}/m68kcpu.c"
    "${MUSASHI_DIR}/softfloat/softfloat.c"
    "${MSLUG_MUSASHI_GENERATED_DIR}/m68kops.c"
    "${NG_SRC}/musashi_glue.c")
if(NOT NG_NO_VERIFY)
    list(APPEND MSLUG_MUSASHI_SOURCES "${MUSASHI_DIR}/m68kdasm.c")
endif()

add_library(mslug_musashi STATIC ${MSLUG_MUSASHI_SOURCES})
target_include_directories(mslug_musashi
    PUBLIC "${MUSASHI_DIR}" "${MSLUG_MUSASHI_GENERATED_DIR}" "${NG_SRC}"
    PRIVATE "${NEOGEORECOMP_DIR}/include")
target_compile_definitions(mslug_musashi PUBLIC MUSASHI_CNF=\"ng_musashi_conf.h\")
target_compile_options(mslug_musashi PRIVATE
    ${MSLUG_OLD3DS_SIZE_FLAGS} -w)
target_link_libraries(mslug_musashi PUBLIC m)

add_library(mslug_z80 STATIC "${Z80_DIR}/z80.c")
target_include_directories(mslug_z80 PUBLIC "${Z80_DIR}")
target_compile_definitions(mslug_z80 PRIVATE
    Z80_MSLUG_RECOMP_INC="${MSLUG_GENERATED_DIR}/z80_recomp_mslug.inc")
set_source_files_properties("${Z80_DIR}/z80.c" PROPERTIES
    OBJECT_DEPENDS "${MSLUG_GENERATED_DIR}/z80_recomp_mslug.inc")
target_compile_options(mslug_z80 PRIVATE
    ${MSLUG_OLD3DS_BALANCED_FLAGS} ${MSLUG_LTO_FLAGS} -w)

add_library(mslug_ymfm STATIC
    "${YMFM_DIR}/ymfm_opn.cpp"
    "${YMFM_DIR}/ymfm_adpcm.cpp"
    "${YMFM_DIR}/ymfm_ssg.cpp"
    "${YMFM_DIR}/ymfm_misc.cpp")
target_include_directories(mslug_ymfm SYSTEM PUBLIC "${YMFM_DIR}")
target_compile_definitions(mslug_ymfm PRIVATE YMFM_YM2610_ONLY=1)
target_compile_options(mslug_ymfm PRIVATE
    ${MSLUG_OLD3DS_OPT_FLAGS} ${MSLUG_LTO_FLAGS})

set(MSLUG_RUNTIME_HOT_SOURCES
    "${NG_SRC}/neogeo.c"
    "${NG_SRC}/exec.c"
    "${NG_SRC}/cpu.c"
    "${NG_SRC}/bus.c"
    "${NG_SRC}/lspc.c"
    "${NG_SRC}/video.c"
    "${NG_SRC}/audio.c"
    "${NG_SRC}/ym2610.cpp"
    "${MSLUG_ROOT}/src/3ds/platform_3ds.c"
    "${MSLUG_ROOT}/src/3ds/video_pica.c"
    "${MSLUG_ROOT}/src/3ds/audio_ndsp.c")
set(MSLUG_RUNTIME_COLD_SOURCES
    "${NG_SRC}/io.c"
    "${NG_SRC}/romload.c")
set_source_files_properties(${MSLUG_RUNTIME_HOT_SOURCES} PROPERTIES COMPILE_OPTIONS "-O3")
set_source_files_properties(${MSLUG_RUNTIME_COLD_SOURCES} PROPERTIES COMPILE_OPTIONS "-Os")

set(_mslug_variant_defs "MSLUG_BUILD_VARIANT=\"${MSLUG_BUILD_VARIANT}\"")
if(MSLUG_YMFM_V8)
    list(APPEND _mslug_variant_defs MSLUG_YMFM_V8=1)
endif()
if(MSLUG_AUDIO_V8_DEFAULT)
    list(APPEND _mslug_variant_defs MSLUG_AUDIO_V8_DEFAULT=1)
endif()
if(MSLUG_VIDEO_DEFAULT_C3D_EXP)
    list(APPEND _mslug_variant_defs MSLUG_VIDEO_DEFAULT_C3D_EXP=1)
endif()

add_library(mslug_runtime_3ds STATIC
    ${MSLUG_RUNTIME_HOT_SOURCES}
    ${MSLUG_RUNTIME_COLD_SOURCES})
target_include_directories(mslug_runtime_3ds
    PUBLIC "${NEOGEORECOMP_DIR}/include"
    PRIVATE "${NG_SRC}" "${MSLUG_ROOT}/src" "${MSLUG_ROOT}/src/3ds")
target_compile_definitions(mslug_runtime_3ds PRIVATE NG_NO_MISS_LOG=1 ${_mslug_variant_defs})
if(MSLUG_DIAGNOSTIC_BUILD)
    target_compile_definitions(mslug_runtime_3ds PRIVATE MSLUG_DIAGNOSTIC_BUILD=1)
endif()
if(NG_NO_VERIFY)
    target_compile_definitions(mslug_runtime_3ds PRIVATE NG_NO_VERIFY=1 NG_NO_MISS_LOG=1)
endif()
target_compile_options(mslug_runtime_3ds PRIVATE
    ${MSLUG_OLD3DS_COMMON_FLAGS} ${MSLUG_LTO_FLAGS} -Wall -Wextra)
target_link_libraries(mslug_runtime_3ds PUBLIC mslug_musashi mslug_z80 mslug_ymfm)
if(MSLUG_OPENDSP_INCLUDE_DIR OR MSLUG_OPENDSP_LIBRARY)
    if(NOT EXISTS "${MSLUG_OPENDSP_INCLUDE_DIR}/opendsp.h" OR
       NOT EXISTS "${MSLUG_OPENDSP_LIBRARY}")
        message(FATAL_ERROR "Set both MSLUG_OPENDSP_INCLUDE_DIR and MSLUG_OPENDSP_LIBRARY to the ARM OpenDSP build")
    endif()
    add_library(mslug_opendsp STATIC IMPORTED)
    set_target_properties(mslug_opendsp PROPERTIES
        IMPORTED_LOCATION "${MSLUG_OPENDSP_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${MSLUG_OPENDSP_INCLUDE_DIR}")
    target_compile_definitions(mslug_runtime_3ds PRIVATE MSLUG_HAVE_OPENDSP=1)
    target_link_libraries(mslug_runtime_3ds PRIVATE mslug_opendsp)
    message(STATUS "OpenDSP enabled: ${MSLUG_OPENDSP_LIBRARY}")
endif()

set(MSLUG_RECOMPILED_ARCHIVE "" CACHE FILEPATH
    "Optional prebuilt local ARM recompilation archive from identical generated sources")
if(MSLUG_RECOMPILED_ARCHIVE)
    if(NOT EXISTS "${MSLUG_RECOMPILED_ARCHIVE}")
        message(FATAL_ERROR "Missing prebuilt recompilation archive: ${MSLUG_RECOMPILED_ARCHIVE}")
    endif()
    message(WARNING
        "Using prebuilt MSLUG_RECOMPILED_ARCHIVE='${MSLUG_RECOMPILED_ARCHIVE}'. "
        "Skipping local compilation of the 16 generated units; verify that the archive matches MSLUG_GENERATED_DIR, -Os, and NG_NO_VERIFY=${NG_NO_VERIFY}.")
    add_library(mslug_recompiled STATIC IMPORTED)
    set_target_properties(mslug_recompiled PROPERTIES
        IMPORTED_LOCATION "${MSLUG_RECOMPILED_ARCHIVE}"
        INTERFACE_INCLUDE_DIRECTORIES "${MSLUG_GENERATED_DIR};${NEOGEORECOMP_DIR}/include")
else()
    add_library(mslug_recompiled STATIC
        "${MSLUG_GENERATED_DIR}/recomp_table.c"
        ${MSLUG_RECOMPILED_SOURCES})
    target_include_directories(mslug_recompiled
        PUBLIC "${MSLUG_GENERATED_DIR}" "${NEOGEORECOMP_DIR}/include"
        PRIVATE "${NG_SRC}")
    if(NG_NO_VERIFY)
        target_compile_definitions(mslug_recompiled PRIVATE NG_NO_VERIFY=1)
    endif()
    if(MSLUG_RECOMP_OPT_O3)
        set_source_files_properties("${MSLUG_GENERATED_DIR}/recomp_table.c" ${MSLUG_RECOMPILED_SOURCES}
            PROPERTIES COMPILE_OPTIONS "-O3")
    else()
        set(_recomp_hot_src "${MSLUG_GENERATED_DIR}/recomp_00.c")
        set(_recomp_cold_srcs "${MSLUG_GENERATED_DIR}/recomp_table.c")
        foreach(_src ${MSLUG_RECOMPILED_SOURCES})
            if(NOT _src STREQUAL _recomp_hot_src)
                list(APPEND _recomp_cold_srcs "${_src}")
            endif()
        endforeach()
        set_source_files_properties("${_recomp_hot_src}" PROPERTIES COMPILE_OPTIONS "-O2")
        set_source_files_properties(${_recomp_cold_srcs} PROPERTIES COMPILE_OPTIONS "-Os")
    endif()
    target_compile_options(mslug_recompiled PRIVATE
        ${MSLUG_OLD3DS_COMMON_FLAGS}
        -Wno-unused-label -Wno-unused-variable -Wno-unused-but-set-variable)
endif()

set(MSLUG_VIDEO_SHADER "${MSLUG_ROOT}/src/3ds/mslug_video.v.pica")
set(MSLUG_VIDEO_SHADER_BIN "${CMAKE_CURRENT_BINARY_DIR}/mslug_video.shbin")
set(MSLUG_VIDEO_SHADER_OBJ "${CMAKE_CURRENT_BINARY_DIR}/mslug_video_shbin.o")
add_custom_command(OUTPUT "${MSLUG_VIDEO_SHADER_OBJ}"
    BYPRODUCTS "${MSLUG_VIDEO_SHADER_BIN}"
    COMMAND "${MSLUG_PICASSO}" "--out=${MSLUG_VIDEO_SHADER_BIN}" "${MSLUG_VIDEO_SHADER}"
    COMMAND "${CMAKE_OBJCOPY}" -I binary -O elf32-littlearm -B arm
        --set-section-alignment .data=4
        --rename-section .data=.rodata,alloc,load,readonly,data,contents
        mslug_video.shbin mslug_video_shbin.o
    DEPENDS "${MSLUG_VIDEO_SHADER}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "Building PICA200 presentation shader"
    VERBATIM)
set_source_files_properties("${MSLUG_VIDEO_SHADER_OBJ}" PROPERTIES
    GENERATED TRUE EXTERNAL_OBJECT TRUE)

set(MSLUG_BEZEL_T3S_DIR "${MSLUG_ROOT}/assets/v9.2/t3s")
set(MSLUG_BEZEL_DEF_T3S "${MSLUG_BEZEL_T3S_DIR}/bezel_default.t3s")
set(MSLUG_BEZEL_DEF_BIN "${CMAKE_CURRENT_BINARY_DIR}/bezel_default.t3x")
set(MSLUG_BEZEL_DEF_OBJ "${CMAKE_CURRENT_BINARY_DIR}/bezel_default_t3x.o")
add_custom_command(OUTPUT "${MSLUG_BEZEL_DEF_OBJ}"
    BYPRODUCTS "${MSLUG_BEZEL_DEF_BIN}"
    COMMAND "${MSLUG_TEX3DS}" -i "${MSLUG_BEZEL_DEF_T3S}" -o "${MSLUG_BEZEL_DEF_BIN}"
    COMMAND "${CMAKE_OBJCOPY}" -I binary -O elf32-littlearm -B arm
        --set-section-alignment .data=4
        --rename-section .data=.rodata,alloc,load,readonly,data,contents
        bezel_default.t3x bezel_default_t3x.o
    DEPENDS
        "${MSLUG_BEZEL_DEF_T3S}"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_default/top.png"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_default/bottom.png"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_default/left.png"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_default/right.png"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "Packing PICA200 default bezel texture atlas"
    VERBATIM)
set_source_files_properties("${MSLUG_BEZEL_DEF_OBJ}" PROPERTIES
    GENERATED TRUE EXTERNAL_OBJECT TRUE)

set(MSLUG_BEZEL_ALT_T3S "${MSLUG_BEZEL_T3S_DIR}/bezel_alt.t3s")
set(MSLUG_BEZEL_ALT_BIN "${CMAKE_CURRENT_BINARY_DIR}/bezel_alt.t3x")
set(MSLUG_BEZEL_ALT_OBJ "${CMAKE_CURRENT_BINARY_DIR}/bezel_alt_t3x.o")
add_custom_command(OUTPUT "${MSLUG_BEZEL_ALT_OBJ}"
    BYPRODUCTS "${MSLUG_BEZEL_ALT_BIN}"
    COMMAND "${MSLUG_TEX3DS}" -i "${MSLUG_BEZEL_ALT_T3S}" -o "${MSLUG_BEZEL_ALT_BIN}"
    COMMAND "${CMAKE_OBJCOPY}" -I binary -O elf32-littlearm -B arm
        --set-section-alignment .data=4
        --rename-section .data=.rodata,alloc,load,readonly,data,contents
        bezel_alt.t3x bezel_alt_t3x.o
    DEPENDS
        "${MSLUG_BEZEL_ALT_T3S}"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_alt/top.png"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_alt/bottom.png"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_alt/left.png"
        "${MSLUG_BEZEL_T3S_DIR}/bezel_alt/right.png"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "Packing PICA200 alternate bezel texture atlas"
    VERBATIM)
set_source_files_properties("${MSLUG_BEZEL_ALT_OBJ}" PROPERTIES
    GENERATED TRUE EXTERNAL_OBJECT TRUE)

add_executable(MetalSlugOld3DS
    "${MSLUG_VIDEO_SHADER_OBJ}"
    "${MSLUG_BEZEL_DEF_OBJ}"
    "${MSLUG_BEZEL_ALT_OBJ}"
    "${MSLUG_ROOT}/src/3ds/main_3ds.c"
    "${MSLUG_ROOT}/src/game.c")
set_target_properties(MetalSlugOld3DS PROPERTIES
    OUTPUT_NAME "MetalSlug-Old3DS"
    SUFFIX ".elf")
target_include_directories(MetalSlugOld3DS PRIVATE
    "${MSLUG_ROOT}/src"
    "${MSLUG_ROOT}/src/3ds"
    "${NG_SRC}")
target_compile_definitions(MetalSlugOld3DS PRIVATE MSLUG_HAVE_RECOMP=1 NG_NO_MISS_LOG=1 ${_mslug_variant_defs})
if(MSLUG_DIAGNOSTIC_BUILD)
    target_compile_definitions(MetalSlugOld3DS PRIVATE MSLUG_DIAGNOSTIC_BUILD=1)
endif()
if(NG_NO_VERIFY)
    target_compile_definitions(MetalSlugOld3DS PRIVATE NG_NO_VERIFY=1)
endif()
target_compile_options(MetalSlugOld3DS PRIVATE
    ${MSLUG_OLD3DS_OPT_FLAGS} ${MSLUG_LTO_FLAGS})
target_link_options(MetalSlugOld3DS PRIVATE
    ${MSLUG_LTO_FLAGS}
    "-Wl,--gc-sections"
    "-Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/${MSLUG_PACKAGE_BASENAME}.map")
target_link_libraries(MetalSlugOld3DS PRIVATE
    mslug_recompiled
    mslug_runtime_3ds
    citro2d citro3d)
if(TARGET mslug_opendsp)
    target_link_libraries(MetalSlugOld3DS PRIVATE mslug_opendsp)
endif()
target_link_libraries(MetalSlugOld3DS PRIVATE ctru m)

set(MSLUG_SMDH "${CMAKE_CURRENT_BINARY_DIR}/${MSLUG_PACKAGE_BASENAME}.smdh")
add_custom_command(OUTPUT "${MSLUG_SMDH}"
    COMMAND "${MSLUG_BANNERTOOL}" makesmdh
        -s "${MSLUG_SMDH_TITLE}"
        -l "${MSLUG_SMDH_SUBTITLE}"
        -p "Metal Slug Native"
        -i "${MSLUG_SMDH_ICON}"
        -o "${MSLUG_SMDH}"
    DEPENDS "${MSLUG_SMDH_ICON}"
    COMMENT "Creating Metal Slug Old 3DS homebrew metadata (${MSLUG_SMDH_TITLE})"
    VERBATIM)

set(MSLUG_CIA_SMDH "${CMAKE_CURRENT_BINARY_DIR}/${MSLUG_PACKAGE_BASENAME}.cia.smdh")
add_custom_command(OUTPUT "${MSLUG_CIA_SMDH}"
    COMMAND "${MSLUG_BANNERTOOL}" makesmdh
        -s "${MSLUG_SMDH_TITLE}"
        -l "${MSLUG_SMDH_SUBTITLE}"
        -p "Metal Slug Native"
        -f "${MSLUG_SMDH_CIA_FLAGS}"
        -i "${MSLUG_SMDH_ICON}"
        -o "${MSLUG_CIA_SMDH}"
    DEPENDS "${MSLUG_SMDH_ICON}"
    COMMENT "Creating Metal Slug Old 3DS CIA metadata (${MSLUG_SMDH_TITLE})"
    VERBATIM)

set(MSLUG_BANNER "${CMAKE_CURRENT_BINARY_DIR}/${MSLUG_PACKAGE_BASENAME}.bnr")
add_custom_command(OUTPUT "${MSLUG_BANNER}"
    COMMAND "${MSLUG_BANNERTOOL}" makebanner
        -i "${MSLUG_BANNER_IMAGE}"
        -a "${_mslug_banner_audio_file}"
        -o "${MSLUG_BANNER}"
    DEPENDS "${MSLUG_BANNER_IMAGE}" "${_mslug_banner_audio_dep}"
    COMMENT "Creating Metal Slug Old 3DS HOME banner"
    VERBATIM)

set(MSLUG_3DSX "${MSLUG_DIST_DIR}/${MSLUG_PACKAGE_BASENAME}.3dsx")
add_custom_command(OUTPUT "${MSLUG_3DSX}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${MSLUG_DIST_DIR}"
    COMMAND "${MSLUG_3DSXTOOL}" "$<TARGET_FILE:MetalSlugOld3DS>" "${MSLUG_3DSX}" "--smdh=${MSLUG_SMDH}"
    DEPENDS MetalSlugOld3DS "${MSLUG_SMDH}"
    COMMENT "Packaging ${MSLUG_3DSX}"
    VERBATIM)
add_custom_target(MetalSlugOld3DS_3dsx ALL DEPENDS "${MSLUG_3DSX}")

set(MSLUG_CIA "${MSLUG_DIST_DIR}/${MSLUG_PACKAGE_BASENAME}.cia")
add_custom_command(OUTPUT "${MSLUG_CIA}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${MSLUG_DIST_DIR}"
    COMMAND "${MSLUG_MAKEROM}" -f cia -o "${MSLUG_CIA}"
        -elf "$<TARGET_FILE:MetalSlugOld3DS>"
        -rsf "${MSLUG_RSF}"
        -icon "${MSLUG_CIA_SMDH}" -banner "${MSLUG_BANNER}" -exefslogo -target t
    DEPENDS MetalSlugOld3DS "${MSLUG_CIA_SMDH}" "${MSLUG_BANNER}" "${MSLUG_RSF}"
    COMMENT "Packaging ${MSLUG_CIA} with local homebrew metadata and banner"
    VERBATIM)
add_custom_target(MetalSlugOld3DS_cia ALL DEPENDS "${MSLUG_CIA}")

message(STATUS "Old 3DS ARM target: ${CMAKE_SYSTEM_PROCESSOR}; C flags: ${CMAKE_C_FLAGS}")
message(STATUS "Generated game C: ${MSLUG_GENERATED_DIR} (${_mslug_generated_bytes} bytes, 16 units + table)")
message(STATUS "Musashi host-generated opcode C: ${MSLUG_MUSASHI_GENERATED_DIR}")
message(STATUS "Runtime sources: ${NG_SRC}/neogeo.c + 3DS platform; SDL/window sources excluded")
message(STATUS "3DS packages: ${MSLUG_3DSX} and ${MSLUG_CIA}; no ROM files are packaged")
