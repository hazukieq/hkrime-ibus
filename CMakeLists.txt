cmake_minimum_required(VERSION 3.18)
project(ibus-rime LANGUAGES C CXX)

set(ibus_rime_version 1.6.1)

option(BUILD_STATIC "Build Rime using static libraries" OFF)
option(USE_HKRIME_ENGINE "Statically link customized hkrime librime + KenLM + NeuralLM" ON)
set(HKRIME_JNI_DIR "/home/hazukie/Projects/common/trime-workspace/rime-jni"
    CACHE PATH "Path to hkrime rime-jni repository")

include(GNUInstallDirs)

set(CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)

include(${CMAKE_ROOT}/Modules/FindPkgConfig.cmake)
pkg_check_modules(IBus REQUIRED ibus-1.0)
if(IBus_FOUND)
  include_directories(${IBus_INCLUDE_DIRS})
  link_directories(${IBus_LIBRARY_DIRS})
endif(IBus_FOUND)

pkg_check_modules(LIBNOTIFY REQUIRED libnotify)
if(LIBNOTIFY_FOUND)
  include_directories(${LIBNOTIFY_INCLUDE_DIRS})
  link_directories(${LIBNOTIFY_LIBRARY_DIRS})
endif(LIBNOTIFY_FOUND)

set(HKRIME_EXTRA_SRCS "")
if(USE_HKRIME_ENGINE)
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
  endif()
  set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")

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
  set(HKRIME_EXTRA_SRCS
    "${HKRIME_JNI_DIR}/glue/kenlm_grammar.cc"
    "${HKRIME_JNI_DIR}/glue/neural_lm.cc"
    "${HKRIME_JNI_DIR}/glue/neural_sentence_rescorer.cc"
    ${KENLM_RUNTIME_SOURCES}
  )

  include_directories(
    "${HKRIME_JNI_DIR}/glue"
    "${HKRIME_JNI_DIR}/glue/kenlm"
    "${HKRIME_JNI_DIR}/librime/include"
    "${CMAKE_CURRENT_BINARY_DIR}/hkrime-librime/include"
    "${HKRIME_JNI_DIR}/librime/src"
    "${CMAKE_CURRENT_BINARY_DIR}/hkrime-librime/src"
  )
  add_definitions(-DUSE_HKRIME_ENGINE -DKENLM_MAX_ORDER=6)
  set(Rime_LIBRARIES rime-static glog yaml-cpp marisa opencc boost_regex pthread)
else()
  find_package(Rime REQUIRED)
  if(Rime_FOUND)
    include_directories(${Rime_INCLUDE_DIR})
  endif(Rime_FOUND)
endif()

if(NOT DEFINED RIME_DATA_DIR)
  find_package(RimeData REQUIRED)
endif(NOT DEFINED RIME_DATA_DIR)
message(STATUS "Precompiler macro RIME_DATA_DIR is set to \"${RIME_DATA_DIR}\"")
add_definitions(-DRIME_DATA_DIR="${RIME_DATA_DIR}")

set(ibus_rime_icons_dir "${CMAKE_INSTALL_FULL_DATADIR}/ibus-rime/icons")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/rime_config.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/rime_config.h"
  @ONLY)

include_directories("${CMAKE_CURRENT_BINARY_DIR}")

if(BUILD_STATIC AND NOT USE_HKRIME_ENGINE)
  find_package(ICU REQUIRED uc)
  if(ICU_FOUND)
    set(RIME_DEPS ${RIME_DEPS} ${ICU_LIBRARIES})
  endif()

  link_directories(${PROJECT_SOURCE_DIR}/lib)
  set(RIME_DEPS ${RIME_DEPS} m stdc++ pthread
      libboost_filesystem.a libboost_locale.a libboost_regex.a libboost_signals.a libboost_system.a libboost_thread.a
      libglog.a libleveldb.a libmarisa.a libopencc.a libyaml-cpp.a)
endif()

aux_source_directory(. IBUS_RIME_SRC)
add_executable(ibus-engine-rime ${IBUS_RIME_SRC} ${HKRIME_EXTRA_SRCS})
target_link_libraries(ibus-engine-rime ${IBus_LIBRARIES} ${LIBNOTIFY_LIBRARIES} ${Rime_LIBRARIES} ${RIME_DEPS})

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/rime.xml.in"
  "${CMAKE_CURRENT_BINARY_DIR}/rime.xml"
  @ONLY)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/rime.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/ibus/component")
install(TARGETS ibus-engine-rime DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/ibus-rime")
install(DIRECTORY icons DESTINATION "${CMAKE_INSTALL_DATADIR}/ibus-rime" FILES_MATCHING PATTERN "*.png")
install(FILES ibus_rime.yaml DESTINATION "${RIME_DATA_DIR}")
