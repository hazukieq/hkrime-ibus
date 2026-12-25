cmake_minimum_required(VERSION 3.18)
project(ibus-hkrime LANGUAGES C CXX)

set(ibus_hkrime_version 2.0.0)

set(HKRIME_CORE_DIR "/home/hazukie/Projects/common/trime-workspace/hkrime-core"
    CACHE PATH "Path to hkrime-core repository")

if(NOT DEFINED HKRIME_DATA_DIR OR "${HKRIME_DATA_DIR}" STREQUAL "")
  set(HKRIME_DATA_DIR "/usr/share/hkrime-data" CACHE PATH "Shared HKRIME data directory")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")

include(GNUInstallDirs)
include(${CMAKE_ROOT}/Modules/FindPkgConfig.cmake)

pkg_check_modules(IBus REQUIRED ibus-1.0)
include_directories(${IBus_INCLUDE_DIRS})
link_directories(${IBus_LIBRARY_DIRS})

set(ibus_hkrime_icons_dir "${CMAKE_INSTALL_FULL_DATADIR}/ibus-hkrime/icons")
set(ibus_hkrime_setup_path "${CMAKE_INSTALL_FULL_LIBEXECDIR}/ibus-hkrime/ibus-setup-hkrime")
set(ibus_hkrime_handwriting_path "${CMAKE_INSTALL_FULL_LIBEXECDIR}/ibus-hkrime/ibus-handwriting-hkrime")
set(ibus_hkrime_symbols_path "${CMAKE_INSTALL_FULL_LIBEXECDIR}/ibus-hkrime/ibus-symbols-hkrime")
set(ibus_hkrime_clipboard_path "${CMAKE_INSTALL_FULL_LIBEXECDIR}/ibus-hkrime/ibus-clipboard-hkrime")
set(ibus_hkrime_symbols_dir "${CMAKE_INSTALL_FULL_DATADIR}/ibus-hkrime/symbols")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/hkrime_config.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/hkrime_config.h"
  @ONLY)

set(HKRIME_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${HKRIME_CORE_DIR}" hkrime-core)
message(STATUS "hkrime engine backend : hkrime-core (${HKRIME_CORE_DIR})")
message(STATUS "HKRIME_DATA_DIR       : ${HKRIME_DATA_DIR}")
add_definitions(-DHKRIME_DATA_DIR="${HKRIME_DATA_DIR}")

include_directories(
  "${CMAKE_CURRENT_BINARY_DIR}"
  "${HKRIME_CORE_DIR}/include"
  "${HKRIME_CORE_DIR}/third_party"
)

add_executable(ibus-engine-hkrime
  hkrime_core_main.c
  hkrime_notification.c
  hkrime_core_engine.c
  hkrime_core_settings.c
  hkrime_core_config.cc
)
target_link_libraries(ibus-engine-hkrime
  ${IBus_LIBRARIES}
  hkrime_core
  pthread
)

add_executable(ibus_hkrime_stress
  tests/ibus_stress_test.cc
)
target_link_libraries(ibus_hkrime_stress
  hkrime_core
  pthread
)

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/hkrime.xml.in"
  "${CMAKE_CURRENT_BINARY_DIR}/hkrime.xml"
  @ONLY)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/hkrime.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/ibus/component")
install(TARGETS ibus-engine-hkrime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-hkrime")
install(PROGRAMS ibus-setup-hkrime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-hkrime")
install(PROGRAMS ibus-handwriting-hkrime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-hkrime")
install(PROGRAMS ibus-symbols-hkrime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-hkrime")
install(PROGRAMS ibus-clipboard-hkrime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-hkrime")
install(DIRECTORY icons DESTINATION "${CMAKE_INSTALL_DATADIR}/ibus-hkrime" FILES_MATCHING PATTERN "*.png")
install(DIRECTORY symbols DESTINATION "${CMAKE_INSTALL_DATADIR}/ibus-hkrime" FILES_MATCHING PATTERN "*.txt")
install(FILES icons/hkrime.svg icons/hkrime-symbolic.svg DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(FILES icons/hkrime.png DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps")
install(FILES ibus-setup-hkrime.desktop im.hkrime.Handwriting.desktop im.hkrime.Symbols.desktop im.hkrime.Clipboard.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
