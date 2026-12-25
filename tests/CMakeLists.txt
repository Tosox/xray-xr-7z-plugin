include(FetchContent)

FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
  URL_HASH SHA256=f179ec217f9b3b3f3c6e8b02d3e7eda997b49e4ce26d6b235c9053bec9c0bf9f
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(xr_tests
  FormatTest.cpp
  GameMtlTest.cpp
  HandlerTest.cpp
  InitGuid.cpp
  ParticlesTest.cpp
  RealFilesTest.cpp
  ShadersTest.cpp
  SmokeTest.cpp
  TextTest.cpp
  ${Z7_ROOT}/CPP/7zip/Common/FileStreams.cpp
  ${Z7_ROOT}/CPP/Windows/DLL.cpp
)

target_link_libraries(xr_tests PRIVATE xr_core GTest::gtest_main)

# The smoke test loads the real plugin.
add_dependencies(xr_tests Xr)
target_compile_definitions(xr_tests PRIVATE XR_PLUGIN_PATH="$<TARGET_FILE:Xr>" XR_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_link_libraries(xr_tests PRIVATE version)
else()
  target_link_libraries(xr_tests PRIVATE ${CMAKE_DL_LIBS})
endif()

include(GoogleTest)
gtest_discover_tests(xr_tests DISCOVERY_MODE PRE_TEST)
