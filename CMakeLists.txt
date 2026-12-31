cmake_minimum_required(VERSION 3.21)
project(cleanmusic VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(CLEANMUSIC_PLUGINS "Build the LV2, VST3 and CLAP plugins" ON)
option(CLEANMUSIC_APP "Build the desktop app" ON)

include(FetchContent)

add_library(cm STATIC src/core/cm.c)
target_include_directories(cm PUBLIC src/core)
if(MSVC)
  target_compile_options(cm PRIVATE /O2 /fp:fast)
  target_compile_definitions(cm PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(cm PRIVATE -O3 -ffast-math)
  target_link_libraries(cm PUBLIC m)
endif()

enable_testing()
add_executable(cm-test test/test.c)
target_link_libraries(cm-test cm)
add_test(NAME core COMMAND cm-test)

FetchContent_Declare(miniaudio
  GIT_REPOSITORY https://github.com/mackron/miniaudio.git
  GIT_TAG 0.11.22
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR not-a-cmake-project)
FetchContent_MakeAvailable(miniaudio)

add_executable(cleanmusic-cli src/cli/cli.c)
target_include_directories(cleanmusic-cli PRIVATE ${miniaudio_SOURCE_DIR})
target_link_libraries(cleanmusic-cli cm ${CMAKE_DL_LIBS})
if(UNIX)
  find_package(Threads REQUIRED)
  target_link_libraries(cleanmusic-cli Threads::Threads)
endif()

if(CLEANMUSIC_PLUGINS)
  FetchContent_Declare(dpf
    GIT_REPOSITORY https://github.com/DISTRHO/DPF.git
    GIT_TAG b2db699be0a10fb06690313ac5e097bfb4fe5d66
    PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch-dpf.cmake)
  FetchContent_MakeAvailable(dpf)
  foreach(variant cleanmusic cleanmusic_studio)
    dpf_add_plugin(${variant} TARGETS lv2 vst3 clap FILES_DSP src/plugin/plugin.cpp)
    target_include_directories(${variant} PUBLIC src/plugin)
    target_link_libraries(${variant} PUBLIC cm)
  endforeach()
  target_compile_definitions(cleanmusic_studio PUBLIC CLEANMUSIC_STUDIO)
endif()

if(CLEANMUSIC_APP)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.4 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(glfw)
  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR not-a-cmake-project)
  FetchContent_MakeAvailable(imgui)
  find_package(OpenGL REQUIRED)
  find_package(Threads REQUIRED)

  add_executable(cleanmusic-app
    src/app/main.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
  target_include_directories(cleanmusic-app PRIVATE ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${miniaudio_SOURCE_DIR})
  target_link_libraries(cleanmusic-app cm glfw OpenGL::GL Threads::Threads ${CMAKE_DL_LIBS})
  if(WIN32)
    set_target_properties(cleanmusic-app PROPERTIES WIN32_EXECUTABLE ON)
    if(MSVC)
      target_link_options(cleanmusic-app PRIVATE /ENTRY:mainCRTStartup)
    endif()
  elseif(APPLE)
    set_target_properties(cleanmusic-app PROPERTIES
      MACOSX_BUNDLE ON
      MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/mac/Info.plist
      OUTPUT_NAME CleanMusic)
  endif()
endif()
