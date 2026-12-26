cmake_minimum_required(VERSION 3.21)
project(xr_plugin VERSION 1.1.0 LANGUAGES C CXX)

option(XR_BUILD_TESTS "Build the unit tests" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT, so users don't need the Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# The sources below are compiled once, for the plugin and the tests.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(Z7_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/third_party/7zip)
set(XR_DIR ${CMAKE_CURRENT_SOURCE_DIR}/CPP/7zip/Archive/Xr)

if(NOT EXISTS "${Z7_ROOT}/CPP/7zip/Archive/IArchive.h")
  message(FATAL_ERROR "Submodules are missing. Run:\n  git submodule update --init --recursive")
endif()

# --- Plugin sources ---------------------------------------------------------

set(XR_SOURCES
  ${XR_DIR}/Cp1251.cpp
  ${XR_DIR}/XrChunks.cpp
  ${XR_DIR}/XrFormat.cpp
  ${XR_DIR}/XrGameMtl.cpp
  ${XR_DIR}/XrHandler.cpp
  ${XR_DIR}/XrHandlerOut.cpp
  ${XR_DIR}/XrLanims.cpp
  ${XR_DIR}/XrParticleActions.cpp
  ${XR_DIR}/XrParticles.cpp
  ${XR_DIR}/XrSenvironment.cpp
  ${XR_DIR}/XrShaders.cpp
  ${XR_DIR}/XrShadersXrlc.cpp
  ${XR_DIR}/XrText.cpp
)

# --- 7-Zip sources the handler needs ----------------------------------------

set(Z7_SOURCES
  ${Z7_ROOT}/CPP/7zip/Archive/Common/CoderMixer2.cpp
  ${Z7_ROOT}/CPP/7zip/Archive/Common/HandlerOut.cpp
  ${Z7_ROOT}/CPP/7zip/Archive/Common/InStreamWithCRC.cpp
  ${Z7_ROOT}/CPP/7zip/Archive/Common/ItemNameUtils.cpp
  ${Z7_ROOT}/CPP/7zip/Archive/Common/OutStreamWithCRC.cpp
  ${Z7_ROOT}/CPP/7zip/Archive/Common/ParseProperties.cpp

  ${Z7_ROOT}/CPP/7zip/Common/CreateCoder.cpp
  ${Z7_ROOT}/CPP/7zip/Common/CWrappers.cpp
  ${Z7_ROOT}/CPP/7zip/Common/FilterCoder.cpp
  ${Z7_ROOT}/CPP/7zip/Common/InBuffer.cpp
  ${Z7_ROOT}/CPP/7zip/Common/InOutTempBuffer.cpp
  ${Z7_ROOT}/CPP/7zip/Common/LimitedStreams.cpp
  ${Z7_ROOT}/CPP/7zip/Common/MethodId.cpp
  ${Z7_ROOT}/CPP/7zip/Common/MethodProps.cpp
  ${Z7_ROOT}/CPP/7zip/Common/OutBuffer.cpp
  ${Z7_ROOT}/CPP/7zip/Common/ProgressUtils.cpp
  ${Z7_ROOT}/CPP/7zip/Common/PropId.cpp
  ${Z7_ROOT}/CPP/7zip/Common/StreamBinder.cpp
  ${Z7_ROOT}/CPP/7zip/Common/StreamObjects.cpp
  ${Z7_ROOT}/CPP/7zip/Common/StreamUtils.cpp
  ${Z7_ROOT}/CPP/7zip/Common/UniqBlocks.cpp
  ${Z7_ROOT}/CPP/7zip/Common/VirtThread.cpp

  ${Z7_ROOT}/CPP/7zip/Compress/CopyCoder.cpp

  ${Z7_ROOT}/CPP/Common/CRC.cpp
  ${Z7_ROOT}/CPP/Common/IntToString.cpp
  ${Z7_ROOT}/CPP/Common/LzFindPrepare.cpp
  ${Z7_ROOT}/CPP/Common/MyString.cpp
  ${Z7_ROOT}/CPP/Common/MyVector.cpp
  ${Z7_ROOT}/CPP/Common/NewHandler.cpp
  ${Z7_ROOT}/CPP/Common/StdInStream.cpp
  ${Z7_ROOT}/CPP/Common/StdOutStream.cpp
  ${Z7_ROOT}/CPP/Common/StringConvert.cpp
  ${Z7_ROOT}/CPP/Common/StringToInt.cpp
  ${Z7_ROOT}/CPP/Common/UTFConvert.cpp
  ${Z7_ROOT}/CPP/Common/Wildcard.cpp

  ${Z7_ROOT}/CPP/Windows/FileDir.cpp
  ${Z7_ROOT}/CPP/Windows/FileFind.cpp
  ${Z7_ROOT}/CPP/Windows/FileIO.cpp
  ${Z7_ROOT}/CPP/Windows/FileName.cpp
  ${Z7_ROOT}/CPP/Windows/PropVariant.cpp
  ${Z7_ROOT}/CPP/Windows/Synchronization.cpp
  ${Z7_ROOT}/CPP/Windows/System.cpp
  ${Z7_ROOT}/CPP/Windows/TimeUtils.cpp

  ${Z7_ROOT}/C/7zCrc.c
  ${Z7_ROOT}/C/7zCrcOpt.c
  ${Z7_ROOT}/C/Alloc.c
  ${Z7_ROOT}/C/CpuArch.c
  ${Z7_ROOT}/C/LzFind.c
  ${Z7_ROOT}/C/Threads.c
)

if(NOT WIN32)
  # The Windows functions that 7-Zip uses, such as those for BSTR and PROPVARIANT.
  list(APPEND Z7_SOURCES ${Z7_ROOT}/CPP/Common/MyWindows.cpp)
endif()

# --- Core: everything except the DLL entry points ---------------------------
# An OBJECT library (not STATIC), so that self-registering objects such as the
# CRC table initializer in CRC.cpp are never dropped by the linker.

add_library(xr_core OBJECT
  ${XR_SOURCES}
  ${Z7_SOURCES}
)

target_include_directories(xr_core PUBLIC
  ${XR_DIR}
  ${Z7_ROOT}/CPP
  ${Z7_ROOT}/CPP/7zip
  ${Z7_ROOT}/C
)

if(WIN32)
  target_compile_definitions(xr_core PUBLIC
    _WIN32_WINNT=0x0601
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
  )
else()
  find_package(Threads REQUIRED)
  target_link_libraries(xr_core PUBLIC Threads::Threads)
  # As in 7-Zip's makefiles (7zip_gcc.mak).
  target_compile_definitions(xr_core PUBLIC _REENTRANT _FILE_OFFSET_BITS=64)
endif()

if(MSVC)
  target_compile_options(xr_core PUBLIC /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
  # Our own code is held to a stricter standard than the third-party sources.
  set_source_files_properties(${XR_SOURCES} ${XR_DIR}/XrRegister.cpp ${XR_DIR}/XrExports.cpp PROPERTIES COMPILE_OPTIONS "/W4;/WX")
else()
  set_source_files_properties(${XR_SOURCES} ${XR_DIR}/XrRegister.cpp ${XR_DIR}/XrExports.cpp PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
endif()

# --- Plugin (.dll or .so) ---------------------------------------------------

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(XR_DLL_NAME XR_x64)
else()
  set(XR_DLL_NAME XR_x86)
endif()

add_library(Xr SHARED
  ${XR_DIR}/XrRegister.cpp
  ${XR_DIR}/XrExports.cpp
  ${Z7_ROOT}/CPP/7zip/Archive/ArchiveExports.cpp
)
target_link_libraries(Xr PRIVATE xr_core)
target_compile_definitions(Xr PRIVATE
  XR_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
  XR_VERSION_MINOR=${PROJECT_VERSION_MINOR}
)

if(WIN32)
  configure_file(${XR_DIR}/Xr.rc.in ${CMAKE_BINARY_DIR}/Xr.rc @ONLY)
  target_sources(Xr PRIVATE ${XR_DIR}/Xr.def ${CMAKE_BINARY_DIR}/Xr.rc)
else()
  target_link_options(Xr PRIVATE "LINKER:--version-script=${XR_DIR}/Xr.map" "LINKER:--no-undefined")
  set_target_properties(Xr PROPERTIES LINK_DEPENDS ${XR_DIR}/Xr.map)
endif()

set_target_properties(Xr PROPERTIES
  PREFIX ""
  OUTPUT_NAME ${XR_DLL_NAME}
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# --- Tests ------------------------------------------------------------------

if(XR_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
