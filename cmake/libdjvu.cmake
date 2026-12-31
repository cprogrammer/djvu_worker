# libdjvu.cmake: DjVuLibre's libdjvu as a static library, compiled from a DjVuLibre source tree.
#
# DjVuLibre builds with autotools, and on Windows with Visual Studio projects (win32/djvulibre): neither is a CMake
# build, so the worker compiles libdjvu's sources itself, the same list as win32/djvulibre/libdjvulibre.vcxproj.
# Windows needs no config.h (the sources test _WIN32); elsewhere a small config.h says what a POSIX system has.
#
# In:  DJVULIBRE_SOURCE_DIR  the DjVuLibre checkout (3.5.28 or later), holding libdjvu/
#      DJVU_WORKER_JPEG      ON: DjVuLibre's JPEG decoder (JPEGDecoder.cpp, NEED_JPEG_DECODER) for the pages that store
#                            an image as JPEG (BGjp / FGjp chunks, rare), linked with libjpeg-turbo's jpeg-static
#                            (find_package(libjpeg-turbo CONFIG): libjpeg-turbo_DIR), else with CMake's FindJPEG
#                            (JPEG_ROOT, a system libjpeg). On Windows jpeg-static uses the static C runtime, as the
#                            worker does (libjpeg-turbo's WITH_CRT_DLL off, its default).
# Out: target djvu::libdjvu (static, include directory = the checkout root: #include <libdjvu/ddjvuapi.h>)
#      DJVU_WORKER_JPEG_TARGET  the JPEG library linked (empty without the decoder)

if(NOT EXISTS "${DJVULIBRE_SOURCE_DIR}/libdjvu/ddjvuapi.h")
  message(FATAL_ERROR "DJVULIBRE_SOURCE_DIR (${DJVULIBRE_SOURCE_DIR}) is no DjVuLibre source tree: libdjvu/ddjvuapi.h is missing")
endif()

set(_libdjvu_sources
  Arrays atomic BSByteStream BSEncodeByteStream ByteStream DataPool ddjvuapi debug DjVmDir DjVmDir0 DjVmDoc DjVmNav
  DjVuAnno DjVuDocEditor DjVuDocument DjVuDumpHelper DjVuErrorList DjVuFile DjVuFileCache DjVuGlobal DjVuGlobalMemory
  DjVuImage DjVuInfo DjVuMessage DjVuMessageLite DjVuNavDir DjVuPalette DjVuPort DjVuText DjVuToPS GBitmap GContainer
  GException GIFFManager GMapAreas GOS GPixmap GRect GScaler GSmartPointer GString GThreads GUnicode GURL
  IFFByteStream IW44EncodeCodec IW44Image JB2EncodeCodec JB2Image JPEGDecoder miniexp MMRDecoder MMX
  UnicodeByteStream XMLParser XMLTags ZPCodec)
list(TRANSFORM _libdjvu_sources PREPEND "${DJVULIBRE_SOURCE_DIR}/libdjvu/")
list(TRANSFORM _libdjvu_sources APPEND ".cpp")

add_library(libdjvu STATIC ${_libdjvu_sources})
add_library(djvu::libdjvu ALIAS libdjvu)
set_target_properties(libdjvu PROPERTIES CXX_STANDARD 11 CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
target_include_directories(libdjvu PUBLIC "${DJVULIBRE_SOURCE_DIR}" PRIVATE "${DJVULIBRE_SOURCE_DIR}/libdjvu")
# a static library: no __declspec(dllimport / dllexport) on the API
target_compile_definitions(libdjvu PUBLIC "DDJVUAPI=" "MINILISPAPI=" "DJVUAPI=")

option(DJVU_WORKER_JPEG "DjVuLibre's JPEG decoder (BGjp / FGjp chunks), linked with libjpeg-turbo" ON)
set(DJVU_WORKER_JPEG_TARGET "")
if(DJVU_WORKER_JPEG)
  find_package(libjpeg-turbo CONFIG QUIET)
  if(TARGET libjpeg-turbo::jpeg-static)
    set(DJVU_WORKER_JPEG_TARGET libjpeg-turbo::jpeg-static)
  else()
    find_package(JPEG REQUIRED)		# no libjpeg-turbo package: a libjpeg CMake's FindJPEG finds (JPEG_ROOT)
    set(DJVU_WORKER_JPEG_TARGET JPEG::JPEG)
  endif()
  message(STATUS "djvu_worker: JPEG decoder with ${DJVU_WORKER_JPEG_TARGET}")
  # every libdjvu source that reads it (DjVuFile, GPixmap, JPEGDecoder.h), statically linked: no LIBJPEGNAME (that
  # loads the library at run time)
  target_compile_definitions(libdjvu PRIVATE NEED_JPEG_DECODER=1)
  target_link_libraries(libdjvu PRIVATE ${DJVU_WORKER_JPEG_TARGET})
else()
  message(STATUS "djvu_worker: no JPEG decoder (DJVU_WORKER_JPEG off): BGjp / FGjp chunks do not decode")
endif()

if(WIN32)
  target_compile_definitions(libdjvu PRIVATE WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
  if(MSVC)
    # DjVuLibre's own code: its warnings are not ours to fix
    target_compile_options(libdjvu PRIVATE /W1 /wd4996 /wd4311 /EHsc)
  endif()
  target_link_libraries(libdjvu PRIVATE advapi32 user32 shell32)
else()
  find_package(Threads REQUIRED)
  include(GNUInstallDirs)
  include(CheckIncludeFileCXX)
  include(CheckSymbolExists)
  check_include_file_cxx(wchar.h HAVE_WCHAR_H)
  check_include_file_cxx(wctype.h HAVE_WCTYPE_H)
  check_include_file_cxx(stdint.h HAVE_STDINT_H)
  check_include_file_cxx(inttypes.h HAVE_INTTYPES_H)
  check_include_file_cxx(unistd.h HAVE_UNISTD_H)
  check_include_file_cxx(dirent.h HAVE_DIRENT_H)
  check_include_file_cxx(sys/time.h HAVE_SYS_TIME_H)
  check_include_file_cxx(sys/mman.h HAVE_SYS_MMAN_H)
  check_include_file_cxx(cpuid.h HAVE_CPUID_H)
  check_symbol_exists(getpwuid "pwd.h" HAVE_GETPWUID)
  set(_config "${CMAKE_CURRENT_BINARY_DIR}/libdjvu-config/config.h")
  configure_file("${CMAKE_CURRENT_LIST_DIR}/libdjvu-config.h.in" "${_config}")
  target_include_directories(libdjvu PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/libdjvu-config")
  target_compile_definitions(libdjvu PRIVATE HAVE_CONFIG_H=1)
  target_compile_options(libdjvu PRIVATE -w)
  target_link_libraries(libdjvu PUBLIC Threads::Threads)
  if(APPLE)
    # ByteStream uses CoreFoundation to convert UTF-8 file names on macOS.
    target_link_libraries(libdjvu PRIVATE "-framework CoreFoundation")
  endif()
endif()
