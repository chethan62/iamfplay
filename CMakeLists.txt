cmake_minimum_required(VERSION 3.20)
project(iamfplay C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Two ways to get libiamf:
#   source tree (default) - LIBIAMF_DIR points at a built checkout, which also
#                           supplies the MP4 reader sources.
#   installed             - -DIAMF_USE_SYSTEM=ON, links the packaged libiamf;
#                           the MP4 reader sources still come from a checkout
#                           (libiamf does not install them), so point
#                           DIAMF_MP4_SOURCES at one.
option(IAMF_USE_SYSTEM "Link an installed libiamf instead of a source tree" OFF)

set(LIBIAMF_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libiamf/code"
    CACHE PATH "libiamf source tree (built)")
set(MP4DIR "${LIBIAMF_DIR}/test/tools/iamfdec"
    CACHE PATH "libiamf's MP4/ISOBMFF reader (reused, not vendored)")

find_package(PkgConfig REQUIRED)
pkg_check_modules(PW REQUIRED libpipewire-0.3)

add_executable(iamfplay
  src/main.c
  src/sink.c
  ${MP4DIR}/src/mp4demux.c
  ${MP4DIR}/src/mp4iamfpar.c
  ${MP4DIR}/src/iamf_header.c
  ${MP4DIR}/src/vlogging_iamfmp4_sr.c)
target_include_directories(iamfplay PRIVATE "${MP4DIR}/include" ${PW_INCLUDE_DIRS})
target_link_libraries(iamfplay PRIVATE ${PW_LIBRARIES} pthread m)
target_compile_options(iamfplay PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(IAMF_USE_SYSTEM)
  pkg_check_modules(IAMF REQUIRED iamf)
  target_include_directories(iamfplay PRIVATE ${IAMF_INCLUDE_DIRS})
  target_link_directories(iamfplay PRIVATE ${IAMF_LIBRARY_DIRS})
  target_link_libraries(iamfplay PRIVATE ${IAMF_LIBRARIES})
else()
  target_include_directories(iamfplay PRIVATE "${LIBIAMF_DIR}/include")
  target_link_directories(iamfplay PRIVATE "${LIBIAMF_DIR}/build")
  target_link_libraries(iamfplay PRIVATE iamf)
endif()
