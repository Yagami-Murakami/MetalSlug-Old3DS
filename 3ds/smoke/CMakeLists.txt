cmake_minimum_required(VERSION 3.21)
project(MetalSlug3DSSmoke VERSION 0.1.0 LANGUAGES C)

if(NOT NINTENDO_3DS)
    message(FATAL_ERROR "Configure this smoke test with the devkitARM 3DS toolchain")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT DEVKITPRO)
    if(DEFINED ENV{DEVKITPRO})
        set(DEVKITPRO "$ENV{DEVKITPRO}")
    else()
        message(FATAL_ERROR "Set DEVKITPRO or pass -DDEVKITPRO=<devkitPro root>")
    endif()
endif()

find_program(DKP_PICASSO picasso HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(DKP_3DSXTOOL 3dsxtool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(DKP_BANNERTOOL bannertool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(DKP_MAKEROM makerom HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(DKP_OBJCOPY arm-none-eabi-objcopy HINTS "${DEVKITARM}/bin" REQUIRED)

set(SHADER_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/smoke.v.pica")
set(SHADER_BINARY "${CMAKE_CURRENT_BINARY_DIR}/smoke.shbin")
file(WRITE "${SHADER_SOURCE}" [=[
; Tiny PICA200 shader for the smoke-test triangle.
.fvec projection[4]
.constf one(1.0, 1.0, 1.0, 1.0)
.out outpos position
.out outclr color
.alias inpos v0
.alias inclr v1
.alias ones one.xxxx

.proc main
	mov r0.xyz, inpos
	mov r0.w, ones
	dp4 outpos.x, projection[0], r0
	dp4 outpos.y, projection[1], r0
	dp4 outpos.z, projection[2], r0
	dp4 outpos.w, projection[3], r0
	mov outclr, inclr
	end
.end
]=])
add_custom_command(
    OUTPUT "${SHADER_BINARY}"
    COMMAND "${DKP_PICASSO}" "--out=${SHADER_BINARY}" "${SHADER_SOURCE}"
    DEPENDS "${SHADER_SOURCE}"
    COMMENT "Compiling PICA200 smoke-test shader"
    VERBATIM)

set(SHADER_OBJECT "${CMAKE_CURRENT_BINARY_DIR}/smoke_shbin.o")
add_custom_command(
    OUTPUT "${SHADER_OBJECT}"
    COMMAND "${DKP_OBJCOPY}" -I binary -O elf32-littlearm -B arm
            --rename-section .data=.rodata,alloc,load,readonly,data,contents
            smoke.shbin smoke_shbin.o
    DEPENDS "${SHADER_BINARY}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "Embedding the PICA200 shader in the 3DS executable"
    VERBATIM)

add_executable(MetalSlug3DSSmoke main.c "${SHADER_OBJECT}")
set_source_files_properties("${SHADER_OBJECT}" PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
target_compile_options(MetalSlug3DSSmoke PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(MetalSlug3DSSmoke PRIVATE citro3d ctru m)

set(SMDH_FILE "${CMAKE_CURRENT_BINARY_DIR}/MetalSlug3DSSmoke.smdh")
set(SMDH_ICON "${DEVKITPRO}/libctru/default_icon.png")
add_custom_command(
    OUTPUT "${SMDH_FILE}"
    COMMAND "${DKP_BANNERTOOL}" makesmdh
            -s "Metal Slug 3DS Smoke"
            -l "libctru/PICA200/HID smoke test"
            -p "Metal Slug Native"
            -i "${SMDH_ICON}"
            -o "${SMDH_FILE}"
    DEPENDS "${SMDH_ICON}"
    COMMENT "Creating smoke-test title metadata"
    VERBATIM)

set(THREEDSX_FILE "${CMAKE_CURRENT_BINARY_DIR}/MetalSlug3DSSmoke.3dsx")
add_custom_command(
    OUTPUT "${THREEDSX_FILE}"
    COMMAND "${DKP_3DSXTOOL}" "$<TARGET_FILE:MetalSlug3DSSmoke>" "${THREEDSX_FILE}" "--smdh=${SMDH_FILE}"
    DEPENDS MetalSlug3DSSmoke "${SMDH_FILE}"
    COMMENT "Packaging 3DSX smoke test"
    VERBATIM)
add_custom_target(smoke_3dsx ALL DEPENDS "${THREEDSX_FILE}")

set(RSF_FILE "${CMAKE_CURRENT_BINARY_DIR}/MetalSlug3DSSmoke.rsf")
file(WRITE "${RSF_FILE}" [=[
BasicInfo:
  Title: "Metal Slug 3DS Smoke"
  ProductCode: "MSLUG-SMK"
  Logo: Homebrew

TitleInfo:
  Category: Application
  UniqueId: 0x4D53

Option:
  UseOnSD: true
  FreeProductCode: true
  MediaFootPadding: false
  EnableCrypt: false
  EnableCompress: true

AccessControlInfo:
  CoreVersion: 2
  DescVersion: 2
  ReleaseKernelMajor: "02"
  ReleaseKernelMinor: "33"
  MemoryType: Application
  SystemMode: 64MB
  IdealProcessor: 0
  AffinityMask: 1
  Priority: 16
  HandleTableSize: 0x200
  FileSystemAccess:
   - DirectSdmc
  IoAccessControl:
  SystemCallAccess:
    ControlMemory: 1
    QueryMemory: 2
    ExitProcess: 3
    SleepThread: 10
    CreateThread: 8
    ExitThread: 9
    WaitSynchronization1: 36
    GetSystemTick: 40
    ConnectToPort: 71
    SendSyncRequest: 50
    CloseHandle: 60
  ServiceAccessControl:
   - APT:U
   - gsp::Gpu
   - gsp::Lcd
   - hid:USER

SystemControlInfo:
  SaveDataSize: 0KB
  RemasterVersion: 0
  StackSize: 0x10000
]=])

set(CIA_FILE "${CMAKE_CURRENT_BINARY_DIR}/MetalSlug3DSSmoke.cia")
add_custom_command(
    OUTPUT "${CIA_FILE}"
    COMMAND "${DKP_MAKEROM}" -f cia -o "${CIA_FILE}"
            -elf "$<TARGET_FILE:MetalSlug3DSSmoke>" -rsf "${RSF_FILE}"
            -icon "${SMDH_FILE}" -exefslogo -target t
    DEPENDS MetalSlug3DSSmoke "${RSF_FILE}" "${SMDH_FILE}"
    COMMENT "Packaging CIA smoke test (local homebrew test keys)"
    VERBATIM)
add_custom_target(smoke_cia DEPENDS "${CIA_FILE}")
