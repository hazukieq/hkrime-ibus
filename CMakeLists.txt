cmake_minimum_required(VERSION 3.18)
project(ibus-rime LANGUAGES C CXX)

set(ibus_rime_version 1.6.0)

option(HKRIME_USE_CORE "Build with zero-dependency hkrime-core engine (no librime)" ON)
set(HKRIME_CORE_DIR "/home/hazukie/Projects/common/trime-workspace/hkrime-core"
    CACHE PATH "Path to hkrime-core repository")
set(HKRIME_JNI_DIR "/home/hazukie/Projects/common/trime-workspace/rime-jni"
    CACHE PATH "Path to hkrime customized rime-jni repository")

if(NOT DEFINED RIME_DATA_DIR OR "${RIME_DATA_DIR}" STREQUAL "")
  set(RIME_DATA_DIR "/usr/share/rime-data" CACHE PATH "Shared Rime data directory")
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

set(ibus_rime_icons_dir "${CMAKE_INSTALL_FULL_DATADIR}/ibus-rime/icons")
set(ibus_rime_setup_path "${CMAKE_INSTALL_FULL_LIBEXECDIR}/ibus-rime/ibus-setup-rime")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/rime_config.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/rime_config.h"
  @ONLY)

if(HKRIME_USE_CORE)
  set(HKRIME_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory("${HKRIME_CORE_DIR}" hkrime-core)
  message(STATUS "hkrime engine backend : hkrime-core (${HKRIME_CORE_DIR})")
  message(STATUS "RIME_DATA_DIR         : ${RIME_DATA_DIR}")
  add_definitions(-DRIME_DATA_DIR="${RIME_DATA_DIR}")

  include_directories(
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${HKRIME_CORE_DIR}/include"
    "${HKRIME_CORE_DIR}/third_party"
  )

  add_executable(ibus-engine-rime
    hkrime_core_main.c
    rime_notification.c
    hkrime_core_engine.c
    hkrime_core_settings.c
    hkrime_core_config.cc
  )
  target_link_libraries(ibus-engine-rime
    ${IBus_LIBRARIES}
    hkrime_core
    pthread
  )
else()
  # Legacy customized librime backend
  list(APPEND CMAKE_MODULE_PATH "${HKRIME_JNI_DIR}/librime/cmake")

  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(BUILD_MERGED_PLUGINS OFF CACHE BOOL "" FORCE)
  set(BUILD_TEST OFF CACHE BOOL "" FORCE)
  set(BUILD_SAMPLE OFF CACHE BOOL "" FORCE)
  set(BUILD_DATA OFF CACHE BOOL "" FORCE)
  set(ENABLE_LOGGING ON CACHE BOOL "" FORCE)
  set(ENABLE_THREADING ON CACHE BOOL "" FORCE)
  set(RIME_ENABLED_PLUGINS "" CACHE STRING "" FORCE)

  add_subdirectory("${HKRIME_JNI_DIR}/librime" hkrime-librime)

  file(GLOB KENLM_RUNTIME_SOURCES
    "${HKRIME_JNI_DIR}/glue/kenlm/lm/*.cc"
    "${HKRIME_JNI_DIR}/glue/kenlm/util/*.cc"
    "${HKRIME_JNI_DIR}/glue/kenlm/util/double-conversion/*.cc"
  )

  set(HKRIME_ENGINE_SRCS
    "${HKRIME_JNI_DIR}/glue/kenlm_grammar.cc"
    "${HKRIME_JNI_DIR}/glue/neural_lm.cc"
    "${HKRIME_JNI_DIR}/glue/neural_sentence_rescorer.cc"
    ${KENLM_RUNTIME_SOURCES}
  )

  message(STATUS "hkrime engine source : ${HKRIME_JNI_DIR}")
  message(STATUS "RIME_DATA_DIR        : ${RIME_DATA_DIR}")
  add_definitions(-DKENLM_MAX_ORDER=6 -DRIME_DATA_DIR="${RIME_DATA_DIR}")

  include_directories(
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${HKRIME_JNI_DIR}/glue"
    "${HKRIME_JNI_DIR}/glue/kenlm"
    "${HKRIME_JNI_DIR}/librime/include"
    "${CMAKE_CURRENT_BINARY_DIR}/hkrime-librime/include"
    "${HKRIME_JNI_DIR}/librime/src"
    "${CMAKE_CURRENT_BINARY_DIR}/hkrime-librime/src"
  )

  set(IBUS_RIME_SRCS
    rime_main.c
    rime_notification.c
    rime_engine.c
    rime_settings.c
    hkrime_modules.cc
  )

  add_executable(ibus-engine-rime ${IBUS_RIME_SRCS} ${HKRIME_ENGINE_SRCS})
  target_link_libraries(ibus-engine-rime
    ${IBus_LIBRARIES}
    rime-static
    glog
    yaml-cpp
    marisa
    opencc
    boost_regex
    pthread
  )
endif()

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/rime.xml.in"
  "${CMAKE_CURRENT_BINARY_DIR}/rime.xml"
  @ONLY)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/rime.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/ibus/component")
install(TARGETS ibus-engine-rime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-rime")
install(PROGRAMS ibus-setup-rime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-rime")
install(DIRECTORY icons DESTINATION "${CMAKE_INSTALL_DATADIR}/ibus-rime" FILES_MATCHING PATTERN "*.png")
install(FILES icons/hkrime.svg icons/hkrime-symbolic.svg DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(FILES icons/hkrime.png DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps")
install(FILES ibus-setup-rime.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
if(NOT HKRIME_USE_CORE)
  install(FILES ibus_rime.yaml DESTINATION "${RIME_DATA_DIR}")
endif()
