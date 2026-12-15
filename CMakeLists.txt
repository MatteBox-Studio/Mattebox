cmake_minimum_required(VERSION 3.21)
set(FRAME_APPLICATION_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/dev/config/application.json" CACHE FILEPATH "Public application identity configuration")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FRAME_APPLICATION_CONFIG}")
file(READ "${FRAME_APPLICATION_CONFIG}" FRAME_APPLICATION_METADATA)
string(JSON FRAME_PRODUCT GET "${FRAME_APPLICATION_METADATA}" product)
if(NOT FRAME_PRODUCT MATCHES "^[A-Za-z][A-Za-z0-9_-]*$")
  message(FATAL_ERROR "Invalid application product name")
endif()
project(${FRAME_PRODUCT} LANGUAGES C CXX)
include(dev/tools/msvc_dependencies.cmake)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets)
if(Qt6_VERSION VERSION_GREATER_EQUAL "6.10")
  find_package(Qt6 REQUIRED COMPONENTS CorePrivate GuiPrivate WidgetsPrivate)
endif()
include(CTest)
if(WIN32)
  include(ExternalProject)
  option(FRAME_BUILD_QTGUI_CANDIDATE "Build project DirectWrite QtGui" ON)
  option(FRAME_TEST_QTGUI_CANDIDATE "Use project DirectWrite QtGui" ON)
  if(FRAME_TEST_QTGUI_CANDIDATE AND NOT FRAME_BUILD_QTGUI_CANDIDATE)
    message(FATAL_ERROR "Candidate runtime tests require the candidate build")
  endif()
  if(FRAME_BUILD_QTGUI_CANDIDATE)
    if(NOT EXISTS "${PROJECT_BINARY_DIR}/qtgui_candidate/CMakeCache.txt")
      file(REMOVE "${PROJECT_BINARY_DIR}/qtgui_candidate-prefix/src/qtgui_candidate-stamp/qtgui_candidate-configure")
    endif()
    ExternalProject_Add(qtgui_candidate
      SOURCE_DIR "${PROJECT_SOURCE_DIR}/dev/third_party/qtbase"
      BINARY_DIR "${PROJECT_BINARY_DIR}/qtgui_candidate"
      CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
        -DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
        -DCMAKE_INSTALL_PREFIX=${PROJECT_BINARY_DIR}/qtgui_candidate_install
        -DQT_BUILD_EXAMPLES=OFF -DQT_BUILD_TESTS=OFF -DFEATURE_openssl=OFF
        -DVulkan_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/dev/third_party/Vulkan-Headers/include
      BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target Gui --parallel 2
      INSTALL_COMMAND ""
      BUILD_ALWAYS TRUE
      EXCLUDE_FROM_ALL TRUE)
  endif()
  option(FRAME_SDK_QT "Use the installed Qt platform plugin and GUI library" OFF)
  if(FRAME_SDK_QT)
    get_filename_component(QT_SDK_ROOT "${Qt6_DIR}/../../.." ABSOLUTE)
    add_custom_target(qt_windows_backend
      COMMAND ${CMAKE_COMMAND} -E make_directory "${PROJECT_BINARY_DIR}/platforms"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${QT_SDK_ROOT}/plugins/platforms/qwindows.dll" "${PROJECT_BINARY_DIR}/platforms/"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:Qt6::Gui>" "${PROJECT_BINARY_DIR}/" VERBATIM)
  else()
  ExternalProject_Add(qt_windows_backend
    SOURCE_DIR "${PROJECT_SOURCE_DIR}/dev/tools/qt_windows_backend"
    BINARY_DIR "${PROJECT_BINARY_DIR}/qt_windows_backend"
    CMAKE_ARGS -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
      -DCMAKE_PREFIX_PATH=${CMAKE_PREFIX_PATH}
      -DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
      -DWIDGETS_MSVC_INCLUDE_PREFIX=${WIDGETS_MSVC_INCLUDE_PREFIX}
    BUILD_ALWAYS TRUE
    INSTALL_COMMAND ${CMAKE_COMMAND} -E make_directory "${PROJECT_BINARY_DIR}/platforms"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PROJECT_BINARY_DIR}/qt_windows_backend/platforms/qwindows.dll"
        "${PROJECT_BINARY_DIR}/platforms/qwindows.dll"
    BUILD_BYPRODUCTS "${PROJECT_BINARY_DIR}/platforms/qwindows.dll")
  endif()
  if(FRAME_BUILD_QTGUI_CANDIDATE)
    add_dependencies(qtgui_candidate qt_windows_backend)
  endif()
  get_filename_component(QT_SDK_ROOT "${Qt6_DIR}/../../.." ABSOLUTE)
  set(QT_SDK_PLUGIN_DIR "${QT_SDK_ROOT}/plugins")
  # A direct source EXE has the same local plugin layout as a distribution.
  # Do not rely on QT_PLUGIN_PATH supplied by a launcher or test harness, and
  # never copy the SDK platform plugin over the project-owned Windows backend.
  add_custom_target(source_image_codecs
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${QT_SDK_PLUGIN_DIR}/imageformats" "${PROJECT_BINARY_DIR}/imageformats"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${QT_SDK_ROOT}/bin/Qt6Svg.dll" "${PROJECT_BINARY_DIR}/Qt6Svg.dll"
    VERBATIM)
  configure_file(dev/tools/qt_windows_backend/qt.conf.in "${PROJECT_BINARY_DIR}/qt.conf" @ONLY)
endif()
add_subdirectory(ui_runtime/cpp)
