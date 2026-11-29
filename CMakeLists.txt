# djvu_worker: reads a DjVu document with DjVuLibre and writes what it holds (attributes, text layer, rendered pages)
# as framed records to stdout (PROTOCOL.md). A separate program, so that a host links no GPL code and a crash or a
# hang on a hostile file costs a process. GPL-2.0-or-later, like DjVuLibre.
#
#   cmake -S . -B build -DDJVULIBRE_SOURCE_DIR=<DjVuLibre checkout>
#   cmake --build build && ctest --test-dir build && cmake --install build --prefix <dir>
cmake_minimum_required(VERSION 3.16)
project(djvu_worker VERSION 1.0.0 LANGUAGES CXX)

set(DJVULIBRE_SOURCE_DIR "" CACHE PATH "DjVuLibre source tree (3.5.28 or later), holding libdjvu/")
option(DJVU_WORKER_TESTS "Build the tests" ON)

include(cmake/libdjvu.cmake)

add_library(djvu_worker_core STATIC src/Worker.cpp src/Worker.h src/Utf8.h)
set_target_properties(djvu_worker_core PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_link_libraries(djvu_worker_core PUBLIC djvu::libdjvu)
if(MSVC)
  target_compile_options(djvu_worker_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(djvu_worker_core PRIVATE -Wall -Wextra)
endif()

add_executable(djvu_worker src/main.cpp)
set_target_properties(djvu_worker PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
target_compile_definitions(djvu_worker PRIVATE DJVU_WORKER_VERSION="${PROJECT_VERSION}")
target_link_libraries(djvu_worker PRIVATE djvu_worker_core)
if(MSVC)
  target_compile_options(djvu_worker PRIVATE /W4 /utf-8)
  # a static CRT: the program runs from a host's folder without the VC++ redistributable next to it
  set_property(TARGET djvu_worker djvu_worker_core libdjvu PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
if(APPLE)
  set_target_properties(djvu_worker PROPERTIES INSTALL_RPATH "@loader_path")
endif()

install(TARGETS djvu_worker RUNTIME DESTINATION bin)
install(FILES COPYING PROTOCOL.md DESTINATION share/djvu_worker)
# the JPEG library linked into the program: its license (IJG, BSD-3-Clause, Zlib) and the IJG README ship with it
if(DJVU_WORKER_JPEG_TARGET AND libjpeg-turbo_DIR)
  get_filename_component(_jpeg_prefix "${libjpeg-turbo_DIR}/../../.." ABSOLUTE)
  foreach(_jpeg_doc LICENSE.md README.ijg)
    if(EXISTS "${_jpeg_prefix}/share/doc/libjpeg-turbo/${_jpeg_doc}")
      install(FILES "${_jpeg_prefix}/share/doc/libjpeg-turbo/${_jpeg_doc}" DESTINATION share/djvu_worker/libjpeg-turbo)
    endif()
  endforeach()
endif()

if(DJVU_WORKER_TESTS)
  enable_testing()
  add_executable(test_worker tests/test_worker.cpp)
  set_target_properties(test_worker PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
  target_compile_definitions(test_worker PRIVATE DJVU_WORKER_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
  target_link_libraries(test_worker PRIVATE djvu_worker_core)
  if(DJVU_WORKER_JPEG_TARGET)
    # the test encodes the JPEG of its BGjp page itself
    target_link_libraries(test_worker PRIVATE ${DJVU_WORKER_JPEG_TARGET})
    target_compile_definitions(test_worker PRIVATE DJVU_WORKER_HAS_JPEG=1)
  endif()
  if(MSVC)
    target_compile_options(test_worker PRIVATE /utf-8)
    set_property(TARGET test_worker PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()
  add_test(NAME test_worker COMMAND test_worker)
  # the program itself: --version, and a bad command line ends with result 87
  add_test(NAME djvu_worker_version COMMAND djvu_worker --version)
  set_tests_properties(djvu_worker_version PROPERTIES PASS_REGULAR_EXPRESSION "djvu_worker [0-9.]+ protocol 1")
  add_test(NAME djvu_worker_bad_option COMMAND djvu_worker --no-such-option -)
  set_tests_properties(djvu_worker_bad_option PROPERTIES WILL_FAIL TRUE)
endif()
