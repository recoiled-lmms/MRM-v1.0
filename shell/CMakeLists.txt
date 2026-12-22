cmake_minimum_required(VERSION 3.16)
project(mrm-shell LANGUAGES CXX VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(SDL2 REQUIRED)

include(FetchContent)
set(IMGUI_VERSION v1.90.9 CACHE STRING "Dear ImGui tag")
if(IMGUI_DIR)
  set(imgui_SOURCE_DIR ${IMGUI_DIR})
else()
  FetchContent_Declare(imgui URL https://github.com/ocornut/imgui/archive/refs/tags/${IMGUI_VERSION}.tar.gz)
  FetchContent_MakeAvailable(imgui)
endif()

find_package(nlohmann_json 3.2.0 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
  FetchContent_MakeAvailable(json)
endif()

add_library(imgui_local STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
  ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp)
target_include_directories(imgui_local PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
if(TARGET SDL2::SDL2)
  target_link_libraries(imgui_local PUBLIC SDL2::SDL2)
else()
  target_include_directories(imgui_local PUBLIC ${SDL2_INCLUDE_DIRS})
  target_link_libraries(imgui_local PUBLIC ${SDL2_LIBRARIES})
endif()

add_executable(mrm-shell
  src/main.cpp src/theme.cpp src/devices.cpp src/file_manager.cpp src/terminal.cpp
  src/health.cpp src/installer.cpp src/cmd_log.cpp)
target_compile_definitions(mrm-shell PRIVATE IMGUI_DEFINE_MATH_OPERATORS MRM_VERSION="${PROJECT_VERSION}")
target_compile_options(mrm-shell PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(mrm-shell PRIVATE imgui_local nlohmann_json::nlohmann_json pthread)
find_library(UTIL_LIB util)
if(UTIL_LIB)
  target_link_libraries(mrm-shell PRIVATE ${UTIL_LIB})
endif()
install(TARGETS mrm-shell RUNTIME DESTINATION bin)
