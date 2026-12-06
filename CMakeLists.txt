cmake_minimum_required(VERSION 3.20)

project(graph_editor VERSION 1.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Статический рантайм MSVC: рядом с exe не нужны DLL и VC++ Redistributable.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---------------------------------------------------------------- FLTK 1.4
# Порядок поиска:
#   1. установленная FLTK (FLTK_DIR или системный пакет);
#   2. исходники в third_party/fltk-release-1.4.5;
#   3. скачивание с GitHub (нужна сеть).
set(FLTK_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_TEST OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_FLUID OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_FORMS OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_GL OFF CACHE BOOL "" FORCE)
set(FLTK_OPTION_SVG ON CACHE BOOL "" FORCE)
if(WIN32)
  set(FLTK_GRAPHICS_GDIPLUS ON CACHE BOOL "" FORCE)
  # FLTK по умолчанию собирается с /MD — нужен /MT, как и у приложения.
  set(FLTK_MSVC_RUNTIME_DLL OFF CACHE BOOL "" FORCE)
endif()

find_package(FLTK 1.4 QUIET CONFIG)

if(NOT FLTK_FOUND)
  set(FLTK_BUNDLED "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fltk-release-1.4.5")
  if(EXISTS "${FLTK_BUNDLED}/CMakeLists.txt")
    add_subdirectory("${FLTK_BUNDLED}" EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    FetchContent_Declare(fltk
      URL "https://github.com/fltk/fltk/archive/refs/tags/release-1.4.5.tar.gz"
      DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(fltk)
  endif()
endif()

# ---------------------------------------------------------------- приложение
if(WIN32)
  # WIN32 = GUI-подсистема, без консольного окна.
  add_executable(graph WIN32 graph.cpp)
else()
  add_executable(graph graph.cpp)
endif()

target_link_libraries(graph PRIVATE fltk::fltk fltk::images)

if(WIN32)
  target_compile_definitions(graph PRIVATE
    _WIN32_WINNT=0x0601
    WINVER=0x0601)

  if(MSVC)
    target_compile_options(graph PRIVATE /utf-8)
    target_link_options(graph PRIVATE "/SUBSYSTEM:WINDOWS,6.01")
  endif()
endif()
