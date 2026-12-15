# Official frozen upstream projects, configured offline and scoped so their
# dependency options cannot alter the application's tests or library policy.
execute_process(COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/import_openexr.py
  RESULT_VARIABLE FRAME_EXR_IMPORT_STATUS)
if(NOT FRAME_EXR_IMPORT_STATUS EQUAL 0)
  message(FATAL_ERROR "Official OpenEXR dependency identity check failed")
endif()
function(frame_configure_openexr)
  set(BUILD_SHARED_LIBS OFF)
  set(BUILD_TESTING OFF)
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
  set(FETCHCONTENT_FULLY_DISCONNECTED ON)
  set(IMATH_INSTALL OFF)
  set(IMATH_INSTALL_PKG_CONFIG OFF)
  set(PYIMATH_BUILD OFF)
  set(OPENEXR_INSTALL OFF)
  set(OPENEXR_INSTALL_PKG_CONFIG OFF)
  set(OPENEXR_BUILD_TOOLS OFF)
  set(OPENEXR_BUILD_EXAMPLES OFF)
  set(OPENEXR_BUILD_PYTHON OFF)
  set(OPENEXR_ENABLE_THREADING OFF)
  set(OPENEXR_FORCE_INTERNAL_DEFLATE ON)
  set(OPENEXR_FORCE_INTERNAL_OPENJPH ON)
  set(OPENEXR_FORCE_INTERNAL_ZSTD ON)
  set(OPENEXR_FORCE_INTERNAL_IMATH ON)
  add_subdirectory(${PROJECT_SOURCE_DIR}/dev/third_party/imath-3.2.3
    ${PROJECT_BINARY_DIR}/third_party/imath EXCLUDE_FROM_ALL)
  add_subdirectory(${PROJECT_SOURCE_DIR}/dev/third_party/openexr-3.5.2
    ${PROJECT_BINARY_DIR}/third_party/openexr EXCLUDE_FROM_ALL)
  if(MSVC)
    target_compile_options(OpenEXRCore PRIVATE /utf-8)
    target_compile_options(Imath PRIVATE /utf-8)
  endif()
endfunction()
frame_configure_openexr()
add_library(frame_exr STATIC
  ${PROJECT_SOURCE_DIR}/ui_runtime/cpp/runtime/file_exr_thumbnail.cpp
  ${PROJECT_SOURCE_DIR}/ui_runtime/cpp/runtime/file_radiance_thumbnail.cpp
  ${PROJECT_SOURCE_DIR}/ui_runtime/cpp/runtime/file_native_image.cpp
  ${PROJECT_SOURCE_DIR}/dev/third_party/openexr-3.5.2/src/lib/OpenEXR/ImfChromaticities.cpp)
set_target_properties(frame_exr PROPERTIES AUTOMOC OFF AUTOUIC OFF POSITION_INDEPENDENT_CODE ON)
target_include_directories(frame_exr PRIVATE
  ${PROJECT_SOURCE_DIR}/dev/third_party/openexr-3.5.2/src/lib/OpenEXR
  ${PROJECT_SOURCE_DIR}/dev/third_party/imath-3.2.3/src)
target_link_libraries(frame_exr PUBLIC Qt6::Gui PRIVATE OpenEXR::OpenEXRCore Imath::Imath)
if(MSVC)
  target_compile_options(frame_exr PRIVATE /utf-8)
endif()
add_custom_target(exr_import_contract
  COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/dev/tools/import_openexr.py VERBATIM)
add_dependencies(frame_exr exr_import_contract)
