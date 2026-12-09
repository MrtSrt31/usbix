cmake_minimum_required(VERSION 3.20)
project(Usbix VERSION 0.1.0 LANGUAGES C CXX)

# Usbix - bootable USB creator for macOS and Linux.
# Derived from Rufus (https://rufus.ie) by Pete Batard, GPLv3.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(USBIX_BUILD_GUI "Build the Qt GUI" ON)

if(APPLE)
  # Homebrew keg-only packages
  foreach(p libarchive openssl@3 libcdio wimlib)
    if(EXISTS "/opt/homebrew/opt/${p}/lib/pkgconfig")
      set(ENV{PKG_CONFIG_PATH} "/opt/homebrew/opt/${p}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
    endif()
  endforeach()
  if(NOT OPENSSL_ROOT_DIR AND EXISTS "/opt/homebrew/opt/openssl@3")
    set(OPENSSL_ROOT_DIR "/opt/homebrew/opt/openssl@3")
  endif()
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(CDIO REQUIRED IMPORTED_TARGET libiso9660 libudf libcdio)
pkg_check_modules(ARCHIVE REQUIRED IMPORTED_TARGET libarchive)
pkg_check_modules(WIM REQUIRED IMPORTED_TARGET wimlib)
find_package(OpenSSL REQUIRED)

add_compile_definitions(USBIX_VERSION="${PROJECT_VERSION}" USBIX_SOURCE_RES="${CMAKE_CURRENT_SOURCE_DIR}/../res")

set(CORE_SOURCES
  src/core/util.cpp
  src/core/device.cpp
  src/core/hash.cpp
  src/core/imagewriter.cpp
  src/core/partition.cpp
  src/core/format.cpp
  src/core/badblocks.cpp
  src/core/iso.cpp
  src/core/bootcode.cpp
  src/core/winmedia.cpp
  src/core/job.cpp
)
if(APPLE)
  list(APPEND CORE_SOURCES src/core/platform_macos.cpp)
else()
  list(APPEND CORE_SOURCES src/core/platform_linux.cpp)
endif()

add_library(usbixcore STATIC ${CORE_SOURCES})
target_compile_options(usbixcore PRIVATE -Wall -Wextra)
target_include_directories(usbixcore PUBLIC src/core
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/ms-sys/inc)
target_link_libraries(usbixcore PUBLIC PkgConfig::CDIO PkgConfig::ARCHIVE PkgConfig::WIM OpenSSL::Crypto)
if(APPLE)
  target_link_libraries(usbixcore PUBLIC "-framework CoreFoundation" "-framework DiskArbitration" "-framework IOKit")
endif()

add_executable(usbix-cli src/cli/main.cpp)
target_link_libraries(usbix-cli PRIVATE usbixcore)

if(USBIX_BUILD_GUI)
  add_subdirectory(src/gui)
endif()

install(TARGETS usbix-cli RUNTIME DESTINATION bin)
